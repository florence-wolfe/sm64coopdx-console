//! A host's character packs, sent to each guest's app as it joins, so every console in the game has the same
//! characters in the same order: the guest's app asks for the packs' list, its player says yes (seeing what
//! they are and how much is to come), and it asks for the pieces of those it hasn't (packs.rs's received/,
//! by checksum), again for any that don't come, then puts them in its console before the console joins
//! (relay.rs). The host's app answers each request as it comes and keeps nothing for it.

use crate::packs::{self, Packs};
use crate::sc64::PACKS_ROOM;
use sm64coopdx_online_proto::{CHUNK, LIST_PAGE, Offered, Peer};
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant};

/// Requests asked again when nothing's come for them this long.
const RESEND: Duration = Duration::from_millis(500);
/// Pieces asked for and not yet come, at most.
const WINDOW: usize = 64;
/// The most packs a console's game takes (n64/src/characters.h's N64_PACKS_DELIVERED_MAX).
const MOST_PACKS: usize = 64;

/// Host: its answer to a guest's request about its packs, if it's one.
pub fn answer(packs: &Packs, request: &Peer) -> Option<Peer> {
    match *request {
        Peer::ListWant { page } => {
            let offered = packs.offered();
            let pages = offered.len().div_ceil(LIST_PAGE).max(1);
            let entries = offered.into_iter().skip(usize::from(page) * LIST_PAGE).take(LIST_PAGE).collect();
            Some(Peer::List { page, pages: pages as u8, entries })
        }
        Peer::ChunkWant { pack, chunk } => {
            let file = packs.file(usize::from(pack))?;
            let at = usize::try_from(chunk).ok()?.checked_mul(CHUNK)?;
            let data = file.get(at..(at + CHUNK).min(file.len()))?;
            (!data.is_empty()).then(|| Peer::Chunk { pack, chunk, data: data.to_vec() })
        }
        _ => None,
    }
}

/// A pack being sent: its place in the list, its bytes so far, which pieces have come.
struct Incoming {
    index: u8,
    bytes: Vec<u8>,
    got: Vec<bool>,
}

/// The pieces of the host's packs a guest's app wants, asked for again until they've come.
pub struct Download {
    packs: Vec<Incoming>,
    asked: HashMap<(usize, u32), Instant>,
    /// The next piece never asked for: a pack (in packs) and a piece.
    next: (usize, u32),
}

impl Download {
    /// The packs of the list to get (by their places in it).
    pub fn new(list: &[Offered], get: &[usize]) -> Download {
        let packs = get
            .iter()
            .map(|&i| {
                let size = list[i].size as usize;
                Incoming { index: i as u8, bytes: vec![0; size], got: vec![false; size.div_ceil(CHUNK)] }
            })
            .collect();
        Download { packs, asked: HashMap::new(), next: (0, 0) }
    }

    /// The requests to send now: those asked RESEND ago again, then new ones up to WINDOW waited for.
    pub fn wants(&mut self, now: Instant) -> Vec<Peer> {
        let mut out = vec![];
        for (&(p, chunk), at) in self.asked.iter_mut() {
            if now.duration_since(*at) >= RESEND {
                *at = now;
                out.push(Peer::ChunkWant { pack: self.packs[p].index, chunk });
            }
        }
        while self.asked.len() < WINDOW && self.next.0 < self.packs.len() {
            let (p, chunk) = self.next;
            if !self.packs[p].got[chunk as usize] {
                self.asked.insert((p, chunk), now);
                out.push(Peer::ChunkWant { pack: self.packs[p].index, chunk });
            }
            self.next = if chunk as usize + 1 < self.packs[p].got.len() { (p, chunk + 1) } else { (p + 1, 0) };
        }
        out
    }

    /// A piece that's come (one of another pack, or the wrong size, is left).
    pub fn take(&mut self, index: u8, chunk: u32, data: &[u8]) {
        let Some(p) = self.packs.iter().position(|p| p.index == index) else { return };
        let pack = &mut self.packs[p];
        let at = chunk as usize * CHUNK;
        if pack.got.get(chunk as usize) != Some(&false) || data.len() != CHUNK.min(pack.bytes.len() - at) {
            return;
        }
        pack.bytes[at..at + data.len()].copy_from_slice(data);
        pack.got[chunk as usize] = true;
        self.asked.remove(&(p, chunk));
    }

    /// The bytes come, and to come.
    pub fn progress(&self) -> (usize, usize) {
        let got = self.packs.iter().map(|p| p.got.iter().filter(|&&g| g).count() * CHUNK).sum::<usize>();
        let all = self.packs.iter().map(|p| p.bytes.len()).sum::<usize>();
        (got.min(all), all)
    }

    pub fn done(&self) -> bool {
        self.packs.iter().all(|p| p.got.iter().all(|&g| g))
    }

