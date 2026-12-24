//! Minimal client for Ares's GDB debug server (GDB remote serial protocol): memory reads and writes.
//!
//! Ares answers requests at points in its emulation loop, so a lone request can wait over 10 ms while
//! the game is busy. `batch` sends several requests at once and reads their answers in order, which
//! costs about one wait for the lot.

use std::fmt;
use std::io::{self, BufRead, BufReader, Read, Write};
use std::net::TcpStream;
use std::time::{Duration, Instant};

const TIMEOUT: Duration = Duration::from_secs(5);
/// The stops for exceptions the game handles itself, each of which Ares halts for and tells the debugger of: a floating
/// point one (SIGFPE), as the console's FPU leaves NaNs and denormals to software (n64/src/fpu.c); and a TLB miss
/// (SIGSEGV), a page of code or data to copy in from the cartridge (n64/src/paging.c).
const STOPS_HANDLED: [&str; 2] = ["S08", "S0b"];

#[derive(Debug)]
pub enum GdbError {
    /// Ares halted the emulation with a debugger attached, which it does when the console is reset
    /// or powered on.
    Stopped(String),
    Io(io::Error),
    Protocol(String),
}

impl From<io::Error> for GdbError {
    fn from(e: io::Error) -> GdbError {
        if e.kind() == io::ErrorKind::UnexpectedEof {
            return GdbError::Io(io::Error::new(io::ErrorKind::ConnectionAborted, "Ares closed the debug connection"));
        }
        GdbError::Io(e)
    }
}

impl fmt::Display for GdbError {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        match self {
            GdbError::Stopped(stop) => write!(f, "Ares stopped the emulation ({stop}): the console was reset or powered on"),
            GdbError::Io(e) => write!(f, "{e}"),
            GdbError::Protocol(e) => write!(f, "{e}"),
        }
    }
}

pub type Result<T> = std::result::Result<T, GdbError>;

pub fn read_request(address: u32, len: usize) -> String {
    format!("m{address:x},{len:x}")
}

pub fn write_request(address: u32, data: &[u8]) -> String {
    let hex: String = data.iter().map(|b| format!("{b:02x}")).collect();
    format!("M{address:x},{:x}:{hex}", data.len())
}

pub fn read_data(reply: &str, address: u32, len: usize) -> Result<Vec<u8>> {
    let bad = || GdbError::Protocol(format!("reading {len} bytes at {address:#x}: reply {reply:?}"));
    if reply.len() != 2 * len || !reply.is_ascii() {
        return Err(bad());
    }
    (0..len).map(|i| u8::from_str_radix(&reply[2 * i..2 * i + 2], 16).map_err(|_| bad())).collect()
}

pub fn check_written(reply: &str, address: u32, len: usize) -> Result<()> {
    if reply != "OK" {
        return Err(GdbError::Protocol(format!("writing {len} bytes at {address:#x}: {reply}")));
    }
    Ok(())
}

fn packet(data: &str) -> Vec<u8> {
    let sum = data.bytes().fold(0u8, |s, b| s.wrapping_add(b));
    format!("${data}#{sum:02x}").into_bytes()
}

pub struct Gdb {
    writer: TcpStream,
    reader: BufReader<TcpStream>,
    /// A stop reply that came in among the replies.
    stop: Option<String>,
    pub round_trips: u32,
    pub round_trip_total: Duration,
    pub last_round_trip: Duration,
}

impl Gdb {
    /// Ares listens on IPv6 localhost only; "localhost" tries both.
    pub fn connect(port: u16) -> Result<Gdb> {
        let stream = TcpStream::connect(("localhost", port))?;
        stream.set_nodelay(true)?;
        stream.set_read_timeout(Some(TIMEOUT))?;
        let mut gdb = Gdb {
            writer: stream.try_clone()?,
            reader: BufReader::new(stream),
            stop: None,
            round_trips: 0,
            round_trip_total: Duration::ZERO,
            last_round_trip: Duration::ZERO,
        };
        // Ares disconnects a client whose first message doesn't open the way GDB's does: an ack, then
        // qSupported.
        gdb.writer.write_all(b"+")?;
        gdb.batch(&["qSupported:swbreak+".to_string()])?;
        Ok(gdb)
    }

