//! What the app checks of a pack before it puts it in a console. The console's game trusts a pack's every byte (n64/src/
//! characters.c: it adds its block's place at each relocation, writes the game's functions at its imports, runs its
//! geo layouts and has the RSP draw its display lists), so one made elsewhere (a host's, one downloaded) is only put
//! in if it's what this app's converter makes of a character (convert/model.rs, gbi.rs, voice.rs): its rows' blocks
//! within it; each character's geo layouts, display lists, player colors' table and voices as the converter writes
//! them, every pointer in them into the block (at a relocation) or to what the game gives (its segments, its functions,
//! imported by name: none called from where another kind is), within what the console's stacks, lists and vertex
//! buffer hold; and a relocation or import only at such a pointer, so that linking the block doesn't change what was
//! checked (nor does the console's one other write, its samples' places). Levels and mods aren't read so: a pack with
//! them must be the player's own (sync.rs's own_code), made here of a mod's files, which are theirs to trust.

use crate::convert::LEVEL_ROW;
use std::collections::{HashMap, HashSet};

const HEADER: usize = 32;
const ROW: usize = 136;
const MOD_ROW: usize = 56;
/// struct N64LevelArea
const LEVEL_AREA: usize = 20;
/// F3DEX3's vertex buffer, as the console has it (convert/pack.rs's VERTEX_BUFFER).
const VERTICES: u32 = 56;
/// The master list's layers (GFX_NUM_MASTER_LISTS).
const LAYERS: u32 = 8;
/// coopdx's characters (CT_N64_PACK): a row's own character, if not 0, and its base, one of them.
const COOPDX_CHARACTERS: u8 = 5;
/// The player colors' parts (PLAYER_PART_MAX): segment N64_PLAYER_LIGHTS_SEGMENT's table, a Lights1 (24 bytes) each.
const PARTS: u32 = 8;
/// The geo layout's stack (gGeoLayoutStack, two of it used as it starts) and its nodes' (gCurGraphNodeList).
const GEO_STACK: usize = 16 - 2;
const GEO_NODES: u32 = 32 - 1;
/// Display lists called within one another, at most (the game's own calls before them, F3DEX3's stack after).
const LIST_DEPTH: u32 = 8;
/// A player colors' table's sites, at most (each two of a frame's commands).
const SITES: u32 = 256;
/// What reading a pack may take, in commands and the like.
const STEPS: u32 = 4_000_000;

/// The game's geo functions a character's layouts may call: switches' and GEO_ASM's, from any node, as each sets what it
/// sets only in a node of its kind (src/game/mario_misc.c: a switch's case, the rotation or scale after it); and the
/// held object's, only from a held object's node, which it sets as one. A name the game hasn't is a Lua function's, which
/// the console calls as a switch's case 0 (characters.c's lua_geo), from any.
const GEO_FUNCTIONS: [&str; 15] = [
    "geo_switch_mario_hand", "geo_switch_mario_eyes", "geo_switch_mario_cap_on_off", "geo_switch_anim_state",
    "geo_switch_mario_cap_effect", "geo_switch_mario_stand_run", "geo_mario_set_player_colors",
    "geo_mario_hand_foot_scaler", "geo_mario_rotate_wing_cap_wings", "geo_mirror_mario_backface_culling",
    "geo_update_layer_transparency", "geo_move_mario_part_from_parent", "geo_mario_tilt_torso", "geo_mario_head_rotation",
    "geo_mirror_mario_set_alpha",
];
const HELD: &str = "geo_switch_mario_hand_grab_pos";

/// What the console reads a block's bytes as: each byte as one thing only, from its one start.
#[derive(Clone, Copy, Debug, PartialEq)]
enum Kind {
    Geo,
    List,
    Sites,
    Bank,
    Instrument,
    Sample,
    Book,
}

fn be32(b: &[u8], at: usize) -> Result<u32, String> {
    b.get(at..at + 4).map(|w| u32::from_be_bytes(w.try_into().unwrap())).ok_or_else(|| format!("cut short at {at:#x}"))
}

fn be16(b: &[u8], at: usize) -> Result<u16, String> {
    b.get(at..at + 2).map(|w| u16::from_be_bytes(w.try_into().unwrap())).ok_or_else(|| format!("cut short at {at:#x}"))
}

/// A frame of the geo layout's stack: a branch and link's (GEO_END returns), or a branch's (GEO_RETURN does).
#[derive(Clone, Copy, PartialEq)]
enum Frame {
    Link,
    Branch,
}

