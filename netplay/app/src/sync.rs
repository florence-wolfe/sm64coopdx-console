//! A host's character packs, sent to each guest's app as it joins, so every console in the game has the same
//! characters in the same order: the guest's app asks for the packs' list, its player says yes (seeing what
//! they are and how much is to come), and it asks for the pieces of those it hasn't (packs.rs's received/,
//! by checksum), again for any that don't come, then puts them in its console before the console joins
//! (relay.rs). The host's app answers each request as it comes and keeps nothing for it.

use crate::download;
use crate::packs::{self, Packs};
use crate::sc64::PACKS_ROOM;
use sm64coopdx_online_proto::{CHUNK, Fetch, LIST_PAGE, Offered, Peer};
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
        return Err(format!("The host's game has {} packs, more than a console's game takes ({MOST_PACKS}).", list.len()));
    }
    let bytes: usize = list.iter().map(|p| p.size as usize).sum();
    if bytes > PACKS_ROOM {
        return Err(format!("The host's packs are {}: a SummerCart64 has room for {}.", size_text(bytes), size_text(PACKS_ROOM)));
    }
    Ok(())
}

/// Writes the packs that came into the guest's folder (received/, each by its checksum), and gives every pack's
/// file, in the list's order: those the guest made of their own of the host's mods (make_own), the player's own; and
/// characters' moves that they have none of (without) left out.
pub fn keep(folder: &Path, list: &[Offered], files: Vec<(usize, Vec<u8>)>) -> Result<Vec<PathBuf>, String> {
    let dir = folder.join(packs::RECEIVED);
    std::fs::create_dir_all(&dir).map_err(|e| format!("Can't make {}: {e}", dir.display()))?;
    for (i, bytes) in files {
        let path = packs::received(folder, &list[i]);
        std::fs::write(&path, bytes).map_err(|e| format!("Can't write {}: {e}", path.display()))?;
    }
    Ok(list
        .iter()
        .filter(|p| !without(folder, p))
        .map(|p| {
            let received = packs::received(folder, p);
            if received.exists() { received } else { own_pack(folder, p.checksum).unwrap_or(received) }
        })
        .collect())
}

/// Whether the guest has a pack of the host's: one sent before, or its own of the checksum; or plays without it, being
/// characters' moves of a mod that it can't get.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Have {
    Yes,
    No,
    Without,
}

pub fn have(folder: &Path, pack: &Offered) -> Have {
    if packs::have(folder, pack) || own_pack(folder, pack.checksum).is_some() {
        Have::Yes
    } else if pack.moves && pack.source.is_none() {
        Have::Without
    } else {
        Have::No
    }
}

/// Whether the guest plays without a pack of the host's: characters' moves, which are code, of a mod that the guest hasn't.
fn without(folder: &Path, pack: &Offered) -> bool {
    pack.moves && own_pack(folder, pack.checksum).is_none()
}

/// Those of the host's packs made of mods it downloaded, which the guest hasn't, made the guest's own: each one's mod
/// downloaded from its address (a mods.sm64coopdx.com version's own: no other address of a host's naming is gone to),
/// the host's file by its SHA-256, and made packs in the folder (library.rs), the host's pack among them as its
/// checksum has it; so that no level or code of the host's is put in the guest's console (own_code).
pub fn make_own(folder: &Path, list: &[Offered]) -> Result<(), String> {
    for p in list {
        let Some(source) = &p.source else { continue };
        if have(folder, p) == Have::Yes {
            continue;
        }
        if !download::site_version(&source.url) {
            return Err(format!(
                "The host's game has a pack made of a mod at {}, which isn't a mods.sm64coopdx.com mod's version: the app \
                 downloads no other of a host's word.",
                source.url
            ));
        }
        let d = download::add(&source.url, folder)?;
        if download::sha256_bytes(&d.sha256) != Some(source.sha256) {
            return Err(format!("{}: not the host's file (its SHA-256 isn't the host's).", source.url));
        }
        crate::library::make(folder, &d.file)?;
        if own_pack(folder, p.checksum).is_none() {
            return Err(format!("{}: made, its packs aren't the host's ({:08x} among them).", source.url, p.checksum));
        }
    }
    Ok(())
}

/// The packs to put in a guest's console, the host's (`paths`, as they came), but for each with levels or mods' code
/// in it, which the console would run as they come (check.rs doesn't read them through), the player's own pack of its
/// checksum (one in their folder, a mod's made there or another): the app puts no level or code a host sends in a
/// console. Why not, if the player has none of one.
pub fn own_code(folder: &Path, host: &str, paths: Vec<PathBuf>) -> Result<Vec<PathBuf>, String> {
    let mut out = vec![];
    for path in paths {
        let file = std::fs::read(&path).map_err(|e| format!("Can't read {}: {e}", path.display()))?;
        match packs::code(&file) {
            Some((checksum, run)) if run != 0 => out.push(own_pack(folder, checksum).ok_or_else(|| {
                format!(
                    "{host}'s game has {}, which your console can only have of your own copy of the mod: add it by its page's \
                     address, or put it in your folder, the same version as {host}'s, and join again.",
                    packs::description(&file)
                )
            })?),
            _ => out.push(path),
        }
    }
    Ok(out)
}

