//! Packs: characters, levels and mods' code as files, which the game reads besides its ROM's (n64/src/characters.h in
//! this repository; n64/tools/characters.py makes them, and the app of mods). A console's game has only its ROM's until
//! this app, once the game is up, puts the player's packs in the cartridge's memory past the ROM and tells the
//! game, which then has what's in them too, until the console is switched off. The game answers with the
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
const LEVELS: usize = 28;
const MODS: usize = 30;
/// A row (struct N64CharacterAsset): its name first, 32 bytes; its block's place and size, its relocations'
/// count, and its body's geo layout.
const ROW: usize = 136;
const ROW_NAME: usize = 32;
const ROW_ROM: usize = 36;
const ROW_SIZE: usize = 40;
const ROW_RELOCS: usize = 44;
const ROW_BODY: usize = 48;
/// A level's row (struct N64LevelAsset), and a mod's (struct N64ModAsset): their names first too, and a mod's whether it's
/// one in Lua.
const LEVEL_ROW: usize = 60;
const MOD_ROW: usize = 56;
const MOD_ROW_LUA: usize = 52;
/// Where a guest keeps the packs hosts have sent it, in its packs folder, each by its checksum.
pub const RECEIVED: &str = "received";
/// How often the console is asked again (a message to it can be lost), and how long it's waited for: it
/// answers once nothing of a character that goes is drawn or heard any more, seconds at most.
const ASK_EVERY: Duration = Duration::from_millis(500);
const ASK_GIVE_UP: Duration = Duration::from_secs(15);

/// A number the console's game is made with, of its source (`#define NAME N`).
fn defined(source: &str, name: &str) -> usize {
    let define = format!("#define {name} ");
    let at = source.find(&define).unwrap() + define.len();
    source[at..].split(|c: char| !c.is_ascii_digit()).next().unwrap().parse().unwrap()
}

/// The most levels, and mods in Lua, that the console's game has a place for.
fn most() -> (usize, usize) {
    let of = |source, name| defined(source, name);
    (of(include_str!("../../../n64/src/characters.c"), "MAX_PACK_LEVELS"), of(include_str!("../../../n64/src/lua_calls.c"), "MAX_LUA_MODS"))
}

struct Pack {
    name: String,
    /// The game it was made for (gN64PackAbi).
    abi: u32,
    checksum: u32,
    /// Its file, as read.
    file: Vec<u8>,
    /// The mod it was made of, if the player downloaded it (download.rs).
    source: Option<sm64coopdx_online_proto::Source>,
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
        crate::check::pack(&file[..size]).map_err(|why| format!("{name} has what a console can't be given safely ({why})."))?;
        let source = crate::download::source_of(path);
        packs.packs.push(Pack { name, abi: word(ABI), checksum: word(CHECKSUM), file: file.clone(), source });
        packs.bytes.extend_from_slice(&file[..size]);
    }
    packs.bytes.extend_from_slice(MAGIC);
    packs.bytes.resize(packs.bytes.len() + HEADER - MAGIC.len(), 0);
    let count = |of: fn(&[u8]) -> usize| packs.packs.iter().map(|p| of(&p.file)).sum::<usize>();
    let (levels, games) = (count(|f| half(f, LEVELS)), count(|f| mods(f).filter(|(_, kind)| *kind == Kind::Lua).count()));
    let (most_levels, most_games) = most();
    if games > most_games || levels > most_levels {
        return Err(format!("A console's game takes {most_games} mods' games at once and {most_levels} levels, and these have {games} and {levels}: take some off."));
    }
    Ok(packs)
}

impl Packs {
    /// What a host offers its guests: each pack's size, checksum and characters.
    pub fn offered(&self) -> Vec<Offered> {
        self.packs
            .iter()
            .map(|p| Offered {
                size: p.file.len() as u32,
                checksum: p.checksum,
                description: description(&p.file),
                source: p.source.clone(),
                moves: moves(&p.file),
            })
            .collect()
    }