struct Block<'a> {
    data: &'a [u8],
    /// Each relocation's place and what it points to (the word there, an offset in the data).
    relocs: HashMap<u32, u32>,
    /// Each import's place and the game's name.
    imports: HashMap<u32, &'a str>,
    claims: Vec<Option<(Kind, u32)>>,
    /// The places of pointers read: into the block, and to the game's functions.
    pointers: HashSet<u32>,
    functions: HashSet<u32>,
    /// The display lists read, each its calls' depth.
    lists: HashMap<u32, u32>,
    calling: HashSet<u32>,
    /// The player colors' table's sites (segment N64_PLAYER_COLORS_SEGMENT's lists).
    sites: u32,
    steps: u32,
}

impl Block<'_> {
    fn step(&mut self) -> Result<(), String> {
        self.steps = self.steps.checked_sub(1).ok_or("more to read than a character has")?;
        Ok(())
    }

    fn word(&self, at: u32) -> Result<u32, String> {
        be32(self.data, at as usize)
    }

    /// `len` bytes from `at`, read as `kind` from `at`.
    fn claim(&mut self, at: u32, len: u32, kind: Kind) -> Result<(), String> {
        let end = at.checked_add(len).filter(|&e| e as usize <= self.data.len()).ok_or_else(|| format!("a {kind:?} past the block's end at {at:#x}"))?;
        for i in at..end {
            match self.claims[i as usize] {
                None => self.claims[i as usize] = Some((kind, at)),
                Some(c) if c == (kind, at) => {}
                Some((k, from)) => return Err(format!("a {kind:?} at {at:#x} over a {k:?} at {from:#x}")),
            }
        }
        Ok(())
    }

    /// A pointer the console reads at `at`: into the block (its offset there) at a relocation, else the word as it is.
    fn pointer(&mut self, at: u32) -> Result<Result<u32, u32>, String> {
        if self.imports.contains_key(&at) {
            return Err(format!("a function where data is pointed to at {at:#x}"));
        }
        let word = self.word(at)?;
        Ok(match self.relocs.get(&at) {
            Some(&to) => {
                self.pointers.insert(at);
                Ok(to)
            }
            None => Err(word),
        })
    }

    /// A function the console calls through the pointer at `at` (a held object's node's, `held`): one of the game's
    /// it may call, a Lua function's, or none.
    fn function(&mut self, at: u32, held: bool) -> Result<(), String> {
        if self.relocs.contains_key(&at) {
            return Err(format!("a function in the block called at {at:#x}"));
        }
        match self.imports.get(&at) {
            Some(name) if GEO_FUNCTIONS.contains(name) || (held && *name == HELD) || !crate::convert::exported(name) => {
                self.functions.insert(at);
                Ok(())
            }
            Some(name) => Err(format!("the game's {name} called where it isn't called at {at:#x}")),
            None if self.word(at)? == 0 => Ok(()),
            None => Err(format!("a function at an address ({:#010x}) at {at:#x}", self.word(at)?)),
        }
    }

    /// A geo layout from `at`, until it returns (`frames` the stack's, `nodes` the nodes open).
    fn geo(&mut self, mut at: u32, frames: &mut Vec<Frame>, nodes: &mut u32) -> Result<(), String> {
        loop {
            self.step()?;
            if at % 4 != 0 {
                return Err(format!("a geo layout's command at {at:#x}, not at a word"));
            }
            let w = self.word(at)?;
            let (op, params) = (w >> 24, (w >> 16) & 0xFF);
            let list = |b: &mut Self, place: u32, layer: u32| -> Result<(), String> {
                if layer >= LAYERS {
                    return Err(format!("a display list in layer {layer} at {at:#x}"));
                }
                match b.pointer(place)? {
                    Ok(to) => b.list(to, 1).map(|_| ()),
                    Err(0) => Ok(()),
                    Err(w) => Err(format!("a display list at an address ({w:#010x}) at {place:#x}")),
                }
            };
            let size = match op {
                0x00 | 0x02 => {
                    self.claim(at, 8, Kind::Geo)?;
                    let to = self.pointer(at + 4)?.map_err(|w| format!("a geo layout branching to an address ({w:#010x}) at {at:#x}"))?;
                    match (op, params) {
                        (0x02, 0) => {
                            at = to;
                            continue;
                        }
                        (0x00, _) | (0x02, 1) => {
                            let frame = if op == 0x00 { Frame::Link } else { Frame::Branch };
                            let used = frames.iter().map(|&f| if f == Frame::Link { 2 } else { 1 }).sum::<usize>();
                            if used + if op == 0x00 { 2 } else { 1 } > GEO_STACK {
                                return Err(format!("geo layouts branched to deeper than the console's stack at {at:#x}"));
                            }
                            let open = *nodes;
                            frames.push(frame);
                            self.geo(to, frames, nodes)?;
                            if frame == Frame::Link {
                                *nodes = open; // GEO_END gives back the nodes open when it was branched to
                            }
                            8
                        }
                        _ => return Err(format!("a geo branch of {params} at {at:#x}")),
                    }
                }
                0x01 | 0x03 => {
                    self.claim(at, 4, Kind::Geo)?;
                    let frame = if op == 0x01 { Frame::Link } else { Frame::Branch };
                    match frames.pop() {
                        Some(f) if f == frame => return Ok(()),
                        None if op == 0x01 => return Ok(()),
                        _ => return Err(format!("a geo layout returning where it wasn't branched to so at {at:#x}")),
                    }
                }
                0x04 => {
                    *nodes += 1;
                    if *nodes >= GEO_NODES {
                        return Err(format!("geo nodes open deeper than the console's list at {at:#x}"));
                    }
                    4
                }
                0x05 => {
                    *nodes = nodes.checked_sub(1).ok_or_else(|| format!("a geo node closed that isn't open at {at:#x}"))?;
                    4
                }
                0x0B | 0x20 => 4,
                0x0D | 0x16 => 8,
                0x0E => {
                    self.function(at + 4, false)?;
                    8
                }
                0x18 => {
                    self.function(at + 4, false)?;
                    8
                }
                0x1C => {
                    self.function(at + 8, true)?;
                    12
                }
                0x10 => {
                    let size = [16, 8, 8, 4].get((params >> 4) as usize & 7).copied().ok_or_else(|| format!("a geo transform of kind {params:#x} at {at:#x}"))?;
                    if params & 0x80 != 0 {
                        self.claim(at, size + 4, Kind::Geo)?;
                        list(self, at + size, params & 0x0F)?;
                        size + 4
                    } else {
                        size
                    }
                }
                0x11 | 0x12 | 0x14 | 0x1D => {
                    if op == 0x1D && params & 0x40 != 0 {
                        return Err(format!("a scale on three axes at {at:#x}"));
                    }
                    if params & 0x80 != 0 {
                        self.claim(at, 12, Kind::Geo)?;
                        list(self, at + 8, params & 0x0F)?;
                        12
                    } else {
                        8
                    }
                }
                0x13 => {
                    self.claim(at, 12, Kind::Geo)?;
                    list(self, at + 8, params)?;
                    12
                }
                0x15 => {
                    self.claim(at, 8, Kind::Geo)?;
                    list(self, at + 4, params)?;
                    8
                }
                _ => return Err(format!("geo command {op:#04x} at {at:#x}, which a character's layouts haven't")),
            };
            self.claim(at, size, Kind::Geo)?;
            at += size;
        }
    }

    /// A display list from `at`, as F3DEX3 reads it, `depth` called within others (the first 1): how deep its own
    /// calls go (1, calling none). A branch goes on in the same, as F3DEX3 does.
    fn list(&mut self, at: u32, depth: u32) -> Result<u32, String> {
        if let Some(&height) = self.lists.get(&at) {
            return if depth + height - 1 <= LIST_DEPTH { Ok(height) } else { Err(format!("display lists called deeper than {LIST_DEPTH} at {at:#x}")) };
        }
        if depth > LIST_DEPTH || !self.calling.insert(at) {
            return Err(format!("display lists called deeper than {LIST_DEPTH}, or calling themselves, at {at:#x}"));
        }
        let (mut starts, mut height, mut pc) = (vec![at], 1, at);
        loop {
            self.step()?;
            if pc % 8 != 0 {
                return Err(format!("a display list at {pc:#x}, not at a multiple of 8"));
            }
            self.claim(pc, 8, Kind::List)?;
            let (w0, w1) = (self.word(pc)?, self.word(pc + 4)?);
            let tri = |w: u32| (0..3).all(|k| (w >> (8 * k)) & 0xFF < 2 * VERTICES && (w >> (8 * k)) & 1 == 0);
            let bad = || format!("display list command {w0:08x} {w1:08x} at {pc:#x}");
            match w0 >> 24 {
                0x01 => {
                    let (n, end) = ((w0 >> 12) & 0xFF, (w0 >> 1) & 0x7F);
                    if n == 0 || end < n || end > VERTICES || w0 & 0x00F0_0F01 != 0 {
                        return Err(bad());
                    }
                    match self.pointer(pc + 4)? {
                        Ok(to) if to % 8 == 0 && to as usize + 16 * n as usize <= self.data.len() => {}
                        _ => return Err(bad()),
                    }
                }
                // the list's end if some vertices' box is off the screen
                0x03 if w0 & 0x00FF_FF01 == 0 && w1 & 1 == 0 && w0 & 0xFF <= w1 && w1 / 2 < VERTICES => {}
                0x05 if tri(w0) => {}
                0x06 if tri(w0) && tri(w1) => {}
                // texture, geometry and other modes; syncs but the full one; tiles, loads and their sizes; colors and
                // the combiner; no-ops
                0x00 | 0xD7 | 0xD9 | 0xE0 | 0xE2 | 0xE3 | 0xE6 | 0xE7 | 0xE8 | 0xF0 | 0xF2..=0xF5 | 0xF7..=0xFC => {}
                // G_MOVEWORD: the lights' count, the fog's factors, the fresnel's
                0xDB => match ((w0 >> 16) & 0xFF, w0 & 0xFFFF) {
                    (0x02, 0) if w1 % 0x10 == 0 && w1 / 0x10 <= 9 => {}
                    (0x08, 0) | (0x00, 0x0C) => {}
                    _ => return Err(bad()),
                },
                // G_MOVEMEM of a light (gsSPLight): a directional's 16 bytes or an ambient's 8
                0xDC => {
                    let len = match w0 {
                        0xDC08_020A => 16,
                        0xDC00_040A => 8,
                        _ => return Err(bad()),
                    };
                    match self.pointer(pc + 4)? {
                        Ok(to) if to % 8 == 0 && to as usize + len <= self.data.len() => {}
                        Err(w) if w >> 24 == 0x0F && (w & 0xFF_FFFF) + len as u32 <= 24 * PARTS => {}
                        _ => return Err(bad()),
                    }
                }
                0xDE => {
                    let branch = match w0 {
                        0xDE00_0000 => false,
                        0xDE01_0000 => true,
                        _ => return Err(bad()),
                    };
                    match self.pointer(pc + 4)? {
                        Ok(to) if branch => {
                            if !self.calling.insert(to) {
                                return Err(format!("a display list branching back into itself at {pc:#x}"));
                            }
                            starts.push(to);
                            pc = to;
                            continue;
                        }
                        Ok(to) => height = height.max(1 + self.list(to, depth + 1)?),
                        // the layer's mode, and a player color, the game's (segments 0x0D, 0x0E)
                        Err(0x0D00_0000) => {}
                        Err(w) if w >> 24 == 0x0E && w & 0x0F == 0 && (w & 0xFF_FFFF) / 16 < self.sites => {}
                        Err(_) => return Err(bad()),
                    }
                    if branch {
                        break;
                    }
                }
                0xDF => break,
                0xFD => {
                    if self.pointer(pc + 4)?.is_err() {
                        return Err(bad());
                    }
                }
                _ => return Err(bad()),
            }
            pc += 8;
        }
        for s in starts {
            self.calling.remove(&s);
        }
        self.lists.insert(at, height);
        Ok(height)
    }

    /// The player colors' table (n64/src/mario_misc.c's player_colors): its count, then each site's three words.
    fn sites(&mut self, at: u32) -> Result<(), String> {
        let n = self.word(at)?;
        if at % 4 != 0 || n > SITES {
            return Err(format!("a player colors' table of {n} at {at:#x}"));
        }
        self.claim(at, 4 + 12 * n, Kind::Sites)?;
        for i in 0..n {
            let what = self.word(at + 4 + 12 * i)?;
            if (what >> 16) & 0xFF >= PARTS {
                return Err(format!("a player color of part {} at {at:#x}", (what >> 16) & 0xFF));
            }
        }
        self.sites = n;
        Ok(())
    }

    /// An array of `n` bytes the console reads at the pointer at `at`.
    fn array(&mut self, at: u32, n: u32) -> Result<u32, String> {
        match self.pointer(at)? {
            Ok(to) if to as usize + n as usize <= self.data.len() => Ok(to),
            _ => Err(format!("an array of {n} bytes past the block at {at:#x}")),
        }
    }

    /// Its voices (struct N64VoiceBank): instruments, their samples, codebooks and loops, as the sound engine and the
    /// RSP's read them; the samples' ADPCM in the pack's `adpcm` bytes after `voices`.
    fn voices(&mut self, at: u32, adpcm: u64) -> Result<(), String> {
        if at % 4 != 0 {
            return Err(format!("voices at {at:#x}"));
        }
        self.claim(at, 20, Kind::Bank)?;
        let (instruments, samples) = (self.data.get(at as usize).copied().unwrap_or(0) as u32, self.data.get(at as usize + 1).copied().unwrap_or(0) as u32);
        let table = self.array(at + 4, 4 * instruments)?;
        self.array(at + 12, 2 * instruments)?;
        self.array(at + 16, instruments)?;
        let mut sample_places = vec![];
        for i in 0..instruments {
            let p = table + 4 * i;
            self.claim(p, 4, Kind::Bank)?;
            let instrument = match self.pointer(p)? {
                Ok(to) if to % 4 == 0 => to,
                Err(0) => continue,
                _ => return Err(format!("an instrument's pointer at {p:#x}")),
            };
            self.claim(instrument, 32, Kind::Instrument)?;
            self.array(instrument + 4, 4)?; // its envelope
            for k in 0..3 {
                match self.pointer(instrument + 8 + 8 * k)? {
                    Ok(to) => sample_places.push(to),
                    Err(0) if k != 1 => {}
                    _ => return Err(format!("an instrument's sample at {:#x}", instrument + 8 + 8 * k)),
                }
            }
        }
        let list = self.array(at + 8, 4 * samples)?;
        self.claim(list, 4 * samples, Kind::Bank)?;
        for i in 0..samples {
            match self.pointer(list + 4 * i)? {
                Ok(to) => sample_places.push(to),
                _ => return Err(format!("a sample's pointer at {:#x}", list + 4 * i)),
            }
        }
        for s in sample_places {
            if s % 4 != 0 {
                return Err(format!("a sample at {s:#x}"));
            }
            self.claim(s, 20, Kind::Sample)?;
            // its ADPCM's place, which the console adds the pack's to: not a pointer
            if self.relocs.contains_key(&(s + 4)) || self.imports.contains_key(&(s + 4)) || u64::from(self.word(s + 4)?) + u64::from(self.word(s + 16)?) > adpcm {
                return Err(format!("a sample's ADPCM past the pack's at {s:#x}"));
            }
            let book = self.array(s + 12, 8)?;
            self.claim(book, 8, Kind::Book)?;
            let (order, predictors) = (self.word(book)?, self.word(book + 4)?);
            if order != 2 || !(1..=8).contains(&predictors) {
                return Err(format!("a codebook of order {order} and {predictors} predictors at {book:#x}"));
            }
            self.array(s + 12, 8 + 16 * order * predictors)?;
            let lp = self.array(s + 8, 16)?;
            if self.word(lp + 8)? != 0 {
                self.array(s + 8, 48)?;
            }
        }
        Ok(())
    }

    /// The relocations and imports at what was read are its pointers', and no others.
    fn linked_as_read(&self) -> Result<(), String> {
        let read = |at: u32| (at..at + 4).any(|i| self.claims[i as usize].is_some());
        for &at in self.relocs.keys() {
            if read(at) && !self.pointers.contains(&at) {
                return Err(format!("a relocation at {at:#x}, in what's read but not a pointer"));
            }
        }
        for &at in self.imports.keys() {
            if read(at) && !self.functions.contains(&at) {
                return Err(format!("an import at {at:#x}, in what's read but not a function's pointer"));
            }
        }
        Ok(())
    }
}