    fn packet_in(&mut self) -> Result<String> {
        loop {
            let mut b = [0u8];
            self.reader.read_exact(&mut b)?;
            match b[0] {
                b'$' => break,
                b'-' => return Err(GdbError::Protocol("Ares asked for a resend".into())),
                _ => {} // acks ('+')
            }
        }
        let mut payload = Vec::new();
        self.reader.read_until(b'#', &mut payload)?;
        if payload.pop() != Some(b'#') {
            return Err(io::Error::from(io::ErrorKind::UnexpectedEof).into());
        }
        let mut checksum = [0u8; 2]; // TCP already guarantees integrity
        self.reader.read_exact(&mut checksum)?;
        self.writer.write_all(b"+")?;
        if payload.contains(&b'*') {
            return Err(GdbError::Protocol("run-length encoded reply, not supported".into()));
        }
        String::from_utf8(payload).map_err(|_| GdbError::Protocol("reply isn't text".into()))
    }

    /// The reply to a request. A stop reply ('S' and a signal number, which no read, write or
    /// qSupported reply starts with) is Ares's answer to our earlier 'c', sent when the emulation
    /// halts; the requests still get their own replies after it. One for an exception the game handles is
    /// resumed at once ('c', which gets no answer until the next stop).
    fn reply(&mut self) -> Result<String> {
        loop {
            let reply = self.packet_in()?;
            if !reply.starts_with('S') {
                return Ok(reply);
            }
            if STOPS_HANDLED.contains(&reply.as_str()) {
                self.writer.write_all(&packet("c"))?;
            } else {
                self.stop = Some(reply);
            }
        }
    }

    /// Sends the requests together and returns their replies in order.
    pub fn batch(&mut self, requests: &[String]) -> Result<Vec<String>> {
        let bytes: Vec<u8> = requests.iter().flat_map(|r| packet(r)).collect();
        let sent = Instant::now();
        self.writer.write_all(&bytes)?;
        let replies = requests.iter().map(|_| self.reply()).collect::<Result<Vec<_>>>()?;
        self.last_round_trip = sent.elapsed();
        self.round_trips += 1;
        self.round_trip_total += self.last_round_trip;
        match self.stop.take() {
            Some(stop) => Err(GdbError::Stopped(stop)),
            None => Ok(replies),
        }
    }