    /// The names of the mods they have, as the console's Mods lists them.
    pub fn mods(&self) -> Vec<String> {
        self.packs.iter().flat_map(|p| mods(&p.file)).filter(|(_, kind)| *kind != Kind::Moves).map(|(name, _)| name).collect()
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

/// A number in a pack's header.
fn half(header: &[u8], at: usize) -> usize {
    usize::from(u16::from_be_bytes([header[at], header[at + 1]]))
}

/// How many characters a pack's header says it has.
fn count(header: &[u8]) -> usize {
    half(header, CHARACTERS)
}

/// The name a row starts with; None: the file has no such row.
fn name(file: &[u8], row: usize) -> Option<String> {
    let row = file.get(row..row + ROW_NAME)?;
    Some(String::from_utf8_lossy(&row[..row.iter().position(|&b| b == 0).unwrap_or(ROW_NAME)]).into_owned())
}

/// A pack's characters' names, from its rows (those there are).
fn names(file: &[u8]) -> Vec<String> {
    (0..count(file)).filter_map(|i| name(file, HEADER + ROW * i)).collect()
}

/// What a pack's mod is: C, a mod's Lua, or a Character Select mod's characters' moves (n64/src/characters.h's N64ModAsset).
#[derive(PartialEq)]
enum Kind {
    C,
    Lua,
    Moves,
}

/// A pack's mods, from their rows: each one's name, and what it is.
fn mods(file: &[u8]) -> impl Iterator<Item = (String, Kind)> {
    let first = HEADER + ROW * count(file) + LEVEL_ROW * half(file, LEVELS);
    (0..half(file, MODS)).map(move |i| first + MOD_ROW * i).filter_map(|row| {
        let kind = match file.get(row + MOD_ROW_LUA..row + MOD_ROW)? {
            [0, 0, 0, 0] => Kind::C,
            [0, 0, 0, 2] => Kind::Moves,
            _ => Kind::Lua,
        };
        Some((name(file, row)?, kind))
    })
}

/// Whether a pack is characters' moves, which a console can do without: they play as coopdx's own then.
pub fn moves(file: &[u8]) -> bool {
    mods(file).any(|(_, kind)| kind == Kind::Moves)
}

/// What's in a pack, for a player: its characters' and mods' names, and how many levels.
pub fn description(file: &[u8]) -> String {
    let said = |(name, kind)| if kind == Kind::Moves { format!("{name}'s moves") } else { name };
    let mut has: Vec<String> = names(file).into_iter().chain(mods(file).map(said)).collect();
    match half(file, LEVELS) {
        0 => {}
        1 => has.push("1 level".into()),
        n => has.push(format!("{n} levels")),
    }
    has.join(", ")
}

/// A pack file's checksum, and how many levels and mods' code its header says it has: what its console runs as it
/// comes (level scripts, code), which the app doesn't check through (check.rs).
pub fn code(file: &[u8]) -> Option<(u32, u16)> {
    let checksum = u32::from_be_bytes(file.get(CHECKSUM..CHECKSUM + 4)?.try_into().unwrap());
    let count = |at: usize| file.get(at..at + 2).map(|b| u16::from_be_bytes([b[0], b[1]]));
    Some((checksum, count(LEVELS)? + count(MODS)?))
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

/// What a character costs the console: the triangles a frame draws of its body, and its block's bytes, which the
/// console's memory for characters holds while it's used.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Weight {
    pub triangles: u32,
    pub bytes: u32,
}

/// A pack's heaviest character's weight (its most triangles, its most bytes), for a pack of this app's game (another's
/// display lists may not be read alike); None for another's.
pub fn weight(file: &[u8]) -> Option<Weight> {
    let word = |at: usize| file.get(at..at + 4).map(|w| u32::from_be_bytes(w.try_into().unwrap()));
    if !file.starts_with(MAGIC) || word(ABI)? != crate::convert::abi() {
        return None;
    }
    let mut heaviest = Weight::default();
    for i in 0..count(file) {
        let row = HEADER + ROW * i;
        let (rom, size) = (word(row + ROW_ROM)? as usize, word(row + ROW_SIZE)? as usize);
        let relocs = usize::from(u16::from_be_bytes(file.get(row + ROW_RELOCS..row + ROW_RELOCS + 2)?.try_into().unwrap()));
        let data = file.get(rom..rom + size)?;
        let relocs = file.get(rom + size..rom + size + 4 * relocs)?.chunks(4).map(|r| u32::from_be_bytes(r.try_into().unwrap())).collect();
        let mut drawn = Drawn { data, relocs, steps: 1_000_000, levels: vec![], triangles: 0 };
        drawn.geo(word(row + ROW_BODY)? as usize, 0);
        heaviest.triangles = heaviest.triangles.max(drawn.triangles);
        heaviest.bytes = heaviest.bytes.max(size as u32);
    }
    Some(heaviest)
}

/// What a frame draws of a block's geo layouts, as the console's game reads them (src/engine/geo_layout.c): the
/// display lists' triangles, but under a switch only its first case's (a Mario standing, his cap on, his eyes open)
/// and under levels of detail only those drawn up close. A pointer is one at a place its relocations name (an offset
/// in the block's data); another (none, the game's) isn't followed. A layout or list of a pack that's damaged is
/// read so far and no further.
struct Drawn<'a> {
    data: &'a [u8],
    relocs: std::collections::HashSet<u32>,
    steps: u32,
    /// Each open level: what it's under (a switch, a level of detail drawn only from afar), and its nodes so far.
    levels: Vec<(Under, u32)>,
    triangles: u32,
}

#[derive(Clone, Copy, PartialEq)]
enum Under {
    Node,
    Switch,
    Afar,
}

impl Drawn<'_> {
    fn pointer(&self, at: usize) -> Option<usize> {
        let p = self.data.get(at..at + 4)?;
        self.relocs.contains(&(at as u32)).then(|| u32::from_be_bytes(p.try_into().unwrap()) as usize)
    }

