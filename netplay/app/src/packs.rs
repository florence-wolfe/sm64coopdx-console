//! Character packs: characters as files, which the game reads besides its ROM's (n64/src/characters.h in
//! this repository; n64/tools/characters.py makes them). A console's game has only its ROM's until this
//! app, once the game is up, puts the player's packs in the cartridge's memory past the ROM and tells the
//! game, which then has their characters too, until the console is switched off. The game answers with the
//! checksum of each pack it has from there, which must be those of the packs put. In the window the player
//! names the folder they keep packs in and ticks those for a game they host (gui.rs); a guest's game has the
//! host's, which its app is sent (sync.rs) and keeps in the folder's received/.

use crate::link::{Link, PEER_COMPUTER, packs_message, packs_report};
use crate::play::{Ui, log};
use sm64coopdx_online_proto::Offered;
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant};

const MAGIC: &[u8] = b"N64CPACK";
/// A pack's header (struct N64PackHeader), and where its fields are in it.
const HEADER: usize = 32;
const SIZE: usize = 8;
const ABI: usize = 12;
const CHARACTERS: usize = 20;
const CHECKSUM: usize = 24;
/// A row (struct N64CharacterAsset): its name first, 32 bytes.
const ROW: usize = 136;
const ROW_NAME: usize = 32;
/// Where a guest keeps the packs hosts have sent it, in its packs folder, each by its checksum.
pub const RECEIVED: &str = "received";
/// How often the console is asked again (a message to it can be lost), and how long it's waited for: it
/// answers once nothing of a character that goes is drawn or heard any more, seconds at most.
const ASK_EVERY: Duration = Duration::from_millis(500);
const ASK_GIVE_UP: Duration = Duration::from_secs(15);

struct Pack {
    name: String,
    /// The game it was made for (gN64PackAbi).
    abi: u32,
    checksum: u32,
    /// Its file, as read.
    file: Vec<u8>,
    /// Its characters' names.
    characters: Vec<String>,
}

/// The packs to put: one after another and then an end mark (a header with no size), as the game reads
/// them.
pub struct Packs {
    bytes: Vec<u8>,
    packs: Vec<Pack>,
}

/// CRC-32 as zlib's, of the parts one after another.
pub fn crc32(parts: &[&[u8]]) -> u32 {
    let mut crc = !0u32;
    for &byte in parts.iter().copied().flatten() {
        crc ^= u32::from(byte);
        for _ in 0..8 {
            crc = (crc >> 1) ^ (0xEDB8_8320 * (crc & 1));
        }
    }
    !crc
}

/// Reads pack files (each a pack and an end mark: characters.py pack), refusing one that isn't whole.
pub fn load(files: &[PathBuf]) -> Result<Packs, String> {
    let mut packs = Packs { bytes: vec![], packs: vec![] };
    for path in files {
        let name = path.display().to_string();
        let file = std::fs::read(path).map_err(|e| format!("Can't read {name}: {e}"))?;
        if file.len() < 2 * HEADER || !file.starts_with(MAGIC) {
            return Err(format!("{name} isn't a character pack."));
        }
        let word = |at: usize| u32::from_be_bytes(file[at..at + 4].try_into().unwrap());
        let size = file.len() - HEADER;
        // its checksum is of its bytes with the checksum's own as 0
        if word(SIZE) as usize != size || crc32(&[&file[..CHECKSUM], &[0; 4], &file[CHECKSUM + 4..size]]) != word(CHECKSUM) {
            return Err(format!("{name} is damaged: its bytes aren't those it was made with (its size, its checksum)."));
        }
        packs.packs.push(Pack { name, abi: word(ABI), checksum: word(CHECKSUM), characters: names(&file), file: file.clone() });
        packs.bytes.extend_from_slice(&file[..size]);
    }
    packs.bytes.extend_from_slice(MAGIC);
    packs.bytes.resize(packs.bytes.len() + HEADER - MAGIC.len(), 0);
    Ok(packs)
}

impl Packs {
    /// What a host offers its guests: each pack's size, checksum and characters.
    pub fn offered(&self) -> Vec<Offered> {
        self.packs.iter().map(|p| Offered { size: p.file.len() as u32, checksum: p.checksum, description: p.characters.join(", ") }).collect()
    }

    /// A pack's file, by its place.
    pub fn file(&self, index: usize) -> Option<&[u8]> {
        self.packs.get(index).map(|p| &p.file[..])
    }
}

