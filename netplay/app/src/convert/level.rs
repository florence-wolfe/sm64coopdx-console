//! A coopdx mod's level (its levels/NAME.lvl, which coopdx's DynOS reads), made a block the console loads into its
//! level region and runs (n64/src/levels.c): its display lists, textures and geo layouts as a character's
//! (model.rs), its collision, macro objects, objects' paths and moving textures as the game's 16-bit words, and its
//! level scripts with each command's words as the console's macros pack them (include/level_commands.h), where a
//! PC's little-endian ones have their fields in another order.

use super::block::{self, Block};
use super::dynos::{Model, Ptr};
use super::gbi::Pointer;
use super::lua::CONSTANTS;
use super::model::Converter;
use super::{Object, Target};
use indexmap::IndexMap;
use std::collections::{BTreeMap, BTreeSet, HashMap};

/// A level made a block: its script's name (what Lua's level_register names it by), the block, its script's place
/// in the block, and what was left out of it.
pub struct Level {
    pub name: String,
    pub block: Block,
    pub script: u32,
    /// Its collision cells a side and each one's size, 1 << cell_shift (src/engine/surface_load.h; cells): as many
    /// as its collision's farthest x or z needs, as small as the memory it lends its surfaces holds.
    pub cells: u8,
    pub cell_shift: u8,
    /// The segments its script loads, a bit each (the console lends the regions of those it doesn't to its surfaces).
    pub segments: u16,
    /// Its static surfaces and their nodes in its cells, at most: the console's pools' sizes.
    pub surfaces: u16,
    pub nodes: u32,
    pub issues: BTreeMap<&'static str, BTreeSet<String>>,
}

/// A level command's first word: CMD_BBH (its type, its size, a half) or CMD_BBBB.
#[derive(Clone, Copy)]
enum First {
    Bbh,
    Bbbb,
}

/// One of a level command's other words: as is (CMD_W), two halves (CMD_HH), four bytes (CMD_BBBB) or a pointer
/// (CMD_PTR, which may be a number: an object's Lua parameters).
#[derive(Clone, Copy, PartialEq)]
enum Word {
    W,
    Hh,
    Bbbb,
    P,
}

/// A command's words by its type (include/level_commands.h's macros); None for a segment's load, which a DynOS
/// level has with no addresses (a PC has every segment), and which the console's own load of the level stands for.
fn layout(cmd: u32) -> Result<Option<(First, &'static [Word])>, String> {
    use Word::*;
    Ok(Some(match cmd {
        0x02 | 0x03 | 0x04 | 0x07 | 0x08 | 0x09 | 0x0A | 0x13 | 0x14 | 0x15 | 0x1B | 0x1C | 0x1D | 0x1E | 0x20
        | 0x31 | 0x32 | 0x37 | 0x38 => (First::Bbh, &[]),
        0x00 | 0x01 => (First::Bbh, &[P, P, P]),
        0x05 | 0x06 | 0x11 | 0x12 | 0x21 | 0x22 | 0x2E | 0x2F | 0x39 => (First::Bbh, &[P]),
        0x36 => (First::Bbh, &[Hh]),
        0x0B => (First::Bbbb, &[W]),
        0x0C | 0x0D | 0x25 => (First::Bbbb, &[W, P]),
        0x1F => (First::Bbbb, &[P]),
        0x24 | 0x3F => (First::Bbbb, &[Hh, Hh, Hh, W, P]),
        0x40 => (First::Bbbb, &[Hh, Hh, Hh, W, P, P]),
        0x26 | 0x27 => (First::Bbbb, &[Bbbb]),
        0x28 | 0x2B | 0x3B => (First::Bbbb, &[Hh, Hh]),
        0x29 | 0x2A | 0x30 => (First::Bbbb, &[]),
        0x43 => (First::Bbh, &[P, P, P, P, P, P, P, P, P, P]),
        0x16 | 0x17 | 0x18 | 0x1A => return Ok(None),
        _ => return Err(format!("level command 0x{cmd:02X}, which this doesn't write")),
    }))
}