    fn geo(&mut self, mut at: usize, depth: u32) {
        let mut opens = Under::Node; // what the next level opened is under
        while self.steps > 0 && depth < 32 {
            self.steps -= 1;
            let Some(&[op, params, ..]) = self.data.get(at..at + 4) else { return };
            let (mut size, mut list) = (4, None);
            match op {
                0x00 | 0x02 => {
                    // a branch and link, a branch (returning when its params say so)
                    if let Some(to) = self.pointer(at + 4) {
                        self.geo(to, depth + 1);
                    }
                    if op == 0x02 && params == 0 {
                        return;
                    }
                    at += 8;
                    continue;
                }
                0x01 | 0x03 => return,
                0x04 => {
                    self.levels.push((opens, 0));
                    at += 4;
                    continue;
                }
                0x05 => {
                    if self.levels.pop().is_none() {
                        return;
                    }
                    at += 4;
                    continue;
                }
                0x1A | 0x1E => size = 8,
                0x1F => size = 16,
                0x08 | 0x1C | 0x21 => size = 12,
                0x0A => size = if params != 0 { 12 } else { 8 },
                0x0F => size = 20,
                0x10 => {
                    size = [16, 8, 8, 4][usize::from(params >> 4 & 7).min(3)];
                    if params & 0x80 != 0 {
                        (list, size) = (Some(at + size), size + 4);
                    }
                }
                0x11 | 0x12 | 0x14 => {
                    size = 8;
                    if params & 0x80 != 0 {
                        (list, size) = (Some(at + 8), 12);
                    }
                }
                0x13 => (list, size) = (Some(at + 8), 12),
                0x15 => (list, size) = (Some(at + 4), 8),
                0x1D => {
                    size = if params & 0x40 != 0 { 16 } else { 8 };
                    if params & 0x80 != 0 {
                        (list, size) = (Some(at + size), size + 4);
                    }
                }
                0x24 => {
                    size = if params & 0x80 != 0 { 28 } else { 16 };
                    (list, size) = (Some(at + size), size + 4);
                }
                0x0D | 0x0E | 0x16 | 0x18 | 0x19 | 0x22 | 0x23 => size = 8,
                _ => {} // a word: 0x06, 0x07 and 0x09, 0x0B, 0x0C, 0x17, 0x1B, 0x20 (nodes)
            }
            // all but a view's, a node's flags and no-ops are nodes
            if !matches!(op, 0x06 | 0x07 | 0x1A | 0x1E | 0x1F) {
                if let Some(level) = self.levels.last_mut() {
                    level.1 += 1;
                }
                let drawn = self.levels.iter().all(|&(under, nodes)| under == Under::Node || (under == Under::Switch && nodes == 1));
                if drawn && let Some(to) = list.and_then(|at| self.pointer(at)) {
                    self.list(to, 0);
                }
                // a level of detail's range: from its first s16 to its second, drawn up close if from 0 or less
                let afar = op == 0x0D && self.data.get(at + 4..at + 6).is_some_and(|min| i16::from_be_bytes([min[0], min[1]]) > 0);
                opens = match op {
                    0x0E | 0x22 => Under::Switch,
                    _ if afar => Under::Afar,
                    _ => Under::Node,
                };
            }
            at += size;
        }
    }