/// Where a guest keeps a pack a host sends it.
pub fn received(folder: &Path, pack: &Offered) -> PathBuf {
    folder.join(RECEIVED).join(format!("{:08x}.pack", pack.checksum))
}

/// Whether a guest has a pack a host offers already: a whole one of its checksum.
pub fn have(folder: &Path, pack: &Offered) -> bool {
    load(&[received(folder, pack)]).is_ok_and(|p| p.packs[0].checksum == pack.checksum && p.packs[0].file.len() as u32 == pack.size)
}

/// How many characters a pack's header says it has.
fn count(header: &[u8]) -> usize {
    usize::from(u16::from_be_bytes([header[CHARACTERS], header[CHARACTERS + 1]]))
}

/// A pack's characters' names, from its rows (those there are).
fn names(file: &[u8]) -> Vec<String> {
    (0..count(file))
        .filter_map(|i| file.get(HEADER + ROW * i..HEADER + ROW * i + ROW_NAME))
        .map(|row| String::from_utf8_lossy(&row[..row.iter().position(|&b| b == 0).unwrap_or(ROW_NAME)]).into_owned())
        .collect()
}

/// A pack file's checksum and characters' names, read from its header and rows only (the rest not read, nor
/// checked): for a list of them.
pub fn summary(path: &Path) -> Option<(u32, Vec<String>)> {
    use std::io::Read;
    let mut file = std::fs::File::open(path).ok()?;
    let mut head = vec![0; HEADER];
    file.read_exact(&mut head).ok()?;
    if !head.starts_with(MAGIC) {
        return None;
    }
    head.resize(HEADER + ROW * count(&head), 0);
    file.read_exact(&mut head[HEADER..]).ok()?;
    Some((u32::from_be_bytes(head[CHECKSUM..CHECKSUM + 4].try_into().unwrap()), names(&head)))
}

/// A pack file as characters.py makes one, with characters of these names and `body` bytes after their rows.
#[cfg(test)]
pub fn named_pack(abi: u32, names: &[&str], body: usize) -> Vec<u8> {
    let mut pack = vec![0u8; HEADER + ROW * names.len() + body];
    pack[..MAGIC.len()].copy_from_slice(MAGIC);
    let size = pack.len() as u32;
    pack[SIZE..SIZE + 4].copy_from_slice(&size.to_be_bytes());
    pack[ABI..ABI + 4].copy_from_slice(&abi.to_be_bytes());
    pack[CHARACTERS..CHARACTERS + 2].copy_from_slice(&(names.len() as u16).to_be_bytes());
    for (i, name) in names.iter().enumerate() {
        pack[HEADER + ROW * i..HEADER + ROW * i + name.len()].copy_from_slice(name.as_bytes());
    }
    for (i, b) in pack[HEADER + ROW * names.len()..].iter_mut().enumerate() {
        *b = (i * 7 % 251) as u8;
    }
    let checksum = crc32(&[&pack]);
    pack[CHECKSUM..CHECKSUM + 4].copy_from_slice(&checksum.to_be_bytes());
    [&pack[..], MAGIC, &[0; 4], &abi.to_be_bytes(), &[0; 16]].concat()
}

/// Asks the console to have the packs in its cartridge's memory, or only its ROM's, again until it answers:
/// the packs its game reads, and the checksums of those it has from there. None: the person left meanwhile.
fn ask(console: &mut dyn Link, have: bool, ui: &mut dyn Ui) -> Result<Option<(u32, Vec<u32>)>, String> {
    let start = Instant::now();
    let mut asked: Option<Instant> = None;
    while !ui.stopped() {
        if asked.is_none_or(|at| at.elapsed() > ASK_EVERY) {
            console.send(PEER_COMPUTER, packs_message(have));
            asked = Some(Instant::now());
        }
        let datagrams = console.exchange().map_err(|e| e.to_string())?;
        for line in console.console_lines() {
            log(ui, line);
        }
        let report = datagrams.into_iter().find_map(|(peer, d)| packs_report(&d).filter(|report| peer == PEER_COMPUTER && report.0 == have));
        if let Some((_, abi, checksums)) = report {
            return Ok(Some((abi, checksums)));
        }
        if start.elapsed() > ASK_GIVE_UP {
            return Err("The console's game didn't answer about its character packs.".into());
        }
        std::thread::sleep(Duration::from_millis(10));
    }
    Ok(None)
}

