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
use super::models::Collision;
use super::{Object, Target};
use indexmap::IndexMap;
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};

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
    /// What its areas have of their own, loaded as one is gone to: its table's place in the block (struct N64LevelArea; u32::MAX:
    /// nothing), and their parts of its data, one after another where the block ends.
    pub areas: u32,
    pub parts: Vec<Block>,
    /// Its moving textures' by their names (struct N64LevelQuads), a table's place in the block; u32::MAX: it has none.
    pub quads: u32,
    /// Its objects' paths, which its mod's Lua may ask for wherever it is.
    pub trajectories: Vec<Collision>,
    /// The level of the game's that it stands in for, as coopdx has it: the one whose script has its name (0: none).
    pub instead: u8,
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
        // LOAD_MODEL_FROM_GEO_EXT, by its mod's model's name, and JUMP_AREA_EXT
        0x41 => (First::Bbh, &[P]),
        0x42 => (First::Bbbb, &[W, P]),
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

/// Where each of coopdx's models is, and each of vanilla's geo layouts and collisions (build.rs): an actors' segment (common0,
/// common1, group0-17) or `level NAME`.
const PLACES: &str = include_str!(concat!(env!("OUT_DIR"), "/coopdx_model_places.txt"));
/// The segments each of vanilla's levels loads for what's its own (build.rs): its name, a segment's number and its name.
const VANILLA_LOADS: &str = include_str!(concat!(env!("OUT_DIR"), "/coopdx_level_loads.txt"));
/// The models of another vanilla level's data the console has copies of (n64/segments/vanilla_objects.c), which a
/// level loads with segment 9.
const COPIES: [&str; 4] = ["E_MODEL_BITDW_SEESAW_PLATFORM", "E_MODEL_BITS_SEESAW_PLATFORM", "E_MODEL_TTC_ROTATING_HEXAGON", "E_MODEL_RR_SWINGING_PLATFORM"];
/// The skyboxes' segments by their backgrounds' ids (src/game/skybox.c's sSkyboxTextures).
const SKYBOXES: [&str; 10] = ["water", "bitfs", "wdw", "cloud_floor", "ccm", "ssl", "bbh", "bitdw", "clouds", "bits"];

/// The game's geo functions that draw what's in a vanilla level's own data: its paintings, its moving sand, lava and falls, its lights.
const OF_A_LEVEL: [&str; 9] = [
    "geo_painting_draw", "geo_movtex_draw_nocolor", "geo_movtex_draw_colored", "geo_movtex_draw_colored_no_update", "geo_movtex_draw_colored_2_no_update",
    "geo_movtex_update_horizontal", "geo_exec_inside_castle_light", "geo_exec_flying_carpet_create", "geo_exec_cake_end_screen",
];

/// A segment's load from the ROM as a vanilla level's script has it (LOAD_MIO0, n64/src/segments.c), its addresses
/// the game's to give.
fn load_mio0(segment: u32, name: &str) -> [Pointer; 3] {
    load(segment, &format!("{name}_mio0"))
}

fn load(segment: u32, name: &str) -> [Pointer; 3] {
    let rom = |end: &str| Pointer::To(Target::Import(format!("_{name}SegmentRom{end}")));
    [Pointer::Word(0x180C_0000 | segment), rom("Start"), rom("End")]
}

/// The number of the game's level whose script is of that name (level_FOLDER_entry), or 0.
fn level_of(script: &str) -> u8 {
    let folder = script.strip_prefix("level_").and_then(|s| s.strip_suffix("_entry"));
    let levels = include_str!("../../../../levels/level_defines.h").lines().filter_map(|l| l.strip_prefix("DEFINE_LEVEL("));
    // DEFINE_LEVEL("BATTLE FIELD", LEVEL_BOB, COURSE_BOB, bob, ...)
    let named = levels.map(|l| l.split(',').map(str::trim).collect::<Vec<_>>()).find(|l| l.get(3).copied() == folder);
    let number = named.and_then(|l| constants().get(l[1]).copied());
    number.and_then(|n| u8::try_from(n).ok()).unwrap_or(0)
}