    /// A display list's triangles (F3DEX3's commands), those of the lists it calls too.
    fn list(&mut self, mut at: usize, depth: u32) {
        while self.steps > 0 && depth < 18 {
            self.steps -= 1;
            let Some(&[op, params, ..]) = self.data.get(at..at + 8) else { return };
            match op {
                0x05 => self.triangles += 1,        // G_TRI1
                0x06 | 0x07 => self.triangles += 2, // G_TRI2, G_QUAD
                0xDE => {
                    // G_DL: a call, or with params 1 a branch
                    if let Some(to) = self.pointer(at + 4) {
                        self.list(to, depth + 1);
                    }
                    if params == 1 {
                        return;
                    }
                }
                0xDF => return, // G_ENDDL
                _ => {}
            }
            at += 8;
        }
    }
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
            return Err("The console's game didn't answer about its packs.".into());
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
    log(ui, format!("Sending the console its packs ({})...", packs.packs.len()));
    console.put_packs(&packs.bytes)?;
    let Some((_, has)) = ask(console, true, ui)? else { return Ok(false) };
    if !has.iter().eq(packs.packs.iter().map(|pack| &pack.checksum)) {
        return Err(format!("The console's game didn't take the packs as they were sent (it has {} of {}).", has.len(), packs.packs.len()));
    }
    log(ui, "The console has its packs.");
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

    /// A block's data, and the places of the pointers in it (its relocations).
    #[derive(Default)]
    struct Block {
        data: Vec<u8>,
        relocs: Vec<u32>,
    }

    impl Block {
        /// Words, each with whether it's a pointer (a relocation's place): where the first is.
        fn add(&mut self, words: &[(u32, bool)]) -> u32 {
            let at = self.data.len() as u32;
            for &(w, pointer) in words {
                if pointer {
                    self.relocs.push(self.data.len() as u32);
                }
                self.data.extend(w.to_be_bytes());
            }
            at
        }
    }

    /// A pack of characters with these blocks and bodies (their geo layouts' places), laid out as characters.py's:
    /// its header, its rows, then each block's data and relocations.
    fn pack_of(abi: u32, characters: &[(&Block, u32)]) -> Vec<u8> {
        let mut file = [MAGIC, &[0; HEADER - 8]].concat();
        file[ABI..ABI + 4].copy_from_slice(&abi.to_be_bytes());
        file[CHARACTERS..CHARACTERS + 2].copy_from_slice(&(characters.len() as u16).to_be_bytes());
        let mut rows = vec![0; ROW * characters.len()];
        let mut blocks = vec![];
        for (i, (b, body)) in characters.iter().enumerate() {
            let row = &mut rows[ROW * i..];
            let rom = (HEADER + ROW * characters.len() + blocks.len()) as u32;
            row[ROW_ROM..ROW_ROM + 4].copy_from_slice(&rom.to_be_bytes());
            row[ROW_SIZE..ROW_SIZE + 4].copy_from_slice(&(b.data.len() as u32).to_be_bytes());
            row[ROW_RELOCS..ROW_RELOCS + 2].copy_from_slice(&(b.relocs.len() as u16).to_be_bytes());
            row[ROW_BODY..ROW_BODY + 4].copy_from_slice(&body.to_be_bytes());
            blocks.extend(&b.data);
            blocks.extend(b.relocs.iter().flat_map(|r| r.to_be_bytes()));
        }
        [file, rows, blocks].concat()
    }