    /// Each pack's place in the list and its file.
    pub fn files(self) -> Vec<(usize, Vec<u8>)> {
        self.packs.into_iter().map(|p| (usize::from(p.index), p.bytes)).collect()
    }
}

/// A guest's side, from the list's first request to the packs' files.
pub struct Guest {
    pages: Vec<Option<Vec<Offered>>>,
    asked: Option<Instant>,
}

impl Default for Guest {
    fn default() -> Guest {
        Guest { pages: vec![None], asked: None }
    }
}

impl Guest {
    /// The list's pages to ask for now (again RESEND after the last asking).
    pub fn wants(&mut self, now: Instant) -> Vec<Peer> {
        if self.asked.is_some_and(|at| now.duration_since(at) < RESEND) {
            return vec![];
        }
        self.asked = Some(now);
        (0..self.pages.len()).filter(|&p| self.pages[p].is_none()).map(|p| Peer::ListWant { page: p as u8 }).collect()
    }

    /// A page that's come.
    pub fn take(&mut self, page: u8, pages: u8, entries: Vec<Offered>) {
        let pages = usize::from(pages).max(1);
        if self.pages.len() != pages {
            self.pages.resize(pages, None);
        }
        if let Some(slot) = self.pages.get_mut(usize::from(page)) {
            *slot = Some(entries);
            self.asked = None; // the next page asked for at once
        }
    }

    /// The whole list, once every page has come.
    pub fn list(&self) -> Option<Vec<Offered>> {
        self.pages.iter().all(Option::is_some).then(|| self.pages.iter().flatten().flatten().cloned().collect())
    }
}

/// What's wrong with a host's list, if anything: more packs than a game takes, or more bytes than the cartridge has
/// room for (before any's asked for).
pub fn check(list: &[Offered]) -> Result<(), String> {
    if list.len() > MOST_PACKS {
        return Err(format!("The host's game has {} character packs, more than a console's game takes ({MOST_PACKS}).", list.len()));
    }
    let bytes: usize = list.iter().map(|p| p.size as usize).sum();
    if bytes > PACKS_ROOM {
        return Err(format!("The host's character packs are {}: a SummerCart64 has room for {}.", size_text(bytes), size_text(PACKS_ROOM)));
    }
    Ok(())
}

/// Writes the packs that came into the guest's folder (received/, each by its checksum), and gives every pack's
/// file, in the list's order.
pub fn keep(folder: &Path, list: &[Offered], files: Vec<(usize, Vec<u8>)>) -> Result<Vec<PathBuf>, String> {
    let dir = folder.join(packs::RECEIVED);
    std::fs::create_dir_all(&dir).map_err(|e| format!("Can't make {}: {e}", dir.display()))?;
    for (i, bytes) in files {
        let path = packs::received(folder, &list[i]);
        std::fs::write(&path, bytes).map_err(|e| format!("Can't write {}: {e}", path.display()))?;
    }
    Ok(list.iter().map(|p| packs::received(folder, p)).collect())
}