/// A PC's word as the console's macros make it: a first word's type and size bytes (and two more, or a half),
/// two halves, or four bytes.
fn first(kind: First, w: u32) -> u32 {
    match kind {
        First::Bbh => (w & 0xFF) << 24 | (w >> 8 & 0xFF) << 16 | w >> 16,
        First::Bbbb => w.swap_bytes(),
    }
}

/// Where each of coopdx's models is (build.rs): an actors' segment (common0, common1, group0-17) or `level NAME`.
const PLACES: &str = include_str!(concat!(env!("OUT_DIR"), "/coopdx_model_places.txt"));
/// The models of another vanilla level's data the console has copies of (n64/segments/vanilla_objects.c), which a
/// level loads with segment 9.
const COPIES: [&str; 4] = ["E_MODEL_BITDW_SEESAW_PLATFORM", "E_MODEL_BITS_SEESAW_PLATFORM", "E_MODEL_TTC_ROTATING_HEXAGON", "E_MODEL_RR_SWINGING_PLATFORM"];
/// The skyboxes' segments by their backgrounds' ids (src/game/skybox.c's sSkyboxTextures).
const SKYBOXES: [&str; 10] = ["water", "bitfs", "wdw", "cloud_floor", "ccm", "ssl", "bbh", "bitdw", "clouds", "bits"];

/// A segment's load from the ROM as a vanilla level's script has it (LOAD_MIO0, n64/src/segments.c), its addresses
/// the game's to give.
fn load_mio0(segment: u32, name: &str) -> [Pointer; 3] {
    let rom = |end: &str| Pointer::To(Target::Import(format!("_{name}_mio0SegmentRom{end}")));
    [Pointer::Word(0x180C_0000 | segment), rom("Start"), rom("End")]
}

/// The surface types whose triangles have a fourth word, their force (src/engine/surface_load.c's surface_has_force).
const FORCE: [i16; 7] = [0x04, 0x0E, 0x24, 0x25, 0x27, 0x2C, 0x2D];
/// The console's bytes of a surface, a surface's node and a cell (struct Surface, struct SurfaceNode, and three nodes).
const SURFACE: usize = 56;
const NODE: usize = 16;
const CELL: usize = 48;
/// A level's bytes in the console's level region (n64/src/levels.c): its block with its tables, and its cells if they're past
/// 16 a side, each of them twice (its own surfaces' and moving objects').
fn in_the_region(block: &Block, cells: i32) -> usize {
    (block.data.len() + block.relocs.len() * 4 + block.imports.len() * 8).next_multiple_of(16) + cells_bytes(cells)
}

fn cells_bytes(cells: i32) -> usize {
    if cells > 16 { 2 * (cells * cells) as usize * CELL } else { 0 }
}

/// The heap the console may give a level's surfaces past the memory the level lends them.
const HEAP_FOR_SURFACES: usize = 320 << 10;

/// A collision's triangles (COL_INIT's vertices, then each type's triangles up to COL_TRI_STOP): each one's x and z
/// bounds, and whether it's a floor (its normal's y over gLevelValues.floorNormalMinY's 0.01).
fn triangles(collision: &[i16]) -> Vec<([i32; 4], bool)> {
    let n = collision.get(1).map_or(0, |&n| n.max(0) as usize);
    let vertex = |k: i16| collision.get(2 + 3 * k.max(0) as usize..5 + 3 * k.max(0) as usize).map(|v| [v[0], v[1], v[2]].map(i32::from));
    let (mut out, mut i) = (vec![], 2 + 3 * n);
    while i + 1 < collision.len() && collision[i] != 0x41 {
        let (kind, count) = (collision[i], collision[i + 1].max(0) as usize);
        i += 2;
        for _ in 0..count {
            let Some(t) = collision.get(i..i + 3) else { break };
            i += if FORCE.contains(&kind) { 4 } else { 3 };
            let (Some(a), Some(b), Some(c)) = (vertex(t[0]), vertex(t[1]), vertex(t[2])) else { continue };
            let (u, v) = ([b[0] - a[0], b[1] - a[1], b[2] - a[2]], [c[0] - a[0], c[1] - a[1], c[2] - a[2]]);
            let normal = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]].map(f64::from);
            let length = normal.iter().map(|x| x * x).sum::<f64>().sqrt();
            let floor = length > 0.0 && normal[1] / length > 0.01;
            let (xs, zs) = ([a[0], b[0], c[0]], [a[2], b[2], c[2]]);
            out.push(([*xs.iter().min().unwrap(), *xs.iter().max().unwrap(), *zs.iter().min().unwrap(), *zs.iter().max().unwrap()], floor));
        }
    }
    out
}