    /// Ares halts the emulation when a client connects. 'c' resumes it and gets no reply (none until
    /// a breakpoint, and we set none); Ares still answers memory reads and writes while running.
    /// Before the emulated console has powered on, Ares answers 'c' at once with a stop and stays
    /// halted, so this repeats 'c' until one goes unanswered, or is by a stop for an exception the game
    /// handles: only a console that runs has those, and one loading its pages has one every few milliseconds.
    pub fn resume(&mut self) -> Result<()> {
        loop {
            self.writer.write_all(&packet("c"))?;
            self.reader.get_ref().set_read_timeout(Some(Duration::from_millis(300)))?;
            let answer = self.packet_in();
            self.reader.get_ref().set_read_timeout(Some(TIMEOUT))?;
            match answer {
                Ok(stop) if STOPS_HANDLED.contains(&stop.as_str()) => {
                    self.writer.write_all(&packet("c"))?;
                    return Ok(());
                }
                Ok(_) => std::thread::sleep(Duration::from_millis(200)),
                Err(GdbError::Io(e)) if matches!(e.kind(), io::ErrorKind::WouldBlock | io::ErrorKind::TimedOut) => {
                    return Ok(());
                }
                Err(e) => return Err(e),
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn requests() {
        assert_eq!(read_request(0xA0270000, 0x14), "ma0270000,14");
        assert_eq!(write_request(0xA0270008, &[0, 1, 0xAB]), "Ma0270008,3:0001ab");
        assert_eq!(packet("c"), b"$c#63");
    }

    /// A stand-in for Ares: answers the opening, then each batch with the replies in `script` (raw
    /// packets), and records the requests it got.
    fn fake_ares(script: Vec<&'static str>) -> (u16, std::thread::JoinHandle<Vec<u8>>) {
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let port = listener.local_addr().unwrap().port();
        let handle = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            let mut got = vec![];
            let mut buf = [0u8; 256];
            for reply in script {
                let n = stream.read(&mut buf).unwrap_or(0);
                got.extend_from_slice(&buf[..n]);
                if n == 0 || stream.write_all(reply.as_bytes()).is_err() {
                    break; // (the client gone, all it wanted answered)
                }
            }
            let _ = stream.set_read_timeout(Some(Duration::from_millis(500))); // (nothing to wait for, if it's gone)
            while let Ok(n @ 1..) = stream.read(&mut buf) {
                got.extend_from_slice(&buf[..n]);
            }
            got
        });
        (port, handle)
    }

    #[test]
    fn a_stop_for_an_exception_the_game_handles_is_resumed() {
        // Ares halts for each exception the game's FPU emulation handles: the stop arrives among the
        // replies, and the game goes on after a 'c'. Any other stop is a reset.
        let (port, ares) = fake_ares(vec!["+$OK#9a", "$S08#b3$00ff#00"]);
        let mut gdb = Gdb::connect(port).unwrap();
        let replies = gdb.batch(&[read_request(0xA0270000, 2)]).unwrap();
        assert_eq!(replies, ["00ff"]);
        drop(gdb);
        assert_eq!(String::from_utf8(ares.join().unwrap()).unwrap().matches("$c#63").count(), 1);
        // so do the console's pages, copied in from the cartridge as they're first run or read, each a TLB miss
        // (n64/src/paging.c): hundreds in a second at times, so resumed at once, with no wait for an answer
        let (port, ares) = fake_ares(vec!["+$OK#9a", "$S0b#dd$00ff#00$S0b#dd$01#00"]);
        let mut gdb = Gdb::connect(port).unwrap();
        let sent = Instant::now();
        let replies = gdb.batch(&[read_request(0xA0270000, 2), read_request(0xA0270004, 1)]).unwrap();
        assert_eq!(replies, ["00ff", "01"]);
        assert!(sent.elapsed() < Duration::from_millis(200), "{:?}", sent.elapsed());
        drop(gdb);
        assert_eq!(String::from_utf8(ares.join().unwrap()).unwrap().matches("$c#63").count(), 2);
        let (port, _ares) = fake_ares(vec!["+$OK#9a", "$S10#b8$00ff#00"]);
        let mut gdb = Gdb::connect(port).unwrap();
        assert!(matches!(gdb.batch(&[read_request(0xA0270000, 2)]), Err(GdbError::Stopped(s)) if s == "S10"));
    }

    #[test]
    fn a_console_loading_its_pages_is_resumed_once() {
        // each 'c' answered by the next page's stop: it went on, one each 200 ms, for as long as there were pages
        let (port, ares) = fake_ares(vec!["+$OK#9a", "$S10#b4", "$S0b#e5", "$S0b#e5", "$S0b#e5", "$S0b#e5"]);
        let mut gdb = Gdb::connect(port).unwrap();
        let sent = Instant::now();
        gdb.resume().unwrap();
        assert!(sent.elapsed() < Duration::from_millis(400), "{:?}", sent.elapsed());
        drop(gdb);
        ares.join().unwrap();
    }

    #[test]
    fn replies() {
        assert_eq!(read_data("0001ab", 0, 3).unwrap(), vec![0, 1, 0xAB]);
        assert!(read_data("0001a", 0, 3).is_err());
        assert!(read_data("E01", 0, 3).is_err());
        assert!(check_written("OK", 0, 1).is_ok());
        assert!(check_written("E01", 0, 1).is_err());
    }
}
