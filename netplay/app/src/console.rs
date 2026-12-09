//! The console end of the link for a ROM running in Ares, for tests: the mailbox in RAM
//! (n64/src/link_ares.c), read and written through Ares's debug server. Its address is the ROM's symbol
//! gN64LinkMailbox, from the build's symbols (`mips-linux-gnu-nm -n` of its ELF).
//!
//! Two rings of bytes, each with a free-running head (bytes written) and tail (bytes taken), carrying
//! framed datagrams (link.rs's frame). Ares answers a debug request only at certain points in its
//! emulation loop, so each `exchange` is one batch: the datagrams waiting for the console (as far as its
//! incoming ring has room) and the counters this side owns, then reads of the counters and the next part
//! of the outgoing ring. Large reads slow the emulation down, hence the window. Both sides use the
//! mailbox's uncached address, so neither depends on the CPU's data cache.

use crate::gdb::{Gdb, GdbError, Result, check_written, read_data, read_request, write_request};
use crate::link::{Datagram, Link, LinkError, frame, unframe};
use std::collections::VecDeque;
use std::time::{Duration, Instant};

// n64/src/link_ares.c
const MAGIC: u32 = 0x434C4E4B; // "CLNK"
const RING: u32 = 0x4000;
const COUNTERS: usize = 20; // magic, out_head, out_tail, in_head, in_tail
const OUT_TAIL: u32 = 8; // out_tail, then in_head: the two counters this side writes
const OUT: u32 = 0x20;
const IN: u32 = OUT + RING;
/// Bytes of the outgoing ring read per exchange.
const WINDOW: u32 = 0x800;

/// The mailbox's uncached address, from the build's symbols.
pub fn mailbox_from_symbols(path: &str) -> std::result::Result<u32, String> {
    let text = std::fs::read_to_string(path).map_err(|e| format!("Can't read {path}: {e}"))?;
    text.lines()
        .find_map(|line| {
            let mut words = line.split_whitespace();
            let (address, _, name) = (words.next()?, words.next()?, words.next()?);
            (name == "gN64LinkMailbox").then(|| u64::from_str_radix(address, 16).ok())?
        })
        .map(|address| (address as u32 & 0x1FFF_FFFF) | 0xA000_0000)
        .ok_or_else(|| format!("No gN64LinkMailbox in {path}: is it the ROM's `nm -n`?"))
}

/// A write of `data` at `address` as Ares does it right. Ares does a request of exactly 2, 4 or 8 bytes
/// as one access of 2 or 4 bytes (8 as two of 4), at the address aligned down to it, so a write of one
/// that isn't aligned also writes the bytes from there to the address: such a write goes as its first
/// byte and the rest. (The reads here are of the counters and of windows that start at the mailbox or
/// end at a ring's end, so any of those sizes is aligned.)
fn ares_pieces(address: u32, data: &[u8]) -> Vec<(u32, Vec<u8>)> {
    match data.len() {
        2 | 4 | 8 if !address.is_multiple_of((data.len() as u32).min(4)) => {
            vec![(address, data[..1].to_vec()), (address + 1, data[1..].to_vec())]
        }
        _ => vec![(address, data.to_vec())],
    }
}

pub struct Console {
    gdb: Gdb,
    mailbox: u32,
    /// The console has set its rings up (link_init).
    ready: bool,
    out_tail: u32,
    in_head: u32,
    in_tail: u32,
    written_counters: (u32, u32),
    to_console: VecDeque<Datagram>,
    /// The outgoing ring's bytes read so far that don't make a whole datagram yet.
    partial: Vec<u8>,
}

impl Console {
    /// Connects to Ares's debug server, retrying until `wait` has passed (Ares may still be
    /// starting) or `stopped`, and lets the emulation run.
    pub fn connect(port: u16, mailbox: u32, wait: Duration, stopped: &dyn Fn() -> bool) -> Result<Console> {
        let deadline = Instant::now() + wait;
        let mut gdb = loop {
            match Gdb::connect(port) {
                Ok(gdb) => break gdb,
                Err(e) if Instant::now() > deadline || stopped() => return Err(e),
                Err(_) => std::thread::sleep(Duration::from_millis(200)),
            }
        };
        gdb.resume()?;
        Ok(Console {
            gdb,
            mailbox,
            ready: false,
            out_tail: 0,
            in_head: 0,
            in_tail: 0,
            written_counters: (0, 0),
            to_console: VecDeque::new(),
            partial: vec![],
        })
    }

    /// Writes of `data` at ring position `at`, in one or two runs (where the ring wraps).
    fn ring_writes(ring: u32, at: u32, data: &[u8]) -> Vec<(u32, Vec<u8>)> {
        let start = at % RING;
        let first = data.len().min((RING - start) as usize);
        let mut writes = vec![(ring + start, data[..first].to_vec())];
        if data.len() > first {
            writes.push((ring, data[first..].to_vec()));
        }
        writes
    }