/// The nodes a level's triangles take in cells cells a side of 1 << shift, each one in each cell its x and z touch
/// (add_surface's lower_cell_index and upper_cell_index, 50 units' margins), and its longest list of floors.
fn cell_lists(triangles: &[([i32; 4], bool)], cells: i32, shift: u32) -> (usize, usize) {
    let (size, bound) = (1 << shift, (cells << shift) >> 1);
    let lower = |c: i32| {
        let c = (c + bound).max(0);
        (c / size - i32::from(c % size < 50)).max(0)
    };
    let upper = |c: i32| {
        let c = (c + bound).max(0);
        (c / size + i32::from(c % size > size - 50)).min(cells - 1)
    };
    let (mut nodes, mut floors) = (0, HashMap::new());
    for &([x0, x1, z0, z1], floor) in triangles {
        for x in lower(x0)..=upper(x1) {
            for z in lower(z0)..=upper(z1) {
                nodes += 1;
                if floor {
                    *floors.entry((x, z)).or_insert(0) += 1;
                }
            }
        }
    }
    (nodes, floors.values().copied().max().unwrap_or(0))
}

/// coopdx's constants' numbers (E_MODEL_*, id_bhv*: what an object's Lua parameters name), from its script.
fn constants() -> HashMap<&'static str, i64> {
    CONSTANTS
        .lines()
        .filter_map(|line| {
            let (name, value) = line.split_once('=')?;
            let name = name.trim();
            (!name.is_empty() && name.chars().all(|c| c.is_ascii_alphanumeric() || c == '_'))
                .then(|| Some((name, value.trim().parse().ok()?)))?
        })
        .collect()
}

/// A level's file (levels/NAME.lvl) made a block: its script is the one named after the file, as level_register
/// names a level by its script. Its meshes are in pieces as small as leaves its collision the cells it'd have without them.
pub fn convert(file: &str, raw: &[u8]) -> Result<Level, String> {
    let mut made = Err(String::new());
    for loads in [2, 4, 8, 16] {
        made = made_with(file, raw, loads);
        if let Ok((_, true)) = made {
            break;
        }
    }
    made.map(|(level, _)| level)
}