/// The player's own pack of a checksum, if they have one: in their folder, or made of a mod there (converted/'s),
/// not one a host sent (received/'s).
fn own_pack(folder: &Path, checksum: u32) -> Option<PathBuf> {
    let files = |dir: PathBuf| std::fs::read_dir(dir).into_iter().flatten().flatten().map(|e| e.path());
    let made = files(folder.join(crate::library::CONVERTED)).filter(|p| p.is_dir()).flat_map(files);
    files(folder.to_path_buf())
        .chain(made)
        .filter(|p| p.extension().is_some_and(|e| e == "pack"))
        .find(|p| packs::summary(p).is_some_and(|(c, _)| c == checksum))
}

/// Where a guest is with the host's packs, as the host's player list says it.
pub fn fetch_text(fetch: Fetch) -> String {
    match fetch {
        Fetch::Deciding => "deciding on your packs".into(),
        Fetch::Downloading { got, all } => format!("getting your packs: {} of {}", size_text(got as usize), size_text(all as usize)),
        Fetch::Loading => "putting your packs in their console".into(),
    }
}

/// "1.2 MB", "340 KB".
pub fn size_text(bytes: usize) -> String {
    if bytes >= 1 << 20 { format!("{:.1} MB", bytes as f64 / f64::from(1 << 20)) } else { format!("{} KB", bytes.div_ceil(1024)) }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;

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
        let files = [packs::named_pack(7, &["Toadette"], 5000), packs::named_pack(7, &["Peach", "Daisy"], 2048 - 304), packs::named_pack(7, &["Sonic"], 30)];
        let packs = host("whole", &files);
        let (list, got, _) = run(&packs, 0);
        assert_eq!(list.iter().map(|p| p.description.as_str()).collect::<Vec<_>>(), ["Toadette", "Peach, Daisy", "Sonic"]);
        assert_eq!(list.iter().map(|p| p.size as usize).collect::<Vec<_>>(), files.iter().map(Vec::len).collect::<Vec<_>>());
        assert_eq!(got.files().into_iter().map(|(_, f)| f).collect::<Vec<_>>(), files);
    }

    #[test]
    fn what_s_lost_on_the_way_is_asked_for_again() {
        let files: Vec<Vec<u8>> = (0..30).map(|i| packs::named_pack(7, &[&format!("Character {i}")], 10_000 + i * 333)).collect();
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

    /// `file` (a pack and its end mark) said to have a level (at 28) or a mod's code (at 30), its checksum made again.
    fn with_code(mut file: Vec<u8>, at: usize) -> Vec<u8> {
        let size = file.len() - 32;
        file[at..at + 2].copy_from_slice(&1u16.to_be_bytes());
        file[24..28].fill(0);
        let checksum = packs::crc32(&[&file[..size]]);
        file[24..28].copy_from_slice(&checksum.to_be_bytes());
        file
    }

    /// A host's pack with levels or mods' code in it never goes in the guest's console: the player's own of its checksum
    /// does (a mod's made in their folder), and without one they don't join; the host's others go as they came.
    #[test]
    fn a_host_s_code_is_never_put_in_a_guest_s_console() {
        let level = with_code(packs::named_pack(7, &[], 200), 28);
        assert!(own_code(&dir("level-guest"), "Host", vec![{
            let path = dir("level-host").join("level.pack");
            std::fs::write(&path, &level).unwrap();
            path
        }]).is_err());
        let files = [packs::named_pack(7, &["Toadette"], 300), with_code(packs::named_pack(7, &["Flood"], 3000), 30)];
        let packs = host("code", &files);
        let (list, got, _) = run(&packs, 0);
        let folder = dir("code-guest");
        let paths = keep(&folder, &list, got.files()).unwrap();
        let why = own_code(&folder, "Host", paths.clone()).unwrap_err();
        assert!(why.contains("Host's game has Flood"), "{why}");
        // the same pack, the player's own
        let own = folder.join(crate::library::CONVERTED).join("Flood Expanded").join("Flood.pack");
        std::fs::create_dir_all(own.parent().unwrap()).unwrap();
        std::fs::write(&own, &files[1]).unwrap();
        assert_eq!(own_code(&folder, "Host", paths.clone()).unwrap(), [paths[0].clone(), own]);
        assert!(packs::load(&own_code(&folder, "Host", paths).unwrap()).is_ok());
    }

    /// Characters' moves are code too, but a guest without the mod joins all the same, and isn't sent them: its characters play
    /// as coopdx's own; one with the mod has its own copy's.
    #[test]
    fn a_guest_without_the_mod_goes_without_its_characters_moves() {
        let mut moves = with_code(packs::named_pack(7, &["Sonic"], 3000), 30);
        let row = 32 + 136; // its mod's, after its character's
        moves[row..row + 56].fill(0);
        moves[row..row + 5].copy_from_slice(b"Extra");
        moves[row + 52..row + 56].copy_from_slice(&2u32.to_be_bytes());
        let moves = with_code(moves, 30); // (its checksum again)
        let files = [packs::named_pack(7, &["Toadette"], 300), moves];
        let packs = host("moves", &files);
        let list = packs.offered();
        assert_eq!(list.iter().map(|p| (p.moves, p.description.as_str())).collect::<Vec<_>>(), [(false, "Toadette"), (true, "Sonic, Extra's moves")]);
        assert_eq!(packs.mods(), Vec::<String>::new());
        let folder = dir("moves-guest");
        assert_eq!(list.iter().map(|p| have(&folder, p)).collect::<Vec<_>>(), [Have::No, Have::Without]);
        let paths = keep(&folder, &list, vec![(0, files[0].clone())]).unwrap();
        assert_eq!(own_code(&folder, "Host", paths.clone()).unwrap(), [packs::received(&folder, &list[0])]);
        let own = folder.join(crate::library::CONVERTED).join("Extra").join("_moves.pack");
        std::fs::create_dir_all(own.parent().unwrap()).unwrap();
        std::fs::write(&own, &files[1]).unwrap();
        assert_eq!(list.iter().map(|p| have(&folder, p)).collect::<Vec<_>>(), [Have::Yes, Have::Yes]);
        let paths = keep(&folder, &list, vec![]).unwrap();
        assert_eq!(own_code(&folder, "Host", paths).unwrap(), [packs::received(&folder, &list[0]), own]);
    }

    /// A host's pack made of a mod it downloaded is offered with the mod's address and SHA-256; a guest's app goes to
    /// no address a host names but a mods.sm64coopdx.com version's own.
    #[test]
    fn a_pack_of_a_downloaded_mod_is_offered_with_its_source() {
        let folder = dir("source-host");
        std::fs::create_dir_all(folder.join("converted/m.zip")).unwrap();
        let pack = folder.join("converted/m.zip/Toad.pack");
        std::fs::write(&pack, packs::named_pack(7, &["Toad"], 100)).unwrap();
        let url = "https://mods.sm64coopdx.com/mods/m.1/version/5/download";
        let index = serde_json::json!([{ "page": "https://mods.sm64coopdx.com/mods/m.1/", "from": url, "file": "m.zip", "sha256": "ab".repeat(32) }]);
        std::fs::write(folder.join(download::INDEX), index.to_string()).unwrap();
        let offered = packs::load(&[pack]).unwrap().offered();
        assert_eq!(offered[0].source, Some(sm64coopdx_online_proto::Source { url: url.into(), sha256: [0xAB; 32] }));
        // a host naming another address: none gone to
        let mut other = offered.clone();
        other[0].source.as_mut().unwrap().url = "https://example.com/mod.zip".into();
        other[0].checksum ^= 1;
        let why = make_own(&dir("source-guest"), &other).unwrap_err();
        assert!(why.contains("isn't a mods.sm64coopdx.com mod's version"), "{why}");
    }

    /// The host's Flood (made of the site's mod in HOST_FOLDER, as the app's library makes it): a guest with
    /// nothing makes its own of the same file from the site, the host's pack by its checksum, which joining puts in.
    #[test]
    #[ignore]
    fn a_guest_makes_its_own_of_the_host_s_mod() {
        let host = PathBuf::from(std::env::var("HOST_FOLDER").unwrap());
        let made = std::fs::read_dir(host.join("converted")).unwrap().flatten().map(|e| e.path().join("_game.pack")).find(|p| p.exists()).unwrap();
        let offered = packs::load(&[made]).unwrap().offered();
        assert!(offered[0].source.is_some());
        let guest = dir("own-guest");
        make_own(&guest, &offered).unwrap();
        let paths = keep(&guest, &offered, vec![]).unwrap();
        assert!(paths[0].starts_with(guest.join("converted")), "{}", paths[0].display());
        let paths = own_code(&guest, "Host", paths).unwrap();
        assert_eq!(packs::load(&paths).unwrap().offered()[0].checksum, offered[0].checksum);
        println!("the guest's own: {}", paths[0].display());
    }

    #[test]
    fn a_guest_keeps_what_it_got_and_has_it_next_time() {
        let files = [packs::named_pack(7, &["Toadette"], 3000)];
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
        let half = Offered { size: (PACKS_ROOM / 2) as u32, checksum: 1, description: "Half".into(), source: None, moves: false };
        assert!(check(&[half.clone(), half.clone()]).is_ok());
        let more = Offered { size: 1, checksum: 2, description: "More".into(), source: None, moves: false };
        assert!(check(&[half.clone(), half, more]).unwrap_err().contains("room for"));
        assert!(check(&[]).is_ok());
        let many = vec![Offered { size: 1000, checksum: 1, description: "One".into(), source: None, moves: false }; MOST_PACKS + 1];
        assert!(check(&many).unwrap_err().contains("more than"));
    }
}