/// Each of a script's commands: its place, in words, its type and its other words.
fn commands(words: &[(u32, Option<Ptr>)]) -> impl Iterator<Item = (usize, u32, &[(u32, Option<Ptr>)])> {
    let mut at = 0;
    std::iter::from_fn(move || {
        let (i, w) = (at, words.get(at)?.0);
        at = (i + ((w >> 8 & 0xFF) as usize / 4).max(1)).min(words.len());
        Some((i, w & 0xFF, &words[i + 1..at.max(i + 1)]))
    })
}

/// The actors' group whose models' script a word of a script calls (script_func_global_N, levels/scripts.c): 0 is common0's.
fn group_called(word: Option<&(u32, Option<Ptr>)>) -> Option<u32> {
    match word {
        Some((_, Some(Ptr::To(n, 0)))) => n.strip_prefix("script_func_global_")?.parse::<u32>().ok()?.checked_sub(1),
        _ => None,
    }
}

/// The region of a group's segment: a vanilla level has common0, one of groups 1 to 11 and one of 12 to 17.
fn group_segment(group: u32) -> u32 {
    match group {
        0 => 0x08,
        1..=11 => 0x05,
        _ => 0x06,
    }
}

/// Geo layouts without their calls of those (GEO_ASM), for a level that hasn't a vanilla one's data; which there were.
fn not_of_a_level(geos: &mut Scripts, func: impl Fn(i32) -> Option<&'static str>) -> BTreeSet<String> {
    let mut called = BTreeSet::new();
    for words in geos.values_mut() {
        for i in 1..words.len() {
            if let ((asm, None), (_, Some(Ptr::Func(f)))) = (&words[i - 1], &words[i])
                && asm & 0xFF == 0x18
                && let Some(name) = func(*f).filter(|name| OF_A_LEVEL.contains(name))
            {
                called.insert(name.to_string());
                words[i] = (0, None);
            }
        }
    }
    called
}

type Scripts = IndexMap<String, Vec<(u32, Option<Ptr>)>>;

/// The calls of the groups' models' scripts that a level's own makes as a player comes to `area` (JUMP_AREA_EXT), in turn: each
/// one's script and place in it, and its group.
fn groups_called<'a>(scripts: &'a Scripts, entry: &'a str, area: u32) -> Vec<(&'a str, usize, u32)> {
    let (mut at, mut back, mut out) = ((entry, 0), vec![], vec![]);
    for _ in 0..100_000 {
        let (script, i) = at;
        let words = &scripts[script];
        let Some((w, _)) = words.get(i) else { break };
        let next = (script, i + ((w >> 8 & 0xFF) as usize / 4).max(1));
        let to = |k: usize| match words.get(i + k) {
            Some((_, Some(Ptr::To(n, off)))) => scripts.get_key_value(n).map(|(n, _)| (n.as_str(), *off as usize)),
            _ => None,
        };
        let on = match w & 0xFF {
            0x01 | 0x02 => None,
            0x05 => to(1),
            0x06 => to(1).inspect(|_| back.push(next)).or_else(|| {
                out.extend(group_called(words.get(i + 1)).map(|g| (script, i, g)));
                Some(next)
            }),
            0x07 => back.pop(),
            0x42 if words.get(i + 1).is_some_and(|(a, _)| *a == area) => to(2),
            _ => Some(next),
        };
        let Some(on) = on else { break };
        at = on;
    }
    out
}

/// An area of a level's: its index, its geo layout, and its collision and rooms.
struct Area {
    index: u32,
    geo: Option<String>,
    terrain: Vec<String>,
}

fn areas(scripts: &Scripts) -> Vec<Area> {
    let mut out: Vec<Area> = vec![];
    for words in scripts.values() {
        let mut within = false;
        for (i, cmd, rest) in commands(words) {
            let named = match rest.first() {
                Some((_, Some(Ptr::To(n, 0)))) => Some(n.clone()),
                _ => None,
            };
            match cmd {
                0x1F => out.push(Area { index: words[i].0 >> 16 & 0xFF, geo: named, terrain: vec![] }),
                0x2E | 0x2F if within => out.last_mut().unwrap().terrain.extend(named),
                _ => {}
            }
            within = cmd == 0x1F || within && cmd != 0x20;
        }
    }
    out
}