/// Has the console's game read `packs` and no others besides its ROM's: it's asked to have none from the
/// cartridge's memory (what's there may be an earlier game's), they're put there, and it's asked to have
/// them. False: the person left meanwhile.
pub fn deliver(console: &mut dyn Link, packs: &Packs, ui: &mut dyn Ui) -> Result<bool, String> {
    let Some((abi, _)) = ask(console, false, ui)? else { return Ok(false) };
    if packs.packs.is_empty() {
        return Ok(true);
    }
    if let Some(pack) = packs.packs.iter().find(|pack| pack.abi != abi) {
        return Err(format!("{} was made for another version of the game: make it again for this one.", pack.name));
    }
    log(ui, format!("Sending the console its character packs ({})...", packs.packs.len()));
    console.put_packs(&packs.bytes)?;
    let Some((_, has)) = ask(console, true, ui)? else { return Ok(false) };
    if !has.iter().eq(packs.packs.iter().map(|pack| &pack.checksum)) {
        return Err(format!("The console's game didn't read the character packs as they were sent (it has {} of {}).", has.len(), packs.packs.len()));
    }
    log(ui, "The console has its character packs.");
    Ok(true)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::link::{Datagram, LinkError, PACKS};
    use crate::play::Event;
    use sm64coopdx_online_proto::Code;

    /// A pack file as characters.py makes one: a header, `body`, and an end mark.
    fn pack_file(abi: u32, body: &[u8]) -> Vec<u8> {
        let mut pack = [MAGIC, &((HEADER + body.len()) as u32).to_be_bytes(), &abi.to_be_bytes(), &[0; 16], body].concat();
        let checksum = crc32(&[&pack]);
        pack[CHECKSUM..CHECKSUM + 4].copy_from_slice(&checksum.to_be_bytes());
        [&pack[..], MAGIC, &[0; 4], &abi.to_be_bytes(), &[0; 16]].concat()
    }

    fn files(test: &str, packs: &[Vec<u8>]) -> Vec<PathBuf> {
        let dir = std::env::temp_dir().join(format!("sm64coopdx-online-packs-{test}-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let paths: Vec<PathBuf> = (0..packs.len()).map(|i| dir.join(format!("{i}.pack"))).collect();
        for (path, pack) in paths.iter().zip(packs) {
            std::fs::write(path, pack).unwrap();
        }
        paths
    }

    #[test]
    fn checksums_are_zlibs() {
        assert_eq!(crc32(&[b"123456789"]), 0xCBF4_3926);
        assert_eq!(crc32(&[b"1234", b"", b"56789"]), 0xCBF4_3926);
    }

    #[test]
    fn packs_follow_each_other_up_to_an_end_mark() {
        let (a, b) = (pack_file(7, &[1; 48]), pack_file(7, &[2; 16]));
        let packs = load(&files("chain", &[a.clone(), b.clone()])).unwrap();
        let end_mark = [MAGIC, &[0; 24]].concat();
        assert_eq!(packs.bytes, [&a[..80], &b[..48], &end_mark[..]].concat());
        assert_eq!(packs.packs.iter().map(|p| p.abi).collect::<Vec<_>>(), [7, 7]);
        assert_eq!(packs.packs[1].checksum.to_be_bytes(), b[CHECKSUM..CHECKSUM + 4]);
        // none: only the end mark
        assert_eq!(load(&[]).unwrap().bytes, end_mark);
    }

    #[test]
    fn a_pack_that_isn_t_whole_is_refused() {
        let good = pack_file(7, &[1; 48]);
        let mut flipped = good.clone();
        flipped[40] ^= 1;
        let cut = good[..good.len() - 16].to_vec();
        for (i, bad) in [flipped, cut, b"not a pack at all, though as long as one is, which takes sixty-four bytes".to_vec()].into_iter().enumerate() {
            assert!(load(&files(&format!("bad{i}"), &[bad])).is_err(), "pack {i}");
        }
        assert!(load(&[PathBuf::from("/no/such/pack")]).is_err());
    }

    /// A console's game as n64/src/net.c answers: what it's sent, the packs put in its memory, and
    /// whether it has read them. Its first answer to each request is lost.
    struct Game {
        abi: u32,
        memory: Vec<u8>,
        has: bool,
        sent: Vec<Datagram>,
        heard: u32,
    }

    impl Link for Game {
        fn send(&mut self, peer: u8, datagram: Vec<u8>) {
            self.sent.push((peer, datagram));
        }
        fn exchange(&mut self) -> Result<Vec<Datagram>, LinkError> {
            let mut answers = vec![];
            for (peer, d) in std::mem::take(&mut self.sent) {
                assert_eq!((peer, d[0], d.len()), (PEER_COMPUTER, PACKS, 2));
                if self.has != (d[1] != 0) {
                    self.has = d[1] != 0;
                    self.heard = 0;
                }
                self.heard += 1;
                let mut report = [&[PACKS, d[1]][..], &self.abi.to_be_bytes()].concat();
                // each pack in its memory that's for it, up to the end mark, as n64/src/characters.c reads them
                let mut at = 0;
                while self.has && u32::from_be_bytes(self.memory[at + SIZE..at + SIZE + 4].try_into().unwrap()) != 0 {
                    if self.memory[at + ABI..at + ABI + 4] == self.abi.to_be_bytes() {
                        report.extend_from_slice(&self.memory[at + CHECKSUM..at + CHECKSUM + 4]);
                    }
                    at += u32::from_be_bytes(self.memory[at + SIZE..at + SIZE + 4].try_into().unwrap()) as usize;
                }
                if self.heard > 1 {
                    answers.push((PEER_COMPUTER, report));
                }
            }
            Ok(answers)
        }
        fn average_round_trip(&self) -> Duration {
            Duration::ZERO
        }
        fn put_packs(&mut self, packs: &[u8]) -> Result<(), String> {
            assert!(!self.has, "its memory written while it has the packs there");
            self.memory = packs.to_vec();
            Ok(())
        }
    }

    #[derive(Default)]
    struct Quiet(Vec<String>);

    impl Ui for Quiet {
        fn report(&mut self, event: Event) {
            if let Event::Log(line) = event {
                self.0.push(line);
            }
        }
        fn ask(&mut self, _: &str) {}
        fn answer(&mut self) -> Option<bool> {
            None
        }
        fn retry_code(&mut self, _: &str) -> Option<Code> {
            None
        }
        fn confirm_packs(&mut self, _: &str, _: &[Offered], _: &[bool]) {}
        fn stopped(&self) -> bool {
            false
        }
    }

    fn game(abi: u32, has: bool) -> Game {
        // an earlier game's pack still in its memory
        Game { abi, memory: [&pack_file(abi, &[9; 16])[..48], MAGIC, &[0; 24]].concat(), has, sent: vec![], heard: 0 }
    }

    #[test]
    fn the_game_has_the_packs_sent_and_no_others() {
        let packs = load(&files("deliver", &[pack_file(7, &[1; 48]), pack_file(7, &[2; 16])])).unwrap();
        let mut console = game(7, true);
        assert_eq!(deliver(&mut console, &packs, &mut Quiet::default()), Ok(true));
        assert!(console.has && console.memory == packs.bytes);
        // with none to send, it has none: the earlier game's are no longer read
        let mut console = game(7, true);
        assert_eq!(deliver(&mut console, &load(&[]).unwrap(), &mut Quiet::default()), Ok(true));
        assert!(!console.has);
    }

    #[test]
    fn a_pack_for_another_game_isn_t_sent() {
        let packs = load(&files("other", &[pack_file(7, &[1; 48]), pack_file(8, &[2; 16])])).unwrap();
        let mut console = game(7, false);
        let error = deliver(&mut console, &packs, &mut Quiet::default()).unwrap_err();
        assert!(error.contains("1.pack") && error.contains("another version"), "{error}");
        assert_eq!(console.memory.len(), 80); // as it was
    }

    #[test]
    fn packs_the_game_didn_t_read_are_an_error() {
        // A link that puts nothing (Ares, its ROM without them): the game reads what its memory had.
        struct Unwritten(Game);
        impl Link for Unwritten {
            fn send(&mut self, peer: u8, datagram: Vec<u8>) {
                self.0.send(peer, datagram);
            }
            fn exchange(&mut self) -> Result<Vec<Datagram>, LinkError> {
                self.0.exchange()
            }
            fn average_round_trip(&self) -> Duration {
                Duration::ZERO
            }
        }
        let packs = load(&files("unwritten", &[pack_file(7, &[1; 48])])).unwrap();
        let error = deliver(&mut Unwritten(game(7, false)), &packs, &mut Quiet::default()).unwrap_err();
        assert!(error.contains("as they were sent"), "{error}");
    }
}