/// A block's data, relocations and imports, from `rom` in the pack (`names` its pack's), each within the data; what a relocation points
/// to is in the data too, or in what's loaded beside it: so many bytes `before` it, or `after`.
fn block<'a>(pack: &'a [u8], [rom, size, relocs, imports]: [usize; 4], names: &[&'a str], before: usize, after: usize) -> Result<Block<'a>, String> {
    let end = rom.checked_add(size).and_then(|e| e.checked_add(4 * relocs + 8 * imports)).filter(|&e| e <= pack.len());
    if end.is_none() || size % 4 != 0 {
        return Err(format!("a block at {rom:#x} past the pack's end"));
    }
    let data = &pack[rom..rom + size];
    let mut b = Block {
        data,
        relocs: HashMap::new(),
        imports: HashMap::new(),
        claims: vec![],
        pointers: HashSet::new(),
        functions: HashSet::new(),
        lists: HashMap::new(),
        calling: HashSet::new(),
        sites: 0,
        steps: STEPS,
    };
    for i in 0..relocs {
        let at = be32(pack, rom + size + 4 * i)?;
        let to = be32(data, at as usize).ok().filter(|_| at % 4 == 0).ok_or_else(|| format!("a relocation at {at:#x}, past the block"))?;
        if (to as usize).wrapping_add(before) as u32 as usize >= before + size + after || b.relocs.insert(at, to).is_some() {
            return Err(format!("a relocation at {at:#x} to {to:#x}, past the block or there twice"));
        }
    }
    for i in 0..imports {
        let at = be32(pack, rom + size + 4 * relocs + 8 * i)?;
        let name = names.get(usize::from(be16(pack, rom + size + 4 * relocs + 8 * i + 4)?)).ok_or("an import of a name the pack hasn't")?;
        if at % 4 != 0 || at as usize + 4 > size || b.relocs.contains_key(&at) {
            return Err(format!("an import at {at:#x}, past the block or a relocation's"));
        }
        b.imports.insert(at, name);
    }
    Ok(b)
}

/// A pack (its bytes, but its end mark): Err why the app won't put it in a console. One made for another game than
/// this app's isn't read: its console's game doesn't read it either.
pub fn pack(file: &[u8]) -> Result<(), String> {
    let word = |at: usize| be32(file, at);
    let half = |at: usize| be16(file, at).map(usize::from);
    if file.len() < HEADER || word(12)? != crate::convert::abi() {
        return Ok(());
    }
    let (head, characters, imports, levels, mods) = (word(16)? as usize, half(20)?, half(22)?, half(28)?, half(30)?);
    let rows = HEADER + ROW * characters + LEVEL_ROW * levels + MOD_ROW * mods;
    if head > file.len() || rows > head {
        return Err("its rows are past its head".into());
    }
    let mut names = vec![];
    let mut at = rows;
    for _ in 0..imports {
        let len = file.get(at..head).and_then(|s| s.iter().position(|&c| c == 0)).ok_or("its names are past its head")?;
        names.push(std::str::from_utf8(&file[at..at + len]).map_err(|_| "a name that isn't text")?);
        at += len + 1;
    }
    for i in 0..characters {
        let r = HEADER + ROW * i;
        let name = String::from_utf8_lossy(&file[r..r + 32]).trim_end_matches('\0').to_string();
        character(file, r, head, &names).map_err(|e| format!("{name}: {e}"))?;
    }
    // levels' and mods' blocks within it (what they are, the player's to trust)
    for i in 0..levels {
        let r = HEADER + ROW * characters + LEVEL_ROW * i;
        let its = [word(r + 32)? as usize, word(r + 36)? as usize, half(r + 40)?, half(r + 42)?];
        // and what its areas have of their own (struct N64LevelArea), which are loaded in turn after its data
        let (mut parts, mut at) = (vec![], its[0].saturating_add(word(r + 60)? as usize));
        while word(r + 60)? != u32::MAX && word(at)? != u32::MAX {
            parts.push([its[0].saturating_add(word(at + 8)? as usize), word(at + 12)? as usize, half(at + 16)?, half(at + 18)?]);
            at += LEVEL_AREA;
        }
        let end = its[1].next_multiple_of(16);
        block(file, its, &names, 0, end - its[1] + parts.iter().map(|p| p[1]).max().unwrap_or(0))?;
        for part in parts {
            block(file, part, &names, end, 0)?;
        }
    }
    for i in 0..mods {
        let r = HEADER + ROW * characters + LEVEL_ROW * levels + MOD_ROW * i;
        let (rom, size, relocs) = (word(r + 32)? as usize, word(r + 36)? as usize, word(r + 44)? as usize);
        // (a paged one's places are halfwords, n64/src/characters.h's struct N64ModAsset)
        let paged = word(r + 52)? != 0;
        let each = if paged { 2 } else { 12 };
        if paged && word(r + 40)? as usize > file.len() - rom.min(file.len()) {
            return Err("a mod's assets past the pack's end".into());
        }
        if rom.checked_add(size).and_then(|e| e.checked_add(relocs.checked_mul(each)?)).is_none_or(|e| e > file.len()) {
            return Err("a mod's block past the pack's end".into());
        }
    }
    Ok(())
}

/// A character's row at `r`, and all of its block the console reads.
fn character(file: &[u8], r: usize, head: usize, names: &[&str]) -> Result<(), String> {
    let word = |at: usize| be32(file, at);
    let (own, base) = (file[r + 32], file[r + 33]);
    if own >= COOPDX_CHARACTERS || base >= COOPDX_CHARACTERS {
        return Err(format!("character {own}, base {base}: not one of coopdx's"));
    }
    let (rom, size) = (word(r + 36)? as usize, word(r + 40)? as usize);
    let (relocs, imports) = (usize::from(be16(file, r + 44)?), usize::from(be16(file, r + 46)?));
    let mut b = block(file, [rom, size, relocs, imports], names, 0, 0)?;
    b.claims = vec![None; size];
    let icon = word(r + 116)? as usize;
    if icon != 0 && icon.checked_add(512).is_none_or(|e| e > head) {
        return Err("its icon past the pack's head".into());
    }
    let sites = word(r + 76)?;
    if sites != 0 {
        b.sites(sites)?;
    }
    for k in 0..5 {
        let geo = word(r + 48 + 4 * k)?;
        if k == 0 || geo != 0 {
            b.geo(geo, &mut vec![], &mut 0)?;
        }
    }
    for k in 0..2 {
        let cap = word(r + 68 + 4 * k)?;
        if cap != 0 {
            b.list(cap, 1)?;
        }
    }
    if be32(file, r + 128)? | be32(file, r + 132)? != 0 {
        let adpcm = word(r + 124)? as usize;
        if adpcm < head || adpcm > file.len() {
            return Err("its voices' ADPCM past the pack".into());
        }
        b.voices(word(r + 120)?, (file.len() - adpcm) as u64)?;
    }
    b.linked_as_read()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn packs_in(dir: &std::path::Path, out: &mut Vec<std::path::PathBuf>) {
        for e in std::fs::read_dir(dir).unwrap() {
            let p = e.unwrap().path();
            if p.is_dir() {
                packs_in(&p, out);
            } else if p.extension().is_some_and(|e| e == "pack") {
                out.push(p);
            }
        }
    }

    /// A character as the converter makes one, to break: a geo layout (a geo function's node, a display list's), its
    /// display list (three vertices, a triangle), and its voices (an instrument, its sample, codebook and loop).
    struct Test {
        data: Vec<u8>,
        relocs: Vec<u32>,
        imports: Vec<(u32, u16)>,
        names: Vec<&'static str>,
        character: u8,
    }

    impl Test {
        fn new() -> Test {
            let mut t = Test { data: vec![0; 272], relocs: vec![], imports: vec![], names: vec![], character: 0 };
            // geo: GEO_ASM(0, none), GEO_DISPLAY_LIST(1, list), GEO_END
            t.put(0, 0x1800_0000);
            t.put(8, 0x1501_0000);
            t.reloc(12, 32);
            t.put(16, 0x0100_0000);
            // the list: three vertices, a triangle, a no-op, the end
            t.put(32, 0x0100_3006);
            t.reloc(36, 64);
            t.put(40, 0x0500_0204);
            t.put(56, 0xDF00_0000);
            // the voices: one instrument and one sample, the ticks and velocity
            t.data[112] = 1;
            t.data[113] = 1;
            for (at, to) in [(116, 132), (120, 136), (124, 140), (128, 142), (132, 144), (136, 176), (148, 200), (160, 176), (184, 208), (188, 224)] {
                t.reloc(at, to);
            }
            t.put(224, 2);
            t.put(228, 1);
            t
        }

        fn put(&mut self, at: u32, w: u32) {
            self.data[at as usize..at as usize + 4].copy_from_slice(&w.to_be_bytes());
        }

        fn reloc(&mut self, at: u32, to: u32) {
            self.put(at, to);
            self.relocs.push(at);
        }

        fn import(&mut self, at: u32, name: &'static str) {
            self.names.push(name);
            self.imports.push((at, self.names.len() as u16 - 1));
        }

        /// The pack of it, as convert/pack.rs makes one (no end mark).
        fn pack(&self) -> Vec<u8> {
            let names: Vec<u8> = self.names.iter().flat_map(|n| n.bytes().chain([0])).collect();
            let head = (HEADER + ROW + names.len()).next_multiple_of(16);
            let mut f = vec![0; head];
            let put = |f: &mut Vec<u8>, at: usize, w: u32| f[at..at + 4].copy_from_slice(&w.to_be_bytes());
            f[..8].copy_from_slice(b"N64CPACK");
            put(&mut f, 12, crate::convert::abi());
            put(&mut f, 16, head as u32);
            f[20..24].copy_from_slice(&[0, 1, 0, self.names.len() as u8]);
            f[32..36].copy_from_slice(b"Test");
            f[64] = self.character;
            put(&mut f, 68, head as u32);
            put(&mut f, 72, self.data.len() as u32);
            f[76..80].copy_from_slice(&[0, self.relocs.len() as u8, 0, self.imports.len() as u8]);
            put(&mut f, 152, 112);
            put(&mut f, 164, 1);
            f[HEADER + ROW..HEADER + ROW + names.len()].copy_from_slice(&names);
            f.extend(&self.data);
            self.relocs.iter().for_each(|r| f.extend(r.to_be_bytes()));
            self.imports.iter().for_each(|&(at, i)| f.extend([at.to_be_bytes(), (u32::from(i) << 16).to_be_bytes()].concat()));
            f.resize(f.len().next_multiple_of(16), 0);
            let (len, end) = (f.len() as u32, f.len());
            put(&mut f, 8, len);
            put(&mut f, 156, end as u32);
            f
        }
    }


    /// The converter's kind of character passes; any of what could make a console write, call or draw past it doesn't.
    #[test]
    fn a_character_passes_and_what_reaches_past_it_doesn_t() {
        assert_eq!(pack(&Test::new().pack()), Ok(()));
        // the game's geo functions, a Lua function's
        for name in ["geo_mario_tilt_torso", "geo_switch_mario_eyes", "a_lua_function"] {
            let mut t = Test::new();
            t.import(4, name);
            assert_eq!(pack(&t.pack()), Ok(()), "{name}");
        }
        // the layer's mode and a player color of a table of one, the game's
        let mut t = Test::new();
        t.put(48, 0xDE00_0000);
        t.put(52, 0x0D00_0000);
        assert_eq!(pack(&t.pack()), Ok(()));

        let cases: Vec<(&str, Box<dyn Fn(&mut Test)>)> = vec![
            ("called where it isn't", Box::new(|t| t.import(4, "geo_switch_mario_hand_grab_pos"))),
            ("called where it isn't", Box::new(|t| t.import(4, "snprintf"))),
            ("called where it isn't", Box::new(|t| t.import(4, "bhvMario"))),
            ("in the block called", Box::new(|t| t.reloc(4, 32))),
            ("a function at an address", Box::new(|t| t.put(4, 0x8000_1000))),
            ("command ff000000", Box::new(|t| t.put(48, 0xFF00_0000))),
            ("command de000000 80001000", Box::new(|t| {
                t.put(48, 0xDE00_0000);
                t.put(52, 0x8000_1000);
            })),
            ("command de000000 0e000000", Box::new(|t| {
                t.put(48, 0xDE00_0000);
                t.put(52, 0x0E00_0000);
            })),
            ("calling themselves", Box::new(|t| {
                t.put(56, 0xDE00_0000);
                t.reloc(60, 32);
            })),
            ("branching back", Box::new(|t| {
                t.put(56, 0xDE01_0000);
                t.reloc(60, 32);
            })),
            ("command 0103a072", Box::new(|t| t.put(32, 0x0103_A072))),
            ("command 05000270", Box::new(|t| t.put(40, 0x0500_0270))),
            // a relocation at a no-op's first word: linked, the block's place (0x80...) its command
            ("not a pointer", Box::new(|t| t.relocs.push(48))),
            ("layer 8", Box::new(|t| t.put(8, 0x1508_0000))),
            ("closed that isn't open", Box::new(|t| t.put(0, 0x0500_0000))),
            ("returning where", Box::new(|t| t.put(16, 0x0300_0000))),
            ("which a character's layouts haven't", Box::new(|t| t.put(0, 0x0800_0000))),
            ("not one of coopdx's", Box::new(|t| t.character = 9)),
            ("past the block", Box::new(|t| t.reloc(20, 4000))),
            ("a name the pack hasn't", Box::new(|t| t.imports.push((4, 3)))),
            // a sample over the display list, its place added to as the console loads it
            ("a Sample at 0x20 over a List", Box::new(|t| t.put(160, 32))),
            ("a codebook of order 9", Box::new(|t| t.put(224, 9))),
            ("an instrument's sample", Box::new(|t| {
                t.relocs.retain(|&r| r != 160);
                t.put(160, 0);
            })),
        ];
        for (why, change) in cases {
            let mut t = Test::new();
            change(&mut t);
            match pack(&t.pack()) {
                Ok(()) => panic!("{why}: passed"),
                Err(e) => assert!(e.contains(why), "{why}: {e}"),
            }
        }
    }

    /// A level too big at once, whose areas' parts are loaded in turn after its own data (coopdx's Super Mario 74's Bowser in the Sky): it
    /// points to them and they to it; none of them past the other.
    #[test]
    fn a_level_whose_areas_are_loaded_in_turn_passes() {
        let name = "level_bits_entry.lvl";
        let raw = std::fs::read(std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../mods/sm74/levels").join(name)).unwrap();
        let (file, _) = crate::convert::level_pack(&[(name.into(), raw)]).unwrap();
        let file = &file[..file.len() - HEADER];
        assert_eq!(pack(file), Ok(()));
        let word = |at: usize| be32(file, at).unwrap() as usize;
        let (rom, size) = (word(HEADER + 32), word(HEADER + 36));
        let area = rom + word(HEADER + 60);
        let (part, its_size) = (rom + word(area + 8), word(area + 12));
        // the first pointer of the level's block, and of an area's part: as far as the bigger part's end, or its own
        let most = size.next_multiple_of(16) + its_size.max(word(area + LEVEL_AREA + 12));
        for (at, end) in [(rom + word(rom + size), most), (part + word(part + its_size), its_size)] {
            for (to, passes) in [(end - 4, true), (end, false), (0x7FFF_FFF0, false)] {
                let mut f = file.to_vec();
                f[at..at + 4].copy_from_slice(&(to as u32).to_be_bytes());
                assert_eq!(pack(&f).is_ok(), passes, "{at:#x} to {to:#x}");
            }
        }
    }

    /// The pack with any of its bytes changed: passed or refused, never read past (overflows panic in a test).
    #[test]
    fn any_byte_changed() {
        let b = Test::new().pack();
        for at in 0..b.len() {
            for x in [0x01, 0x80, 0xFF] {
                let mut c = b.clone();
                c[at] ^= x;
                let _ = pack(&c);
            }
        }
    }

    /// Every pack in PACKS (a folder and those in it), the converter's: each passes.
    #[test]
    #[ignore]
    fn the_converter_s_packs_pass() {
        let mut files = vec![];
        packs_in(std::path::Path::new(&std::env::var("PACKS").expect("PACKS: a folder of packs")), &mut files);
        files.sort();
        let mut failed = vec![];
        for path in &files {
            let file = std::fs::read(path).unwrap();
            if let Err(why) = pack(&file[..file.len() - HEADER]) {
                failed.push(format!("{}: {why}", path.display()));
            }
        }
        println!("{} packs, {} refused", files.len(), failed.len());
        assert!(failed.is_empty(), "{}", failed.join("\n"));
    }
}