/// What only one of a level's areas has, for each of them, by the objects' names: what its geo layout draws, its collision and its
/// rooms, but for what another area has too, or an object. (Its geo layout itself is the level's: the console makes every area's nodes as
/// the level loads.)
fn own_of_areas(objects: &[Object], entry: &str, areas: &[Area], geos: &BTreeSet<String>, models: &BTreeSet<String>) -> Vec<HashSet<String>> {
    let index: HashMap<&str, &Object> = objects.iter().map(|o| (o.name.as_str(), o)).collect();
    let to = |name: &str| -> Vec<String> {
        let targets = index.get(name).into_iter().flat_map(|o| &o.fixups);
        targets.filter_map(|(_, t)| if let Target::Sym(n, _) = t { Some(n.clone()) } else { None }).collect()
    };
    let reach = |from: Vec<String>, follow: &dyn Fn(&str, &str) -> bool| {
        let (mut seen, mut todo) = (HashSet::new(), from);
        while let Some(name) = todo.pop() {
            if seen.insert(name.clone()) {
                todo.extend(to(&name).into_iter().filter(|t| follow(&name, t)));
            }
        }
        seen
    };
    let all = |_: &str, _: &str| true;
    let layouts: Vec<HashSet<String>> = areas.iter().map(|a| reach(a.geo.iter().cloned().collect(), &|_, t| geos.contains(t))).collect();
    let has: Vec<HashSet<String>> = areas.iter().zip(&layouts).map(|(a, layouts)| {
        let drawn = layouts.iter().flat_map(|g| to(g)).filter(|t| !geos.contains(t));
        reach(drawn.chain(a.terrain.iter().cloned()).collect(), &all)
    }).collect();
    let objects_have = reach(models.iter().cloned().collect(), &all);
    let level_has = reach(vec![entry.to_string()], &|from, t| {
        let an_area_s = layouts.iter().any(|l| l.contains(from)) && !geos.contains(t) || areas.iter().any(|a| a.terrain.iter().any(|n| n == t));
        !an_area_s
    });
    (0..areas.len()).map(|k| {
        let others = |n: &String| has.iter().enumerate().any(|(j, h)| j != k && h.contains(n));
        has[k].iter().filter(|n| !objects_have.contains(*n) && !level_has.contains(*n) && !others(n)).cloned().collect()
    }).collect()
}