    /// One round trip with Ares. Returns the console's new datagrams.
    fn exchange_gdb(&mut self) -> Result<Vec<Datagram>> {
        let mut writes: Vec<(u32, Vec<u8>)> = vec![];
        if self.ready {
            // Datagrams first, as many whole ones as the ring has room for, then the counters that
            // publish them.
            let mut space = (RING - self.in_head.wrapping_sub(self.in_tail)) as usize;
            let mut batch = vec![];
            while let Some((_, d)) = self.to_console.front() {
                if 3 + d.len() > space {
                    break;
                }
                space -= 3 + d.len();
                batch.push(self.to_console.pop_front().unwrap());
            }
            let bytes = frame(batch);
            writes.extend(Self::ring_writes(self.mailbox + IN, self.in_head, &bytes));
            self.in_head = self.in_head.wrapping_add(bytes.len() as u32);
            let counters = (self.out_tail, self.in_head);
            if counters != self.written_counters {
                writes.push((self.mailbox + OUT_TAIL, [counters.0.to_be_bytes(), counters.1.to_be_bytes()].concat()));
                self.written_counters = counters;
            }
            writes.retain(|(_, data)| !data.is_empty());
            writes = writes.iter().flat_map(|(a, d)| ares_pieces(*a, d)).collect();
        }

        let start = self.out_tail % RING;
        let run = WINDOW.min(RING - start);
        let mut reads = vec![(self.mailbox, COUNTERS), (self.mailbox + OUT + start, run as usize)];
        if run < WINDOW {
            reads.push((self.mailbox + OUT, (WINDOW - run) as usize));
        }
        let requests: Vec<String> = writes
            .iter()
            .map(|(a, d)| write_request(*a, d))
            .chain(reads.iter().map(|(a, n)| read_request(*a, *n)))
            .collect();
        let replies = match self.gdb.batch(&requests) {
            // Before the console has set its rings up, this is the halt at power-on that follows
            // attaching before it. There were no writes in this batch.
            Err(GdbError::Stopped(_)) if !self.ready => {
                self.gdb.resume()?;
                return Ok(vec![]);
            }
            result => result?,
        };
        for ((address, data), reply) in writes.iter().zip(&replies) {
            check_written(reply, *address, data.len())?;
        }
        let mut data = vec![];
        for ((address, len), reply) in reads.iter().zip(&replies[writes.len()..]) {
            data.push(read_data(reply, *address, *len)?);
        }

        let word = |i: usize| u32::from_be_bytes(data[0][4 * i..4 * i + 4].try_into().unwrap());
        if word(0) != MAGIC {
            return Ok(vec![]);
        }
        if !self.ready {
            // Its counters as it set them; this window was read before they were known.
            self.ready = true;
            self.out_tail = word(2);
            self.in_head = word(3);
            self.in_tail = word(4);
            self.written_counters = (self.out_tail, self.in_head);
            return Ok(vec![]);
        }
        let out_head = word(1);
        self.in_tail = word(4);
        // The counters were read before the ring, and the console writes its bytes before the head
        // that publishes them, so every byte below out_head is in the window.
        let count = out_head.wrapping_sub(self.out_tail);
        if count > RING {
            return Err(GdbError::Protocol(format!("console out ring head {out_head} tail {}", self.out_tail)));
        }
        let count = count.min(WINDOW) as usize;
        self.partial.extend_from_slice(&data[1..].concat()[..count]);
        self.out_tail = self.out_tail.wrapping_add(count as u32);
        Ok(unframe(&mut self.partial))
    }
}

impl Link for Console {
    fn send(&mut self, peer: u8, datagram: Vec<u8>) {
        self.to_console.push_back((peer, datagram));
    }

    fn exchange(&mut self) -> std::result::Result<Vec<Datagram>, LinkError> {
        self.exchange_gdb().map_err(LinkError::from)
    }

    fn average_round_trip(&self) -> Duration {
        self.gdb.round_trip_total / self.gdb.round_trips.max(1)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_mailbox_comes_from_the_symbols() {
        let dir = std::env::temp_dir().join(format!("sm64coopdx-online-test-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("syms.txt");
        std::fs::write(&path, "802ead70 B gSomethingElse\nffffffff802ead80 B gN64LinkMailbox\n").unwrap();
        assert_eq!(mailbox_from_symbols(path.to_str().unwrap()), Ok(0xA02E_AD80));
        std::fs::write(&path, "802ead70 B gSomethingElse\n").unwrap();
        assert!(mailbox_from_symbols(path.to_str().unwrap()).is_err());
    }

    #[test]
    fn ares_pieces_keep_unaligned_words_from_ares() {
        let d: Vec<u8> = (1..=8).collect();
        assert_eq!(ares_pieces(0x1001, &d), vec![(0x1001, vec![1]), (0x1002, (2..=8).collect())]);
        assert_eq!(ares_pieces(0x1006, &d[..4]), vec![(0x1006, vec![1]), (0x1007, vec![2, 3, 4])]);
        assert_eq!(ares_pieces(0x1003, &d[..2]), vec![(0x1003, vec![1]), (0x1004, vec![2])]);
        assert_eq!(ares_pieces(0x1004, &d), vec![(0x1004, d.clone())]);
        assert_eq!(ares_pieces(0x1002, &d[..2]), vec![(0x1002, vec![1, 2])]);
        assert_eq!(ares_pieces(0x1001, &d[..5]), vec![(0x1001, d[..5].to_vec())]);
    }

    #[test]
    fn ring_writes_wrap() {
        let writes = Console::ring_writes(0x1000, RING - 2, &[1, 2, 3, 4]);
        assert_eq!(writes, vec![(0x1000 + RING - 2, vec![1, 2]), (0x1000, vec![3, 4])]);
        assert_eq!(Console::ring_writes(0x1000, RING + 5, &[7]), vec![(0x1005, vec![7])]);
    }
}