/// The same with its meshes' pieces of some `loads` of the RSP's vertices each; and whether its cells are those it'd have if the
/// console's level region had room for any.
fn made_with(file: &str, raw: &[u8], loads: usize) -> Result<(Level, bool), String> {
    let name = file.rsplit('/').next().unwrap_or(file).trim_end_matches(".lvl").to_string();
    let mut model = Model::read(raw).map_err(|e| format!("{file}: {e}"))?;
    let collisions = std::mem::take(&mut model.collisions);
    let scripts = std::mem::take(&mut model.level_scripts);
    let mut halves: IndexMap<String, Vec<i16>> = IndexMap::new();
    halves.extend(std::mem::take(&mut model.macros));
    halves.extend(std::mem::take(&mut model.trajectories));
    halves.extend(std::mem::take(&mut model.movtexs));
    let movtexqcs = std::mem::take(&mut model.movtexqcs);
    let rooms = std::mem::take(&mut model.rooms);
    if !scripts.contains_key(&name) {
        return Err(format!("{file}: no level script named {name}"));
    }
    let mut issues: BTreeMap<&'static str, BTreeSet<String>> = BTreeMap::new();

    // What a vanilla level's script loads and a DynOS level's has empty (a PC has every segment): its skybox (its
    // area's background, drawn by geo_skybox_main), and the actors' segments its objects' models are in, with their
    // models (script_func_global_N, levels/scripts.c), put after its level pool's allocation as a vanilla level's
    let funcs = super::model::builtin_functions();
    let func = |f: i32| usize::try_from(if f < 0 { funcs.len() as i64 + i64::from(f) } else { i64::from(f) }).ok().and_then(|k| funcs.get(k).copied());
    let (mut skyboxes, mut effects) = (BTreeSet::new(), false);
    for words in model.geos.values() {
        for (i, (w, p)) in words.iter().enumerate() {
            let calls = |name| matches!(words.get(i + 1), Some((_, Some(Ptr::Func(f)))) if func(*f) == Some(name));
            if p.is_none() && w & 0xFF == 0x19 && calls("geo_skybox_main") {
                skyboxes.insert(w >> 16);
            }
            // its weather (snow, bubbles, lava's...), whose textures are in the effect segment
            if p.is_none() && w & 0xFF == 0x18 && w >> 16 != 0 && calls("geo_envfx_main") {
                effects = true;
            }
        }
    }
    // its static collision's (the collisions its script's TERRAIN commands name) triangles and farthest x or z
    let mut terrain = vec![];
    let script_words = &scripts[&name];
    for (k, (w, _)) in script_words.iter().enumerate() {
        if w & 0xFF == 0x2E && w >> 8 & 0xFF == 8 && let Some((_, Some(Ptr::To(n, _)))) = script_words.get(k + 1) && let Some(c) = collisions.get(n) {
            terrain.extend(triangles(c));
        }
    }
    let farthest = terrain.iter().flat_map(|(b, _)| b.map(i32::abs)).max().unwrap_or(0);
    let places: HashMap<&str, &str> = PLACES.lines().filter_map(|l| l.split_once(' ')).collect();
    let (mut common0, mut groups, mut copies) = (false, BTreeSet::new(), false);
    for (_, p) in &scripts[&name] {
        let Some(Ptr::Lua(token)) = p else { continue };
        copies |= COPIES.contains(&token.as_str());
        match places.get(token.as_str()).copied() {
            Some("common0") => common0 = true,
            Some(g) if g.starts_with("group") && g != "group0" => {
                groups.insert(g[5..].parse::<u32>().unwrap());
            }
            _ => {}
        }
    }
    let mut inserted: Vec<Pointer> = vec![];
    match skyboxes.iter().next() {
        Some(&bg) if (bg as usize) < SKYBOXES.len() => inserted.extend(load_mio0(0x0A, &format!("{}_skybox", SKYBOXES[bg as usize]))),
        Some(bg) => {
            issues.entry("skyboxes the game hasn't (none drawn)").or_default().insert(format!("{bg}"));
        }
        None => {}
    }
    if effects {
        inserted.extend(load_mio0(0x0B, "effect"));
    }
    if copies {
        inserted.extend(load_mio0(0x09, "vanilla_objects"));
    }
    if skyboxes.len() > 1 {
        issues.entry("skyboxes past the first (its drawn in their place)").or_default().extend(skyboxes.iter().skip(1).map(|b| b.to_string()));
    }
    // a group of 1 to 11 in segment 5's region, of 12 to 17 in segment 6's, one each, as a vanilla level has them
    let mut region_groups = vec![];
    for (segment, range) in [(0x05, 1..=11), (0x06, 12..=17)] {
        let mut these = groups.iter().filter(|g| range.contains(*g));
        if let Some(&g) = these.next() {
            inserted.extend(load_mio0(segment, &format!("group{g}")));
            region_groups.push(g);
        }
        let more: Vec<String> = these.map(|g| format!("group{g}")).collect();
        if !more.is_empty() {
            issues.entry("actors' segments past one a region (their objects drawn with the error model)").or_default().extend(more);
        }
    }
    if common0 {
        inserted.extend(load_mio0(0x08, "common0"));
        inserted.extend([Pointer::Word(0x0608_0000), Pointer::To(Target::Import("script_func_global_1".into()))]);
    }
    for g in region_groups {
        inserted.extend([Pointer::Word(0x0608_0000), Pointer::To(Target::Import(format!("script_func_global_{}", g + 1)))]);
    }
    // the segments it loads (LOAD_MIO0's segment, its word's last byte)
    let segments = inserted.iter().filter_map(|p| match p {
        Pointer::Word(w) if w >> 16 == 0x180C => Some(1u16 << (w & 0xFF)),
        _ => None,
    }).fold(0, |a, b| a | b);
    // where: after its script's ALLOC_LEVEL_POOL (its first), which what points past moves along with
    let entry = &scripts[&name];
    let mut alloc_at = None;
    let mut k = 0;
    while k < entry.len() {
        if entry[k].0 & 0xFF == 0x1D {
            alloc_at = Some(k);
            break;
        }
        k += ((entry[k].0 >> 8 & 0xFF) as usize / 4).max(1);
    }
    let alloc_at = alloc_at.ok_or_else(|| format!("{file}: its script has no ALLOC_LEVEL_POOL"))?;
    let shift = inserted.len() as u32;
    // its geo layouts' file named apart from its script (the converter names a file's last geo layout by it)
    let mut c = Converter::new(vec![(format!("{name}_area"), model)], None)?;
    c.pieces(loads)?;
    let mut objects = c.write()?;
    issues.extend(std::mem::take(&mut c.issues));
    let values = constants();

    // a pointer of the level's: to its own parts, to the graphics the converter wrote, or to the game's
    let pointer = |c: &mut Converter, p: &Option<Ptr>, word: u32| -> Result<Pointer, String> {
        Ok(match p {
            None => Pointer::Word(word),
            Some(Ptr::Lua(token)) => {
                let v = values.get(token.as_str()).ok_or_else(|| format!("Lua's {token}"))?;
                Pointer::Word(*v as u32)
            }
            Some(Ptr::To(n, off)) if scripts.contains_key(n) => {
                let off = if *n == name && *off as usize > alloc_at { off + shift } else { *off };
                Pointer::To(Target::Sym(n.clone(), off * 4))
            }
            Some(Ptr::To(n, _)) if collisions.contains_key(n) || halves.contains_key(n) || movtexqcs.contains_key(n) || rooms.contains_key(n) => {
                Pointer::To(Target::Sym(n.clone(), 0))
            }
            Some(Ptr::To(n, 0)) if !c.knows(n) => Pointer::To(Target::Import(n.clone())),
            _ => c.resolve_read(p.clone())?,
        })
    };
    let halves_object = |n: &str, words: &[i16], global: bool| Object {
        name: n.into(),
        global,
        align: 4,
        bytes: words.iter().flat_map(|w| w.to_be_bytes()).collect(),
        fixups: vec![],
    };
    for (n, words) in collisions.iter().chain(&halves) {
        objects.push(halves_object(n, words, false));
    }
    for (n, bytes) in &rooms {
        objects.push(Object { name: n.clone(), global: false, align: 4, bytes: bytes.clone(), fixups: vec![] });
    }
    // struct MovtexQuadCollection: an id and its quads' pointer
    for (n, items) in &movtexqcs {
        let mut o = Object { name: n.clone(), global: false, align: 4, bytes: vec![], fixups: vec![] };
        for (id, p) in items {
            o.bytes.extend((*id as u16).to_be_bytes());
            o.bytes.extend([0, 0]);
            o.pointer(&pointer(&mut c, p, 0)?);
        }
        objects.push(o);
    }
    let mut names = BTreeSet::new(); // the mod's Lua's that its objects have
    for (n, words) in &scripts {
        let mut o = Object { name: n.clone(), global: *n == name, align: 4, bytes: vec![], fixups: vec![] };
        let mut i = 0;
        while i < words.len() {
            let w = words[i].0;
            let (cmd, size) = (w & 0xFF, (w >> 8 & 0xFF) as usize);
            if size < 4 || size % 4 != 0 || i + size / 4 > words.len() {
                return Err(format!("{n}: level command 0x{cmd:02X} of {size} bytes at word {i}"));
            }
            let count = size / 4;
            // a no-op each word, so what points into the script still points to the same command
            let nop = |o: &mut Object| (0..count).for_each(|_| o.word(0x3204_0000));
            let Some((kind, rest)) = layout(cmd)? else {
                nop(&mut o);
                i += count;
                continue;
            };
            if rest.len() + 1 != count {
                return Err(format!("{n}: level command 0x{cmd:02X} of {size} bytes at word {i}, not {}", 4 * (rest.len() + 1)));
            }
            let mut cmd_words = Object { name: String::new(), global: false, align: 4, bytes: vec![], fixups: vec![] };
            cmd_words.word(first(kind, w));
            let mut left_out = false;
            // an object whose model is another vanilla level's (its data in the level region, where this one is)
            if matches!(cmd, 0x3F | 0x40 | 0x43) {
                for (_, p) in &words[i + 1..i + count] {
                    if let Some(Ptr::Lua(token)) = p
                        && places.get(token.as_str()).is_some_and(|p| p.starts_with("level "))
                        && !COPIES.contains(&token.as_str())
                    {
                        issues.entry("objects of another vanilla level's models (left out)").or_default().insert(token.clone());
                        left_out = true;
                    }
                }
            }
            for (k, kind) in rest.iter().enumerate() {
                let (w, p) = &words[i + 1 + k];
                match kind {
                    Word::W => cmd_words.word(*w),
                    Word::Hh => cmd_words.word((w & 0xFFFF) << 16 | w >> 16),
                    Word::Bbbb => cmd_words.word(w.swap_bytes()),
                    Word::P => match pointer(&mut c, p, *w) {
                        Ok(p) => cmd_words.pointer(&p),
                        // an object of the mod's own (its behavior or model a Lua name the game hasn't): its name, which
                        // the console looks for among the mod's as it places it (src/engine/level_script.c's find_lua_param)
                        Err(e) if matches!(cmd, 0x3F | 0x40 | 0x43) && e.starts_with("Lua's") => {
                            let token = e.trim_start_matches("Lua's ");
                            cmd_words.pointer(&Pointer::To(Target::Sym(format!("lua_name_{token}"), 0)));
                            names.insert(token.to_string());
                        }
                        Err(e) => return Err(format!("{n}: {e}")),
                    },
                }
            }
            if left_out {
                nop(&mut o);
            } else {
                let at = o.bytes.len();
                o.fixups.extend(cmd_words.fixups.into_iter().map(|(off, t)| (at + off, t)));
                o.bytes.extend(cmd_words.bytes);
            }
            if *n == name && i == alloc_at {
                for p in &inserted {
                    o.pointer(p);
                }
            }
            i += count;
        }
        objects.push(o);
    }
    for token in names {
        objects.push(Object { name: format!("lua_name_{token}"), global: false, align: 1, bytes: token.bytes().chain([0]).collect(), fixups: vec![] });
    }
    let block = block::link(&objects)?;
    let script = block.symbols[&name];
    let need = in_the_region(&block, 0);
    if need > super::level_memory() {
        return Err(format!("{file}: too big for the console: {} KB, its level memory {} KB", need / 1024, super::level_memory() / 1024));
    }
    // its cells (n64/src/levels.c): of those that reach its farthest x or z, the one whose longest list of floors is
    // the shortest (a floor's search reads its cell's), as its surfaces, their nodes and its cells past 16 a side fit
    // the memory it lends them (the level region's rest, the regions of the segments it doesn't load) and some heap
    let region = super::region;
    let lent = [(0x05, "REGION_05", "REGION_06"), (0x06, "REGION_06", "REGION_07"), (0x09, "REGION_09", "REGION_0A"), (0x0A, "REGION_0A", "REGION_0B"), (0x0B, "REGION_0B", "REGION_1A")]
        .iter()
        .filter(|(segment, ..)| segments >> segment & 1 == 0)
        .map(|(_, start, end)| region(end) - region(start))
        .sum::<usize>()
        + super::level_memory()
        - need
        + HEAP_FOR_SURFACES;
    let candidates = [(16, 10), (32, 10), (16, 11), (64, 10), (32, 11), (16, 12)];
    let mut fits = vec![];
    for (cells, shift) in candidates.into_iter().filter(|&(c, s)| (c << s) >> 1 > farthest) {
        let (nodes, floors) = cell_lists(&terrain, cells, shift);
        let bytes = terrain.len() * SURFACE + nodes * NODE + cells_bytes(cells);
        fits.push((bytes > lent, floors, bytes, cells, shift));
    }
    fits.sort();
    let best = fits.first().copied();
    fits.retain(|&(.., cells, _)| in_the_region(&block, cells) <= super::level_memory());
    let all_fit = fits.first() == best.as_ref();
    let &(too_big, floors, bytes, cells, shift) = fits.first().ok_or_else(|| format!("{file}: collision past the console's cells' reach ({farthest})"))?;
    let nodes = cell_lists(&terrain, cells, shift).0;
    let surfaces = u16::try_from(terrain.len()).map_err(|_| format!("{file}: {} collision triangles, more than the console counts", terrain.len()))?;
    if too_big {
        issues.entry("collision past the memory it lends (the rest from the heap)").or_default().insert(format!("{} KB of {} KB", bytes / 1024, lent / 1024));
    }
    issues.entry("collision cells").or_default().insert(format!("{cells} a side of {} (its longest list {floors} floors, {} KB)", 1 << shift, bytes / 1024));
    Ok((Level { name, block, script, cells: cells as u8, cell_shift: shift as u8, segments, surfaces, nodes: nodes as u32, issues }, all_fit))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_pc_s_level_command_words_are_the_console_s() {
        // CMD_BBH(0x36, 0x08, 0x1234) on a PC, the console's macro's word
        assert_eq!(first(First::Bbh, 0x1234_0836), 0x3608_1234);
        // WARP_NODE's CMD_BBBB(0x26, 0x08, 0x0A, 0x09)
        assert_eq!(first(First::Bbbb, 0x090A_0826), 0x2608_0A09);
    }

    #[test]
    fn coopdx_s_constants_name_models_and_behaviors() {
        let values = constants();
        assert_eq!(values.get("E_MODEL_YELLOW_COIN"), Some(&9));
        assert_eq!(values.get("id_bhvMario"), Some(&281));
    }

    /// Each level in CONVERT_LEVELS (a mod's levels folder, outside the repository) read and made a block.
    #[test]
    #[ignore]
    fn a_mod_s_levels_are_made_blocks() {
        let dir = std::env::var("CONVERT_LEVELS").expect("CONVERT_LEVELS: a mod's levels folder");
        let mut files: Vec<_> = std::fs::read_dir(&dir).unwrap().map(|e| e.unwrap().path()).collect();
        files.sort();
        for path in files.iter().filter(|p| p.extension().is_some_and(|e| e == "lvl")) {
            let raw = std::fs::read(path).unwrap();
            let file = path.file_name().unwrap().to_string_lossy();
            match convert(&file, &raw) {
                Ok(l) => {
                    println!(
                        "{file}: {} KB, {} relocs, imports {:?}, left out {:?}",
                        l.block.data.len() / 1024,
                        l.block.relocs.len(),
                        l.block.imports.iter().map(|i| i.1.as_str()).collect::<BTreeSet<_>>(),
                        l.issues
                    );
                    // the console stops at one whose block and cells aren't within its level region
                    let need = in_the_region(&l.block, l.cells.into());
                    assert!(need <= crate::convert::level_memory(), "{file}: {need} bytes of {}", crate::convert::level_memory());
                }
                Err(e) => println!("{file}: {e}"),
            }
        }
    }
}