/// The surface types whose triangles have a fourth word, their force (src/engine/surface_load.c's surface_has_force).
const FORCE: [i16; 7] = [0x04, 0x0E, 0x24, 0x25, 0x27, 0x2C, 0x2D];
/// The console's bytes of a surface, a surface's node and a cell (struct Surface, struct SurfaceNode, and three nodes).
const SURFACE: usize = 56;
const NODE: usize = 16;
const CELL: usize = 48;
/// A level's bytes in the console's level region (n64/src/levels.c): its block with its tables, and its cells if they're past
/// 16 a side, each of them twice (its own surfaces' and moving objects').
fn in_the_region(block: &Block, parts: &[Block], cells: i32) -> usize {
    let whole = |b: &Block| (b.data.len() + b.relocs.len() * 4 + b.imports.len() * 8).next_multiple_of(16);
    // (a part goes where the block's tables were)
    parts.iter().map(|p| block.data.len() + whole(p)).chain([whole(block)]).max().unwrap() + cells_bytes(cells)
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
    let trajectories = model.trajectories.iter().map(|(name, words)| Collision { name: name.clone(), words: words.clone() }).collect();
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
    let (mut skyboxes, mut skybox_of, mut effects) = (BTreeSet::new(), HashMap::new(), false);
    for (geo, words) in &model.geos {
        for (i, (w, p)) in words.iter().enumerate() {
            let calls = |name| matches!(words.get(i + 1), Some((_, Some(Ptr::Func(f)))) if func(*f) == Some(name));
            if p.is_none() && w & 0xFF == 0x19 && calls("geo_skybox_main") {
                skyboxes.insert(w >> 16);
                skybox_of.entry(geo.clone()).or_insert(w >> 16);
            }
            // its weather (snow, bubbles, lava's...), whose textures are in the effect segment
            if p.is_none() && w & 0xFF == 0x18 && w >> 16 != 0 && calls("geo_envfx_main") {
                effects = true;
            }
        }
    }
    // each area's static collision's triangles (what its TERRAIN command names), and the farthest x or z of any
    let terrains: Vec<_> = scripts.values().flat_map(|words| commands(words)).filter_map(|(_, cmd, rest)| match rest.first() {
        Some((_, Some(Ptr::To(n, _)))) if cmd == 0x2E => collisions.get(n).map(|c| triangles(c)),
        _ => None,
    }).collect();
    let farthest = terrains.iter().flatten().flat_map(|(b, _)| b.map(i32::abs)).max().unwrap_or(0);
    // the geo layouts of its own that its scripts name, and what they name of the game's: where that is says which segments it needs
    let mut named: Vec<String> = vec![];
    let places: HashMap<&str, &str> = PLACES.lines().filter_map(|l| l.split_once(' ')).collect();
    let (mut common0, mut groups, mut copies, mut vanilla) = (false, BTreeSet::new(), false, BTreeSet::new());
    for (_, p) in scripts.values().flatten() {
        let (token, own) = match p {
            Some(Ptr::To(n, 0)) if model.geos.contains_key(n) => {
                if !named.contains(n) {
                    named.push(n.clone());
                }
                continue;
            }
            Some(Ptr::Lua(token)) => (token.as_str(), false),
            Some(Ptr::To(n, 0)) => (n.as_str(), true),
            _ => continue,
        };
        copies |= COPIES.contains(&token);
        match places.get(token).copied() {
            Some("common0") => common0 = true,
            Some(g) if g.starts_with("group") && g != "group0" => {
                groups.insert(g[5..].parse::<u32>().unwrap());
            }
            Some(l) if own && l.starts_with("level ") => _ = vanilla.insert(&l[6..]),
            _ => {}
        }
    }
    let its_areas = areas(&scripts);
    let mut inserted: Vec<Pointer> = vec![];
    // (areas with others each: loaded as the area is, n64/src/levels.c)
    let one_skybox = its_areas.iter().filter_map(|a| skybox_of.get(a.geo.as_ref()?)).collect::<BTreeSet<_>>().len() <= 1;
    let skybox = |bg: u32| SKYBOXES.get(bg as usize).map(|name| format!("{name}_skybox"));
    for bg in skyboxes.iter().filter(|bg| skybox(**bg).is_none()) {
        issues.entry("skyboxes the game hasn't (none drawn)").or_default().insert(format!("{bg}"));
    }
    if one_skybox && let Some(name) = skyboxes.first().and_then(|bg| skybox(*bg)) {
        inserted.extend(load_mio0(0x0A, &name));
    }
    if effects {
        inserted.extend(load_mio0(0x0B, "effect"));
    }
    if copies {
        inserted.extend(load_mio0(0x09, "vanilla_objects"));
    }
    // a vanilla level's own data, its scenery in this one's areas: what that level loads for it
    if let Some(&level) = vanilla.first() {
        for (segment, name) in VANILLA_LOADS.lines().filter_map(|l| l.strip_prefix(level)?.strip_prefix(' ')?.split_once(' ')) {
            let segment = u32::from_str_radix(segment, 16).unwrap();
            if !(segment == 0x0A && !skyboxes.is_empty() || segment == 0x0B && effects || segment == 0x09 && copies) {
                inserted.extend(load(segment, name));
            }
        }
    }
    if vanilla.is_empty() {
        let left_out = not_of_a_level(&mut model.geos, func);
        if !left_out.is_empty() {
            issues.insert("what the game draws of its own levels' data (not drawn)", left_out);
        }
    }
    if vanilla.len() > 1 {
        issues.entry("more than one vanilla level's scenery (the first's alone)").or_default().extend(vanilla.iter().skip(1).map(|l| l.to_string()));
    }
    // the groups whose models' scripts it calls: each loaded right before, one a region at a time on the way to any of its areas
    let (mut before, mut no_room, mut called) = (HashMap::new(), HashSet::new(), BTreeSet::new());
    for area in its_areas.iter().map(|a| a.index).chain(its_areas.is_empty().then_some(1)) {
        let mut taken = HashMap::new();
        for (script, at, group) in groups_called(&scripts, &name, area) {
            if *taken.entry(group_segment(group)).or_insert(group) == group {
                before.insert((script.to_string(), at), group);
                called.insert(group);
            } else {
                no_room.insert((script.to_string(), at));
            }
        }
    }
    // and those its objects need besides, their models' scripts called too (common0 as a group 0)
    let mut more = vec![];
    for group in common0.then_some(0).into_iter().chain(groups).filter(|g| !called.contains(g)) {
        if called.iter().chain(&more).any(|g| group_segment(*g) == group_segment(group)) {
            issues.entry("actors' segments past one a region (their objects drawn with the error model)").or_default().insert(format!("group{group}"));
        } else {
            more.push(group);
        }
    }
    let segment_name = |group: u32| if group == 0 { "common0".to_string() } else { format!("group{group}") };
    more.sort_by_key(|&g| (g == 0, g)); // (as Flood's always had them: the groups, then common0)
    for &g in &more {
        inserted.extend(load_mio0(group_segment(g), &segment_name(g)));
    }
    more.sort();
    for &g in &more {
        inserted.extend([Pointer::Word(0x0608_0000), Pointer::To(Target::Import(format!("script_func_global_{}", g + 1)))]);
    }
    // where they go: what its script's ALLOC_LEVEL_POOL is followed by (its first; an area may have a script of its own that it goes on
    // in), and a group's load before its models' script's call. What points past moves along
    let mut inserts: HashMap<String, BTreeMap<usize, Vec<Pointer>>> = HashMap::new();
    for (n, words) in &scripts {
        if let Some((alloc, ..)) = commands(words).find(|(_, cmd, _)| *cmd == 0x1D) {
            inserts.entry(n.clone()).or_default().insert(alloc + 1, inserted.clone());
        }
    }
    if !inserts.contains_key(&name) {
        return Err(format!("{file}: its script has no ALLOC_LEVEL_POOL"));
    }
    for ((script, at), group) in &before {
        if !no_room.contains(&(script.clone(), *at)) {
            inserts.entry(script.clone()).or_default().entry(*at).or_default().extend(load_mio0(group_segment(*group), &segment_name(*group)));
        }
    }
    let moved = |script: &str, off: u32| off + inserts.get(script).map_or(0, |all| all.range(..off as usize).map(|(_, words)| words.len() as u32).sum());
    // the segments it loads (LOAD_MIO0's segment, its word's last byte)
    let segments = inserts.values().flat_map(|all| all.values()).flatten().filter_map(|p| match p {
        Pointer::Word(w) if w >> 16 == 0x180C => Some(1u16 << (w & 0xFF)),
        _ => None,
    }).fold(if one_skybox { 0 } else { 1 << 0x0A }, |a, b| a | b);
    let geos: BTreeSet<String> = model.geos.keys().cloned().collect();
    let mut c = Converter::for_level(model, named)?;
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
                Pointer::To(Target::Sym(n.clone(), moved(n, *off) * 4))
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
    // and all of them by their names, which its mod's Lua asks for
    if !movtexqcs.is_empty() {
        let mut o = Object { name: "n64_quads".into(), global: true, align: 4, bytes: vec![], fixups: vec![] };
        for n in movtexqcs.keys() {
            o.pointer(&Pointer::To(Target::Sym(format!("quads_name_{n}"), 0)));
            o.pointer(&Pointer::To(Target::Sym(n.clone(), 0)));
            objects.push(Object { name: format!("quads_name_{n}"), global: false, align: 1, bytes: n.bytes().chain([0]).collect(), fixups: vec![] });
        }
        o.bytes.extend([0; 8]);
        objects.push(o);
    }
    let mut names = BTreeSet::new(); // the mod's Lua's that its objects have
    for (n, words) in &scripts {
        let mut o = Object { name: n.clone(), global: *n == name, align: 4, bytes: vec![], fixups: vec![] };
        let mut i = 0;
        while i < words.len() {
            let w = words[i].0;
            for p in inserts.get(n).and_then(|all| all.get(&i)).into_iter().flatten() {
                o.pointer(p);
            }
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
            // its call of a group's models' script, or a model of the game's, whose segment there's no room for beside another
            if let (0x06 | 0x22, Some((_, Some(Ptr::To(t, 0))))) = (cmd, words.get(i + 1)) {
                let place = places.get(t.as_str()).copied().unwrap_or("");
                let group = place.strip_prefix("group").and_then(|g| g.parse::<u32>().ok()).filter(|g| *g != 0);
                if no_room.contains(&(n.clone(), i))
                    || group.is_some_and(|g| !called.contains(&g) && !more.contains(&g))
                    || place.strip_prefix("level ").is_some_and(|l| vanilla.first() != Some(&l))
                {
                    issues.entry("models whose segment has no room beside another's (the error model)").or_default().insert(t.clone());
                    left_out = true;
                }
            }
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
                        // an object of the mod's own (its behavior or model a Lua name the game hasn't), or its model for one of the
                        // game's: its name, which the console looks for among the mod's as it places it or puts it there
                        // (src/engine/level_script.c's find_lua_param and level_cmd_load_model_from_geo_ext)
                        Err(e) if matches!(cmd, 0x3F | 0x40 | 0x41 | 0x43) && e.starts_with("Lua's") => {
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
            i += count;
        }
        objects.push(o);
    }
    for token in names {
        objects.push(Object { name: format!("lua_name_{token}"), global: false, align: 1, bytes: token.bytes().chain([0]).collect(), fixups: vec![] });
    }
    // what its areas have of their own (struct N64LevelArea, a row each and an end's): their skyboxes, and, where the level's too
    // big at once, their parts of it, whose places and sizes are there once they're linked
    let mut own: Vec<(u32, Option<String>, Option<usize>)> = vec![];
    for a in its_areas.iter().filter(|_| !one_skybox) {
        own.push((a.index, a.geo.as_ref().and_then(|g| skybox(*skybox_of.get(g)?)), None));
    }
    let table = |own: &[(u32, Option<String>, Option<usize>)]| {
        let mut o = Object { name: "n64_areas".into(), global: true, align: 4, bytes: vec![], fixups: vec![] };
        for (index, skybox, _) in own {
            o.word(*index);
            o.pointer(&skybox.as_ref().map_or(Pointer::Word(0), |name| load_mio0(0x0A, name)[1].clone()));
            (0..3).for_each(|_| o.word(0));
        }
        o.word(u32::MAX);
        o
    };
    let whole = objects.len();
    if !own.is_empty() {
        objects.push(table(&own));
    }
    let (mut block, mut parts) = (block::link(&objects)?, vec![]);
    let memory = super::level_memory();
    if in_the_region(&block, &[], 0) > memory && its_areas.len() > 1 {
        let models = scripts.values().flat_map(|words| commands(words)).filter_map(|(_, cmd, rest)| match rest.first() {
            Some((_, Some(Ptr::To(n, 0)))) if cmd == 0x22 && geos.contains(n) => Some(n.clone()),
            _ => None,
        });
        let sets = own_of_areas(&objects[..whole], &name, &its_areas, &geos, &models.collect());
        for (k, (a, _)) in its_areas.iter().zip(&sets).enumerate().filter(|(_, (_, set))| !set.is_empty()) {
            match own.iter_mut().find(|o| o.0 == a.index) {
                Some(o) => o.2 = Some(k),
                None => own.push((a.index, None, Some(k))),
            }
        }
        objects.truncate(whole);
        objects.push(table(&own));
        (block, parts) = block::link_parts(&objects, &sets)?;
        // each part's place, after the level's block and its tables, as pack.rs writes them
        let whole = |b: &Block| (b.data.len() + b.relocs.len() * 4 + b.imports.len() * 8).next_multiple_of(16);
        let table = block.symbols["n64_areas"] as usize;
        for (row, k) in own.iter().enumerate().filter_map(|(row, o)| Some((row, o.2?))) {
            let place = whole(&block) + parts[..k].iter().map(whole).sum::<usize>();
            let sizes = [place as u32, parts[k].data.len() as u32, (parts[k].relocs.len() as u32) << 16 | parts[k].imports.len() as u32];
            block.data[table + 20 * row + 8..][..12].copy_from_slice(&sizes.map(u32::to_be_bytes).concat());
        }
    }
    let script = block.symbols[&name];
    let need = in_the_region(&block, &parts, 0);
    if need > memory {
        return Err(format!("{file}: too big for the console: {} KB, its level memory {} KB", need / 1024, memory / 1024));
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
        + memory
        - need
        + HEAP_FOR_SURFACES;
    let candidates = [(16, 10), (32, 10), (16, 11), (64, 10), (32, 11), (16, 12)];
    let mut fits = vec![];
    for (cells, shift) in candidates.into_iter().filter(|&(c, s)| (c << s) >> 1 > farthest) {
        // (one area's surfaces at a time: the most any has)
        let each = terrains.iter().map(|t| (cell_lists(t, cells, shift), t.len()));
        let (floors, bytes) = each.fold((0, 0), |(floors, bytes), ((n, f), t)| (floors.max(f), bytes.max(t * SURFACE + n * NODE)));
        let bytes = bytes + cells_bytes(cells);
        fits.push((bytes > lent, floors, bytes, cells, shift));
    }
    fits.sort();
    let best = fits.first().copied();
    fits.retain(|&(.., cells, _)| in_the_region(&block, &parts, cells) <= memory);
    let all_fit = fits.first() == best.as_ref();
    let &(too_big, floors, bytes, cells, shift) = fits.first().ok_or_else(|| format!("{file}: collision past the console's cells' reach ({farthest})"))?;
    let nodes = terrains.iter().map(|t| cell_lists(t, cells, shift).0).max().unwrap_or(0);
    let most = terrains.iter().map(Vec::len).max().unwrap_or(0);
    let surfaces = u16::try_from(most).map_err(|_| format!("{file}: {most} collision triangles, more than the console counts"))?;
    if too_big {
        issues.entry("collision past the memory it lends (the rest from the heap)").or_default().insert(format!("{} KB of {} KB", bytes / 1024, lent / 1024));
    }
    issues.entry("collision cells").or_default().insert(format!("{cells} a side of {} (its longest list {floors} floors, {} KB)", 1 << shift, bytes / 1024));
    let place = |table: &str| block.symbols.get(table).copied().unwrap_or(u32::MAX);
    let (areas, quads, instead) = (place("n64_areas"), place("n64_quads"), level_of(&name));
    Ok((Level { name, block, script, cells: cells as u8, cell_shift: shift as u8, segments, surfaces, nodes: nodes as u32, areas, parts, quads, trajectories, instead, issues }, all_fit))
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

    /// A level of coopdx's own Super Mario 74 (mods/sm74), a ROM hack whose levels each have an area for each of its editions.
    fn sm74(level: &str) -> Level {
        let file = format!("level_{level}_entry.lvl");
        let raw = std::fs::read(std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../mods/sm74/levels").join(&file)).unwrap();
        convert(&file, &raw).unwrap()
    }
    /// The rows of a level's n64_areas: each area's index, whether it has a skybox of its own, its part's place and size.
    fn rows(l: &Level) -> Vec<(u32, bool, u32, u32)> {
        let word = |at: usize| u32::from_be_bytes(l.block.data[at..at + 4].try_into().unwrap());
        let rows = (0..).map(|k| l.areas as usize + 20 * k).take_while(|&at| word(at) != u32::MAX);
        rows.map(|at| (word(at), l.block.imports.iter().any(|(i, n)| *i as usize == at + 4 && n.contains("_skybox_")), word(at + 8), word(at + 12))).collect()
    }

    #[test]
    fn a_rom_hack_s_level_stands_in_for_the_game_s_of_its_name() {
        assert_eq!(["level_castle_courtyard_entry", "level_bob_entry", "level_ttm_entry", "level_mine_entry", "bob"].map(level_of), [26, 9, 36, 0, 0]);
        let has = |l: &Level, name: &str| l.block.imports.iter().any(|(_, n)| n == name);
        // its hub, both areas under one sky, which is loaded with it; what it has of the game's is that by its name
        let hub = sm74("castle_courtyard");
        assert_eq!((hub.instead, hub.parts.len(), hub.areas), (26, 0, u32::MAX));
        assert!(has(&hub, "bhvStarDoor") && has(&hub, "_common0_mio0SegmentRomStart") && hub.block.imports.iter().any(|(_, n)| n.ends_with("_skybox_mio0SegmentRomStart")));
        // another, each under its own: loaded as that area is gone to, and room left for either
        let wf = sm74("wf");
        assert_eq!((wf.instead, wf.parts.len(), wf.segments >> 0x0A & 1), (24, 0, 1));
        assert_eq!(rows(&wf), [(1, true, 0, 0), (2, true, 0, 0)]);
    }

    #[test]
    fn a_level_too_big_at_once_is_loaded_an_area_at_a_time() {
        let bits = sm74("bits");
        assert_eq!((bits.instead, bits.parts.len()), (21, 2));
        let whole = |b: &Block| (b.data.len() + b.relocs.len() * 4 + b.imports.len() * 8).next_multiple_of(16);
        // each part's place in the pack, after the level's block and those before it (its second area is its script's first)
        let (first, second) = (whole(&bits.block), whole(&bits.block) + whole(&bits.parts[0]));
        assert_eq!(rows(&bits), [(2, false, first as u32, bits.parts[0].data.len() as u32), (1, false, second as u32, bits.parts[1].data.len() as u32)]);
        // more than the console's level memory has room for, and each at a time less
        let all = bits.block.data.len() + bits.parts.iter().map(|p| p.data.len()).sum::<usize>();
        assert!(all > crate::convert::level_memory() && in_the_region(&bits.block, &bits.parts, bits.cells.into()) <= crate::convert::level_memory());
        // what a part points to is there with it: its own, or the level's
        for p in &bits.parts {
            let end = (bits.block.data.len() + p.data.len()) as u32;
            for at in &p.relocs {
                let to = u32::from_be_bytes(p.data[*at as usize..][..4].try_into().unwrap()).wrapping_add(bits.block.data.len() as u32);
                assert!(to < end, "{at:#x} to {to:#x} of {end:#x}");
            }
        }
    }

    /// A castle's painting left in a ROM hack's level, whose picture is in the castle's data: not drawn, and the rest as it was.
    #[test]
    fn what_a_level_draws_of_another_s_data_isn_t() {
        let funcs = ["geo_movtex_draw_water_regions", "geo_painting_draw", "geo_envfx_main"];
        let asm = |param: u32, f: i32| [(0x18 | param << 16, None), (0, Some(Ptr::Func(f)))];
        let mut geos = Scripts::default();
        geos.insert("area".into(), [&asm(0x5000, 0)[..], &asm(3, 1), &asm(0, 2), &[(0x01, None)]].concat());
        let left_out = not_of_a_level(&mut geos, |f| funcs.get(f as usize).copied());
        assert_eq!(left_out.into_iter().collect::<Vec<_>>(), ["geo_painting_draw"]);
        assert!(geos["area"] == [&asm(0x5000, 0)[..], &[(0x18 | 3 << 16, None), (0, None)], &asm(0, 2), &[(0x01, None)]].concat());
    }

    /// The scripts of the actors' groups are called on the way to an area: each area's own way.
    #[test]
    fn the_groups_each_area_of_a_level_calls() {
        let to = |name: &str, at: u32| (0, Some(Ptr::To(name.into(), at)));
        let (jump_area, link, back, exit) = (0x0C42, 0x0806, 0x0407, 0x0402);
        let mut scripts = Scripts::default();
        // INIT_LEVEL, a jump for area 2 to a script of its own, common0's, group 3's, a script with group 12's, and the end
        let entry = [vec![(0x041B, None), (jump_area, None), (2, None), to("second", 0), (link, None), to("script_func_global_1", 0)],
            vec![(link, None), to("script_func_global_4", 0), (link, None), to("more", 0), (exit, None), (link, None), to("script_func_global_9", 0)]].concat();
        scripts.insert("entry".into(), entry);
        scripts.insert("second".into(), vec![(link, None), to("more", 0), (0x0805, None), to("entry", 10)]);
        scripts.insert("more".into(), vec![(link, None), to("script_func_global_13", 0), (back, None)]);
        assert_eq!(groups_called(&scripts, "entry", 1), [("entry", 4, 0), ("entry", 6, 3), ("more", 0, 12)]);
        assert_eq!(groups_called(&scripts, "entry", 2), [("more", 0, 12)]);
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
                    let need = in_the_region(&l.block, &l.parts, l.cells.into());
                    assert!(need <= crate::convert::level_memory(), "{file}: {need} bytes of {}", crate::convert::level_memory());
                }
                Err(e) => println!("{file}: {e}"),
            }
        }
    }
}