    #[test]
    fn a_character_weighs_what_a_frame_draws_of_it() {
        // display list commands (G_TRI1, G_TRI2, G_ENDDL, G_DL)
        let tri1 = [(0x0500_0204, false), (0, false)];
        let tri2 = [(0x0600_0204, false), (0x0002_0406, false)];
        let end = [(0xDF00_0000, false), (0, false)];
        let call = |to: u32, branch: bool| [(0xDE00_0000 | u32::from(branch) << 16, false), (to, true)];
        let mut b = Block::default();
        // a list at the data's start, which a null pointer (0, no relocation) isn't
        b.add(&[tri2; 100].concat());
        b.add(&end);
        let d = b.add(&tri1);
        b.add(&end);
        let unseen = b.add(&[tri1; 20].concat());
        b.add(&end);
        let a = b.add(&tri2);
        b.add(&call(d, false));
        b.add(&[(0xDE00_0000, false), (unseen, false)]); // a pointer only by its value: the game's, not the block's
        b.add(&end);
        let c = b.add(&tri1);
        b.add(&call(d, true)); // a branch: nothing after it
        b.add(&tri1);
        b.add(&end);
        let forever = b.add(&call(0, true));
        b.data[forever as usize + 4..forever as usize + 8].copy_from_slice(&forever.to_be_bytes());
        // GEO_NODE_START, GEO_OPEN_NODE, GEO_DISPLAY_LIST(a), GEO_CLOSE_NODE, GEO_RETURN
        let (open, close) = ((0x0400_0000, false), (0x0500_0000, false));
        let shown = |to: u32| [(0x1501_0000, false), (to, true)];
        let sub = b.add(&[(0x0B00_0000, false), open]);
        b.add(&shown(a));
        b.add(&[close, (0x0300_0000, false)]);
        let body = b.add(&[(0x0B00_0000, false), open]);
        b.add(&[(0x1301_0000, false), (0, false), (c, true)]); // GEO_ANIMATED_PART(c)
        b.add(&[(0x1301_0000, false), (0, false), (0, false)]); // GEO_ANIMATED_PART(NULL)
        b.add(&[(0x0E00_0002, false), (0xF000_0000, false), open]); // GEO_SWITCH_CASE(2, an import)
        b.add(&[(0x0201_0000, false), (sub, true)]); // its case 0: GEO_BRANCH(1, sub)
        b.add(&shown(unseen)); // its case 1
        b.add(&[close, (0x0D00_0000, false), (0xF800_0258, false), open]); // GEO_RENDER_RANGE(-2048, 600)
        b.add(&shown(d));
        b.add(&[close, (0x0D00_0000, false), (0x0258_7FFF, false), open]); // GEO_RENDER_RANGE(600, 32767)
        b.add(&shown(unseen));
        b.add(&[close]);
        b.add(&shown(forever));
        b.add(&[close, (0x0100_0000, false)]);
        let mut bigger = Block::default();
        bigger.add(&[(0, false); 1000]);
        let lighter = bigger.add(&[(0x0B00_0000, false), open]);
        bigger.add(&shown(bigger.data.len() as u32 + 16));
        bigger.add(&[close, (0x0100_0000, false)]);
        bigger.add(&tri1);
        bigger.add(&end);
        let abi = crate::convert::abi();
        // c's 1 and d's 1 (branched to), case 0's a's 2 and d's 1, d's 1 up close; the second's 1
        assert_eq!(weight(&pack_of(abi, &[(&b, body)])), Some(Weight { triangles: 6, bytes: b.data.len() as u32 }));
        let both = pack_of(abi, &[(&b, body), (&bigger, lighter)]);
        assert!(bigger.data.len() > b.data.len());
        assert_eq!(weight(&both), Some(Weight { triangles: 6, bytes: bigger.data.len() as u32 }));
        // another game's, or cut short
        assert_eq!(weight(&pack_of(abi ^ 1, &[(&b, body)])), None);
        assert_eq!(weight(&both[..both.len() - 8]), None);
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
        fn typed(&mut self) -> Option<String> {
            None
        }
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
        fn confirm_packs(&mut self, _: &str, _: &[Offered], _: &[crate::sync::Have]) {}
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