/// "1.2 MB", "340 KB".
pub fn size_text(bytes: usize) -> String {
    if bytes >= 1 << 20 { format!("{:.1} MB", bytes as f64 / f64::from(1 << 20)) } else { format!("{} KB", bytes.div_ceil(1024)) }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A pack file as characters.py makes one, with `body` after its header and names in its rows.
    fn pack_file(abi: u32, names: &[&str], body: usize) -> Vec<u8> {
        let mut pack = vec![0u8; 32 + 136 * names.len() + body];
        pack[..8].copy_from_slice(b"N64CPACK");
        let size = pack.len() as u32;
        pack[8..12].copy_from_slice(&size.to_be_bytes());
        pack[12..16].copy_from_slice(&abi.to_be_bytes());
        pack[20..22].copy_from_slice(&(names.len() as u16).to_be_bytes());
        for (i, name) in names.iter().enumerate() {
            pack[32 + 136 * i..32 + 136 * i + name.len()].copy_from_slice(name.as_bytes());
        }
        for (i, b) in pack[32 + 136 * names.len()..].iter_mut().enumerate() {
            *b = (i * 7 % 251) as u8;
        }
        let checksum = packs::crc32(&[&pack]);
        pack[24..28].copy_from_slice(&checksum.to_be_bytes());
        [&pack[..], b"N64CPACK", &[0; 4], &abi.to_be_bytes(), &[0; 16]].concat()
    }

    fn dir(test: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("sm64coopdx-online-sync-{test}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    /// A host's packs, from files written for it.
    fn host(test: &str, files: &[Vec<u8>]) -> Packs {
        let dir = dir(test);
        let paths: Vec<PathBuf> = files.iter().enumerate().map(|(i, f)| {
            let path = dir.join(format!("{i}.pack"));
            std::fs::write(&path, f).unwrap();
            path
        }).collect();
        packs::load(&paths).unwrap()
    }

    /// Sends what a guest asks for through a link that loses every `lose`th packet each way, until it's all come.
    fn run(packs: &Packs, lose: usize) -> (Vec<Offered>, Download, usize) {
        let (mut sent, mut now) = (0usize, Instant::now());
        let mut through = |m: Peer| {
            sent += 1;
            (lose == 0 || sent % lose != 0).then_some(m)
        };
        let mut guest = Guest::default();
        let list = loop {
            for want in guest.wants(now) {
                if let Some(Peer::List { page, pages, entries }) = through(want).and_then(|w| answer(packs, &w)).and_then(&mut through) {
                    guest.take(page, pages, entries);
                }
            }
            if let Some(list) = guest.list() {
                break list;
            }
            now += Duration::from_millis(100);
        };
        let mut download = Download::new(&list, &(0..list.len()).collect::<Vec<_>>());
        let mut rounds = 0;
        while !download.done() {
            for want in download.wants(now) {
                if let Some(Peer::Chunk { pack, chunk, data }) = through(want).and_then(|w| answer(packs, &w)).and_then(&mut through) {
                    download.take(pack, chunk, &data);
                }
            }
            now += Duration::from_millis(100);
            rounds += 1;
            assert!(rounds < 10_000, "it never finished");
        }
        (list, download, rounds)
    }

    #[test]
    fn a_guest_gets_the_host_s_packs_as_they_are() {
        let files = [pack_file(7, &["Toadette"], 5000), pack_file(7, &["Peach", "Daisy"], 2048 - 304), pack_file(7, &["Sonic"], 30)];
        let packs = host("whole", &files);
        let (list, got, _) = run(&packs, 0);
        assert_eq!(list.iter().map(|p| p.description.as_str()).collect::<Vec<_>>(), ["Toadette", "Peach, Daisy", "Sonic"]);
        assert_eq!(list.iter().map(|p| p.size as usize).collect::<Vec<_>>(), files.iter().map(Vec::len).collect::<Vec<_>>());
        assert_eq!(got.files().into_iter().map(|(_, f)| f).collect::<Vec<_>>(), files);
    }

    #[test]
    fn what_s_lost_on_the_way_is_asked_for_again() {
        let files: Vec<Vec<u8>> = (0..30).map(|i| pack_file(7, &[&format!("Character {i}")], 10_000 + i * 333)).collect();
        let packs = host("lossy", &files);
        // every third packet each way lost, and a list of three pages
        let (list, got, rounds) = run(&packs, 3);
        assert_eq!(list.len(), 30);
        assert_eq!(got.files().into_iter().map(|(_, f)| f).collect::<Vec<_>>(), files);
        println!("{rounds} rounds");
    }

    #[test]
    fn a_host_without_packs_lists_none() {
        let packs = packs::load(&[]).unwrap();
        assert_eq!(answer(&packs, &Peer::ListWant { page: 0 }), Some(Peer::List { page: 0, pages: 1, entries: vec![] }));
        let mut guest = Guest::default();
        guest.take(0, 1, vec![]);
        assert_eq!(guest.list(), Some(vec![]));
        // and pieces of packs it hasn't, none
        assert_eq!(answer(&packs, &Peer::ChunkWant { pack: 0, chunk: 0 }), None);
    }

    #[test]
    fn a_guest_keeps_what_it_got_and_has_it_next_time() {
        let files = [pack_file(7, &["Toadette"], 3000)];
        let packs = host("kept", &files);
        let (list, got, _) = run(&packs, 0);
        let folder = dir("kept-guest");
        assert!(!packs::have(&folder, &list[0]));
        let paths = keep(&folder, &list, got.files()).unwrap();
        assert!(packs::have(&folder, &list[0]));
        assert_eq!(std::fs::read(&paths[0]).unwrap(), files[0]);
        // a damaged copy isn't one
        std::fs::write(&paths[0], &files[0][..files[0].len() - 1]).unwrap();
        assert!(!packs::have(&folder, &list[0]));
    }

    #[test]
    fn packs_too_many_or_too_big_for_a_cartridge_are_refused() {
        let half = Offered { size: (PACKS_ROOM / 2) as u32, checksum: 1, description: "Half".into() };
        assert!(check(&[half.clone(), half.clone()]).is_ok());
        let more = Offered { size: 1, checksum: 2, description: "More".into() };
        assert!(check(&[half.clone(), half, more]).unwrap_err().contains("room for"));
        assert!(check(&[]).is_ok());
        let many = vec![Offered { size: 1000, checksum: 1, description: "One".into() }; MOST_PACKS + 1];
        assert!(check(&many).unwrap_err().contains("more than"));
    }
}
