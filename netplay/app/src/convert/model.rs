//! A character's models (its body's and caps' DynOS files) as its block's objects: n64/tools/dynos_to_c.py's
//! Converter, then n64/tools/rdp_models.py, as the C compiler makes the arrays they write (the console's F3DEX3,
//! whose vertex buffer holds 56). Each pass is dynos_to_c.py's of the same name, and says why there; this
//! follows it step for step, as the build's packs are what it's checked against (mod.rs's tests). Of
//! rdp_models.py's rewrites only those for any model's lists are here: its others are for coopdx's own models'
//! names (metal textures, Toad's faces, texture halves) and loads past the vertex buffer (batch_vertices leaves
//! none), and a 32-bit texture it refuses is refused here. An empty texture loaded as a texture (its PNG wasn't
//! there for DynOS), which dynos_to_c.py refuses, is drawn grey.

use super::dynos::{Lights, Model, Ptr, Rgba, Texture, Vertex, png_decode};
use super::gbi::{self, Cmd, PASS, Pointer, Rect, Tile};
use super::{Object, Target};
use indexmap::{IndexMap, IndexSet};
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};

mod far;
pub mod shapes;

/// F3DEX3's vertex buffer (the release's microcode).
const VERTEX_BUFFER: i64 = 56;
const BITS: [i64; 4] = [4, 8, 16, 32];
const FMT_NAME: [&str; 5] = ["rgba", "yuv", "ci", "ia", "i"];
const GEOMETRY: u32 = 0x1 | 0x4 | 0x200 | 0x400 | 0x10000 | 0x20000 | 0x40000 | 0x80000 | 0x100000 | 0x200000;
/// coopdx's geometry mode bits for what F3DEX3 has under others (include/PR/gbi_extension.h, n64/include/PR/
/// gbi_f3dex3.h): packed normals (each vertex's normal in its flag, as F3DEX3 packs it), fresnel's color and alpha.
const COOPDX_TO_F3DEX3: [(u32, u32); 3] = [(0x80, 0x800), (0x40, 0x4000), (0x40_0000, 0x8000)];
/// coopdx's geometry mode bits F3DEX3 hasn't (its lighting engine, light map and culling inverted), which are others
/// of F3DEX3's: left out.
const COOPDX_ONLY: u32 = 0x4000 | 0x800 | 0x100;

/// Geometry mode bits as F3DEX3 has them.
fn f3dex3_geometry(bits: u32) -> u32 {
    COOPDX_TO_F3DEX3.iter().fold(bits & !COOPDX_ONLY, |b, &(coopdx, f3dex3)| if bits & coopdx != 0 { b & !coopdx | f3dex3 } else { b })
}
/// n64_color_sites' kinds (src/game/mario_misc.c).
const SITE_PRIM_PART: i64 = 0;
const SITE_ENV_PART: i64 = 1;
const SITE_ENV_RGB: i64 = 2;
/// Mario's colors, by the player's parts (src/game/player_palette.c's DEFAULT_MARIO_PALETTE).
const MARIO: [[u8; 3]; 8] = [[0, 0, 0xFF], [0xFF, 0, 0], [0xFF; 3], [0x72, 0x1C, 0x0E], [0x73, 0x06, 0], [0xFE, 0xC1, 0x79], [0xFF, 0, 0], [0xFF, 0, 0]];
/// How deep display lists may call one another, and geo layouts branch (a file's are a few deep).
const DEEPEST: usize = 64;

/// data/dynos_mgr_builtin.cpp's sDynosBuiltinFuncs names, in its order (a geo function's index in a file).
pub(super) fn builtin_functions() -> Vec<&'static str> {
    let text = include_str!("../../../../data/dynos_mgr_builtin.cpp");
    let table = &text[text.find("sDynosBuiltinFuncs[] = {").unwrap()..];
    let mut rest = &table[..table.find("\n};").unwrap()];
    let mut names = vec![];
    loop {
        let a = rest.find("define_builtin_function(").map(|at| at + "define_builtin_function(".len());
        let b = rest.find("{ .name = \"").map(|at| at + "{ .name = \"".len());
        let Some(at) = a.into_iter().chain(b).min_by_key(|&at| at) else { break };
        rest = &rest[at..];
        names.push(&rest[..rest.find(|c: char| !(c.is_ascii_alphanumeric() || c == '_')).unwrap_or(rest.len())]);
    }
    names
}

/// A command of a display list: the list's index in Converter::cmds, and the command's in the list.
type Ref = (usize, usize);

/// A texture's load, the tile it's loaded through, the tile it's read through and that tile's size command.
#[derive(Clone, Copy)]
struct Use {
    load: Ref,
    load_tile: Ref,
    tile: Ref,
    size: Option<Ref>,
}

struct Tex {
    src: String,
    fmt: i64,
    siz: i64,
    uses: Vec<Use>,
    palettes: IndexSet<(String, i64)>,
    palette: Option<String>,
    w: usize,
    h: usize,
    px: Vec<Rgba>,
    was: (usize, usize, i64),
    rect: bool,
    /// Made smaller by this converter's own passes (halve_rect, cap_textures): its texels no longer the vertices'.
    halved: bool,
    refit: HashSet<Ref>,
}

/// A vertex a triangle reads: a vertex array's, or what a parent's list left in a slot of the buffer.
#[derive(Clone, Debug, PartialEq, Eq, Hash, PartialOrd, Ord)]
enum Slot {
    Pinned(i64),
    At(String, i64),
}

/// A node of a geo layout's tree (model_cost.py's geo_children): its command, its layer, its display list.
struct Node {
    op: u32,
    layer: i64,
    dl: Option<String>,
    children: Vec<usize>,
}

/// A display list drawn by a geo layout's node: under which transform, in which layer, in which order, under
/// which switches' cases.
struct Drawn {
    bone: Option<usize>,
    layer: i64,
    order: usize,
    cases: Vec<(usize, usize)>,
    mesh: String,
}

/// What says whether a triangle's texture is read through a palette, as the lists have set it by then.
#[derive(Clone, Default)]
struct Reads {
    /// G_MDSFT_TEXTLUT's; None: no list has said.
    mode: Option<u32>,
    /// The tiles' formats.
    formats: HashMap<i64, i64>,
    /// The tile that's read, if one is.
    tile: Option<i64>,
    /// Whether the combine has a texture in it.
    combined: bool,
}

impl Reads {
    fn set(&mut self, c: &Cmd) {
        match c {
            Cmd::OtherMode { high: true, shift, n, data } if *shift <= 14 && shift + n >= 16 => self.mode = Some(data & 0xC000),
            Cmd::SetTile(t) => {
                self.formats.insert(t.tile, t.fmt);
            }
            Cmd::Texture { tile, on, .. } => self.tile = (*on != 0).then_some(*tile),
            Cmd::Combine(lerp) => self.combined = lerp.iter().any(|a| a.starts_with("TEXEL")),
            _ => {}
        }
    }

    /// The mode that a triangle drawn now needs, if the lists have it another: palettes for a CI texture, none for others.
    fn wanted(&self) -> Option<u32> {
        let wanted = if *self.formats.get(&self.tile?)? == 2 { 0x8000 } else { 0 };
        (self.combined && self.mode.is_some_and(|m| m != wanted)).then_some(wanted)
    }
}

type State = BTreeMap<i64, BTreeSet<String>>;
pub type ColorSites = IndexMap<[i64; 6], usize>;
/// The most player colors a character sets: what the game makes room for (src/game/mario_misc.c).
pub const MOST_SITES: usize = 64;

#[derive(Default)]
pub struct Converter {
    funcs: Vec<&'static str>,
    /// Each Lua function's use: a switch's or a geo function's (GEO_ASM).
    pub lua_usage: IndexMap<String, &'static str>,
    /// The player colors the lists set, numbered: (kind, part, offset, alpha, rgb, level and fraction).
    pub color_sites: ColorSites,
    pub issues: BTreeMap<&'static str, BTreeSet<String>>,
    lights: IndexMap<String, Lights>,
    lights_t: IndexMap<String, ([u8; 3], [i8; 3])>,
    ambients_t: IndexMap<String, [u8; 3]>,
    vertices: IndexMap<String, Vec<Vertex>>,
    dls: IndexMap<String, Vec<(u32, u32, Option<Ptr>)>>,
    geos: IndexMap<String, Vec<(u32, Option<Ptr>)>>,
    pngs: IndexMap<String, Vec<u8>>,
    refs: IndexMap<String, String>,
    palettes: BTreeSet<String>,
    /// Empty textures loaded as textures, drawn grey.
    blank: BTreeSet<String>,
    /// Those of them that are vanilla's, by their names: left out.
    vanilla: BTreeSet<String>,
    texlists: IndexMap<String, Vec<Option<Ptr>>>,
    /// Each file's own geo layout (its last), by the file's name.
    tops: IndexMap<String, String>,
    anims: u32,
    textures: IndexMap<String, Tex>,
    cmds: IndexMap<String, Vec<Cmd>>,
    groups: Vec<(usize, Vec<(String, Use)>)>,
    palette_count: IndexMap<String, i64>,
    palette_data: IndexMap<String, Vec<u16>>,
    keep: HashMap<String, i64>,
    inherited: HashMap<String, BTreeSet<i64>>,
    cap: Option<usize>,
    /// Its Lua functions are its moves', called while they're on.
    moves: bool,
    /// All the cases of the switches that they pick from are kept.
    cases: bool,
    /// A Lua mod's model (for_lua): its geo layouts call the functions its Lua has by their names.
    lua: bool,
    /// The geo layouts a level's scripts name (for_level): each area's, its objects'.
    named: Vec<String>,
    /// The lists its Lua names, and may change (n64/src/mod_gfx.c): each command in its place, as coopdx has them.
    pub kept: BTreeSet<String>,
    alias: HashMap<String, String>,
    /// The lists of triangles drawn on others in decal mode, and those they lie on (decals).
    decal_lists: HashSet<String>,
}

pub(super) fn geo_length(words: &[(u32, Option<Ptr>)], i: usize) -> Result<usize, String> {
    let (op, b) = (words[i].0 & 255, (words[i].0 >> 8) & 255);
    Ok(match op {
        0x01 | 0x03 | 0x04 | 0x05 | 0x09 | 0x0B | 0x0C | 0x17 | 0x20 => 1,
        0x00 | 0x02 | 0x0D | 0x0E | 0x15 | 0x16 | 0x18 | 0x19 | 0x22 | 0x23 => 2,
        // a level's area: its screen, its camera's frustum (and function) and its camera
        0x08 => 3,
        0x0A => 2 + usize::from(b != 0),
        0x0F => 5,
        0x10 => {
            let kind = (b >> 4) & 7;
            (if kind == 0 { 4 } else if kind == 1 || kind == 2 { 2 } else { 1 }) + (b >> 7) as usize
        }
        0x11 | 0x12 | 0x14 => 2 + (b >> 7) as usize,
        0x13 | 0x1C => 3,
        0x1D => (if b & 0x40 != 0 { 4 } else { 2 }) + (b >> 7) as usize,
        0x24 => if b & 0x80 != 0 { 8 } else { 5 },
        _ => return Err(format!("geo command 0x{op:02X}, which this doesn't read")),
    })
}

/// Where a geo command's display list is, if it has one (the macros model_cost.py's walks take one from).
fn geo_dl_word(op: u32, b: u32) -> Option<usize> {
    match op {
        0x15 => Some(1),
        0x13 => Some(2),
        0x10 if b & 0x80 != 0 => Some(match (b >> 4) & 7 {
            0 => 4,
            1 | 2 => 2,
            _ => 1,
        }),
        0x11 | 0x12 | 0x14 | 0x1D if b & 0x80 != 0 => Some(if op == 0x1D && b & 0x40 != 0 { 4 } else { 2 }),
        0x24 => Some(if b & 0x80 != 0 { 7 } else { 4 }),
        _ => None,
    }
}

/// decals' TRANSFORMS (GEO_BILLBOARD_WITH_PARAMS isn't one, as dynos_to_c.py names it).
fn geo_transform(op: u32) -> bool {
    matches!(op, 0x10 | 0x11 | 0x12 | 0x13 | 0x1C | 0x1D | 0x24)
}

fn geo_switch(op: u32) -> bool {
    op == 0x0E || op == 0x22
}

pub(super) fn rgba16(p: &Rgba) -> u16 {
    let c = |v: u8| ((u32::from(v) + 4) * 31 / 255) as u16;
    c(p[0]) << 11 | c(p[1]) << 6 | c(p[2]) << 1 | u16::from(p[3] != 0)
}

/// stb_image's, as n64graphics loads IA and I.
fn grey(p: &Rgba) -> u32 {
    (u32::from(p[0]) * 77 + u32::from(p[1]) * 150 + u32::from(p[2]) * 29) >> 8
}

fn rgba_from16(v: u16) -> Rgba {
    let c = |x: u16| ((x & 31) * 255 / 31) as u8;
    [c(v >> 11), c(v >> 6), c(v >> 1), if v & 1 != 0 { 255 } else { 0 }]
}

/// A texture's bytes in its format; a CI one's indices into palette.
pub fn encode_texture(fmt: i64, siz: i64, px: &[Rgba], palette: Option<&[u16]>) -> Result<Vec<u8>, String> {
    let bits = BITS[siz as usize];
    let values: Vec<u32> = match (fmt, bits) {
        (0, 16) => return Ok(px.iter().flat_map(|p| rgba16(p).to_be_bytes()).collect()),
        (0, 32) => return Ok(px.iter().flatten().copied().collect()),
        (2, _) => {
            let palette = palette.unwrap_or(&[]);
            let mut out = vec![];
            for p in px {
                out.push(palette.iter().position(|&v| v == rgba16(p)).ok_or("a CI texel not in its palette")? as u32);
            }
            out
        }
        (3, 16) => return Ok(px.iter().flat_map(|p| [grey(p) as u8, p[3]]).collect()),
        (3, 8) => px.iter().map(|p| ((grey(p) / 0x11) << 4) | (u32::from(p[3]) / 0x11)).collect(),
        (3, 4) => px.iter().map(|p| (grey(p) / 0x24) << 1 | u32::from(p[3] != 0)).collect(),
        (4, 8) => px.iter().map(grey).collect(),
        (4, 4) => px.iter().map(|p| grey(p) / 0x11).collect(),
        _ => return Err(format!("a texture of format {} {bits}-bit", FMT_NAME.get(fmt as usize).unwrap_or(&"?"))),
    };
    if bits == 8 {
        return Ok(values.iter().map(|&v| v as u8).collect());
    }
    Ok(values.chunks(2).map(|v| (v[0] << 4 | v.get(1).copied().unwrap_or(0)) as u8).collect())
}

/// The texture halved along its width (or height), each texel the mean of the two it replaces (or the first of
/// them: a CI texture's colors stay its palette's); an odd one's last with itself.
fn halve(w: usize, h: usize, px: &[Rgba], along_w: bool, mean: bool) -> (usize, usize, Vec<Rgba>) {
    let one = |a: Rgba, b: Rgba| if mean { std::array::from_fn(|i| (u32::from(a[i]) + u32::from(b[i])).div_ceil(2) as u8) } else { a };
    if along_w {
        let pair = |y: usize, x: usize| one(px[y * w + x], px[y * w + (x + 1).min(w - 1)]);
        (w.div_ceil(2), h, (0..h).flat_map(|y| (0..w).step_by(2).map(move |x| (y, x))).map(|(y, x)| pair(y, x)).collect())
    } else {
        let pair = |y: usize, x: usize| one(px[y * w + x], px[(y + 1).min(h - 1) * w + x]);
        (w, h.div_ceil(2), (0..h).step_by(2).flat_map(|y| (0..w).map(move |x| (y, x))).map(|(y, x)| pair(y, x)).collect())
    }
}

/// A tile's shift after its texture is made `steps` times smaller on that side: its coordinates shifted right that
/// many more (11 to 15 shift left, 16 less).
fn shift_up(shift: i64, steps: i64) -> i64 {
    if shift <= 10 || shift + steps < 16 { shift + steps } else { shift + steps - 16 }
}

/// And made `steps` times bigger.
fn shift_down(shift: i64, steps: i64) -> i64 {
    if shift <= 10 { (shift - steps).rem_euclid(16) } else { (shift - steps).max(11) }
}

/// A coordinate pair (10.2 fixed point, the second the last texel's) on a side made half as long.
fn halve_span(ul: &mut i64, lr: &mut i64) {
    let lr_new = ((*lr + 4) >> 1) - 4;
    (*ul, *lr) = (*ul >> 1, lr_new.max(*ul >> 1));
}

/// At most n RGBA16 values standing for colors (RGBA16 values with their counts): median cut.
pub(super) fn quantize(colors: &IndexMap<u16, usize>, n: usize) -> HashMap<u16, u16> {
    let channels = |v: u16| [v >> 11 & 31, v >> 6 & 31, v >> 1 & 31, v & 1];
    let mut boxes: Vec<Vec<(u16, usize)>> = vec![colors.iter().map(|(&v, &k)| (v, k)).collect()];
    while boxes.len() < n {
        boxes.sort_by_key(|b| std::cmp::Reverse(b.len()));
        let mut bx = boxes[0].clone();
        if bx.len() < 2 {
            break;
        }
        let spans: Vec<u16> = (0..4)
            .map(|c| bx.iter().map(|e| channels(e.0)[c]).max().unwrap() - bx.iter().map(|e| channels(e.0)[c]).min().unwrap())
            .collect();
        let c = spans.iter().position(|s| s == spans.iter().max().unwrap()).unwrap();
        bx.sort_by_key(|e| channels(e.0)[c]);
        let (mut half, total) = (0, bx.iter().map(|e| e.1).sum::<usize>());
        let mut i = 0;
        for (j, e) in bx.iter().enumerate() {
            i = j;
            half += e.1;
            if half * 2 >= total {
                break;
            }
        }
        let i = (i + 1).min(bx.len() - 1).max(1);
        boxes.splice(0..1, [bx[..i].to_vec(), bx[i..].to_vec()]);
    }
    let mut out = HashMap::new();
    for bx in &boxes {
        let total = bx.iter().map(|e| e.1).sum::<usize>();
        let mean = |c: usize| (bx.iter().map(|e| channels(e.0)[c] as usize * e.1).sum::<usize>() as f64 / total as f64).round_ties_even() as u16;
        let alpha = u16::from(bx.iter().filter(|e| e.0 & 1 != 0).map(|e| e.1).sum::<usize>() * 2 >= total);
        let value = mean(0) << 11 | mean(1) << 6 | mean(2) << 1 | alpha;
        for e in bx {
            out.insert(e.0, value);
        }
    }
    out
}

/// The vertex array and index a vertex load starts at, as read or as resolved.
fn vtx_at(ptr: &Pointer) -> Option<(String, i64)> {
    match ptr {
        Pointer::Read(Some(Ptr::To(name, off))) => Some((name.clone(), i64::from(*off))),
        Pointer::To(Target::Sym(name, at)) => Some((name.clone(), i64::from(*at / 16))),
        _ => None,
    }
}

type DrawnTris = (Vec<[Slot; 3]>, Option<Vec<Option<Slot>>>);

/// The triangles cmds draws, each as the vertices it reads, and the vertices it leaves in slots 0 to keep: what
/// batching them must not change.
fn drawn(cmds: &[Cmd], pinned: &BTreeSet<i64>, keep: Option<i64>) -> Result<DrawnTris, String> {
    let mut slots: HashMap<i64, Slot> = pinned.iter().map(|&v| (v, Slot::Pinned(v))).collect();
    let mut tris = vec![];
    for c in cmds {
        match c {
            Cmd::Vtx { ptr, n, v0 } => {
                let (a, i) = vtx_at(ptr).ok_or("a vertex load of no vertex array")?;
                for k in 0..*n {
                    slots.insert(v0 + k, Slot::At(a.clone(), i + k));
                }
            }
            Cmd::Tri(ts) => {
                for t in ts {
                    let mut tri = vec![];
                    for v in t {
                        tri.push(slots.get(v).ok_or_else(|| format!("a triangle of slot {v}, which nothing loads"))?.clone());
                    }
                    tris.push(tri.try_into().unwrap());
                }
            }
            _ => {}
        }
    }
    Ok((tris, keep.map(|keep| (0..=keep).map(|v| slots.get(&v).cloned()).collect())))
}

/// The batches' loads and triangles of tris (dynos_to_c.py's batch_vertices' flush): each batch's vertices but
/// the pinned ones, as runs of consecutive ones, from slot base.
fn flush(tris: &mut Vec<[Slot; 3]>, out: &mut Vec<Cmd>, base: i64, size: i64) {
    let mut batch: Vec<[Slot; 3]> = vec![];
    let all: Vec<Option<[Slot; 3]>> = tris.drain(..).map(Some).chain([None]).collect();
    for t in all {
        let used = batch.iter().chain(t.iter()).flatten().filter(|v| matches!(v, Slot::At(..))).collect::<HashSet<_>>().len();
        if t.is_none() || used as i64 > size - base {
            let verts: BTreeSet<&Slot> = batch.iter().flatten().filter(|v| matches!(v, Slot::At(..))).collect();
            let mut slot: HashMap<&Slot, i64> = HashMap::new();
            let mut runs: Vec<(String, i64, i64, i64)> = vec![];
            for v in verts {
                let Slot::At(a, i) = v else { unreachable!() };
                match runs.last_mut() {
                    Some(r) if r.0 == *a && r.1 + r.2 == *i => r.2 += 1,
                    _ => runs.push((a.clone(), *i, 1, base + slot.len() as i64)),
                }
                slot.insert(v, base + slot.len() as i64);
            }
            out.extend(runs.into_iter().map(|(a, i, k, at)| Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(a, i as u32))), n: k, v0: at }));
            let pairs: Vec<[i64; 3]> = batch
                .iter()
                .map(|u| std::array::from_fn(|k| match &u[k] {
                    Slot::Pinned(p) => *p,
                    v => slot[v],
                }))
                .collect();
            out.extend(pairs.chunks(2).map(|p| Cmd::Tri(p.to_vec())));
            batch.clear();
        }
        if let Some(t) = t {
            batch.push(t);
        }
    }
}

/// Whether two lists draw the same triangles, nine in ten of each one's the other's in any order (dynos_to_c.py's
/// decals' same_triangles).
fn same_triangles(a: &[[[i64; 3]; 3]], b: &[[[i64; 3]; 3]]) -> bool {
    let set = |l: &[[[i64; 3]; 3]]| -> HashSet<[[i64; 3]; 3]> {
        l.iter()
            .map(|t| {
                let mut t = *t;
                t.sort();
                t
            })
            .collect()
    };
    let (a, b) = (set(a), set(b));
    let shared = a.intersection(&b).count();
    shared * 10 >= a.len() * 9 && shared * 10 >= b.len() * 9
}

/// Whether most of top's triangles lie in base's: each one's middle and corners on the plane of one of base's
/// and inside it (dynos_to_c.py's decals).
fn lies_on(top: &[[[i64; 3]; 3]], base: &[[[i64; 3]; 3]]) -> bool {
    let mut planes = vec![];
    for [a, b, c] in base {
        let u: [i64; 3] = std::array::from_fn(|i| b[i] - a[i]);
        let v: [i64; 3] = std::array::from_fn(|i| c[i] - a[i]);
        let n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
        let length = (n.iter().map(|&x| i128::from(x) * i128::from(x)).sum::<i128>() as f64).sqrt();
        if length != 0.0 {
            planes.push((n.map(|x| x as f64 / length), a, b, c));
        }
    }
    let f = |p: &[i64; 3]| p.map(|x| x as f64);
    let inside = |p: [f64; 3], n: [f64; 3], a: &[i64; 3], b: &[i64; 3], c: &[i64; 3]| {
        if ((p[0] - a[0] as f64) * n[0] + (p[1] - a[1] as f64) * n[1] + (p[2] - a[2] as f64) * n[2]).abs() > 0.6 {
            return false;
        }
        for (e0, e1) in [(a, b), (b, c), (c, a)] {
            let edge: [f64; 3] = std::array::from_fn(|i| (e1[i] - e0[i]) as f64);
            let out = [edge[1] * n[2] - edge[2] * n[1], edge[2] * n[0] - edge[0] * n[2], edge[0] * n[1] - edge[1] * n[0]];
            let size = (out[0] * out[0] + out[1] * out[1] + out[2] * out[2]).sqrt();
            let size = if size == 0.0 { 1.0 } else { size };
            let e0 = f(e0);
            if ((p[0] - e0[0]) * out[0] + (p[1] - e0[1]) * out[1] + (p[2] - e0[2]) * out[2]) / size > 0.5 {
                return false;
            }
        }
        true
    };
    let covered = |p: [f64; 3]| planes.iter().any(|&(n, a, b, c)| inside(p, n, a, b, c));
    let on = top
        .iter()
        .filter(|t| {
            let mid: [f64; 3] = std::array::from_fn(|i| (t[0][i] + t[1][i] + t[2][i]) as f64 / 3.0);
            covered(mid) && t.iter().all(|p| covered(f(p)))
        })
        .count();
    on * 2 >= top.len() && !top.is_empty()
}

/// A list's triangles as they're put in pieces (Converter::pieces), each with its place in the list.
struct Pieces {
    name: String,
    /// a piece's vertices, at most
    most: usize,
    /// drawn through: in the order they're in
    through: bool,
    vertices: Vec<Vertex>,
    lists: Vec<(String, Vec<Cmd>)>,
}

type Placed = Vec<(usize, [Vertex; 3])>;
/// A list of fewer triangles is left as it is: a piece's box costs the RSP as much as a dozen vertices.
const FEWEST_IN_PIECES: usize = 12;

impl Pieces {
    fn array(&self) -> String {
        format!("{}_vertices", self.name)
    }

    fn load(&mut self, vertices: impl IntoIterator<Item = Vertex>) -> Cmd {
        let at = self.vertices.len();
        self.vertices.extend(vertices);
        Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(self.array(), at as u32))), n: (self.vertices.len() - at) as i64, v0: 0 }
    }

    fn different(tris: &Placed) -> usize {
        tris.iter().flat_map(|(_, t)| t).collect::<HashSet<_>>().len()
    }

    /// Two halves, across the longest way they lie.
    fn halves(&self, mut tris: Placed) -> [Placed; 2] {
        let middle = |t: &[Vertex; 3], k: usize| t.iter().map(|v| v.pos[k]).sum::<i64>();
        if !self.through {
            let long = |k: usize| {
                let of = || tris.iter().map(|(_, t)| middle(t, k));
                of().max().unwrap_or(0) - of().min().unwrap_or(0)
            };
            let k = (0..3).rev().max_by_key(|&k| long(k)).unwrap();
            tris.sort_by_key(|(i, t)| (middle(t, k), *i));
        }
        let mut other = tris.split_off(tris.len() / 2);
        tris.sort_by_key(|(i, _)| *i);
        other.sort_by_key(|(i, _)| *i);
        [tris, other]
    }

    /// The list of them: their box, the test, and them, or the lists of a quarter of them each.
    fn list(&mut self, tris: Placed) -> Vec<Cmd> {
        let along = |k: usize| {
            let of = || tris.iter().flat_map(|(_, t)| t).map(|v| v.pos[k].clamp(i16::MIN.into(), i16::MAX.into()));
            [of().min().unwrap(), of().max().unwrap()]
        };
        let (x, y, z) = (along(0), along(1), along(2));
        let corner = |i: usize| Vertex { pos: [x[i & 1], y[i >> 1 & 1], z[i >> 2]], flag: 0, st: [0; 2], color: [0; 4] };
        let mut out = vec![self.load((0..8).map(corner)), Cmd::Cull { first: 0, last: 7 }];
        if Pieces::different(&tris) <= self.most {
            self.batches(tris, &mut out);
        } else {
            for quarter in self.halves(tris).into_iter().flat_map(|half| self.halves(half)).collect::<Vec<_>>() {
                let list = self.list(quarter);
                let name = format!("{}_{}", self.name, self.lists.len());
                out.push(Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(name.clone(), 0))), raw: 0, branch: false });
                self.lists.push((name, list));
            }
        }
        out.push(Cmd::End);
        out
    }

    fn batches(&mut self, tris: Placed, out: &mut Vec<Cmd>) {
        if Pieces::different(&tris) > VERTEX_BUFFER as usize {
            return self.halves(tris).into_iter().for_each(|half| self.batches(half, out));
        }
        let slots: IndexSet<Vertex> = tris.iter().flat_map(|(_, t)| t).cloned().collect();
        let slotted: Vec<[i64; 3]> = tris.iter().map(|(_, t)| std::array::from_fn(|k| slots.get_index_of(&t[k]).unwrap() as i64)).collect();
        out.push(self.load(slots));
        out.extend(slotted.chunks(2).map(|pair| Cmd::Tri(pair.to_vec())));
    }
}

/// A list's first load of a texture through a tile it hasn't set before, and which: a list it calls did, or one that calls it.
fn unset_load(cmds: &[Cmd]) -> Option<(usize, i64)> {
    let (mut set, mut nothing) = (HashSet::new(), false);
    cmds.iter().enumerate().find_map(|(i, c)| {
        match c {
            Cmd::SetTile(t) => _ = set.insert(t.tile),
            // (fast64's reset at a material's end: a load from address 0)
            Cmd::Timg { ptr, raw, .. } => nothing = matches!(ptr, Pointer::Read(None)) && *raw == 0,
            Cmd::LoadBlock { tile, .. } | Cmd::LoadTile(Rect { tile, .. }) if !nothing && !set.contains(tile) => return Some((i, *tile)),
            _ => {}
        }
        None
    })
}

/// A list whose loads each have tiles of their own set, as fast64's have: vanilla's load several textures of a size, one
/// after another, through a tile set once, and read them so. None: they have.
fn with_own_tiles(cmds: &[Cmd]) -> Option<Vec<Cmd>> {
    let (mut tiles, mut sizes): (BTreeMap<i64, Tile>, HashMap<i64, Rect>) = (BTreeMap::new(), HashMap::new());
    let (mut used, mut out, mut more) = (HashSet::new(), vec![], false);
    let through = |c: &Cmd| match c {
        Cmd::LoadBlock { tile, .. } | Cmd::LoadTile(Rect { tile, .. }) => Some(*tile),
        _ => None,
    };
    let loading: HashSet<i64> = cmds.iter().filter_map(through).collect();
    // whether a tile is set anew before anything's drawn
    let set_next = |from: usize, tile: i64| {
        let mut before = cmds[from..].iter().take_while(|c| !matches!(c, Cmd::Tri(_) | Cmd::Dl { .. } | Cmd::End));
        before.any(|c| matches!(c, Cmd::SetTile(t) if t.tile == tile))
    };
    for (i, c) in cmds.iter().enumerate() {
        match c {
            Cmd::SetTile(t) => {
                tiles.insert(t.tile, *t);
                used.remove(&t.tile);
            }
            Cmd::TileSize(r) => _ = sizes.insert(r.tile, *r),
            _ => {}
        }
        let Some(load) = through(c).and_then(|t| tiles.get(&t).copied()) else {
            out.push(c.clone());
            continue;
        };
        if !used.insert(load.tile) {
            out.push(Cmd::SetTile(load));
            more = true;
        }
        out.push(c.clone());
        for (tile, t) in tiles.iter().filter(|(tile, t)| !loading.contains(tile) && t.tmem == load.tmem) {
            if !set_next(i, *tile) && !used.insert(*tile) {
                out.extend([Cmd::TileSync, Cmd::SetTile(*t)]);
                out.extend(sizes.get(tile).map(|r| Cmd::TileSize(*r)));
                more = true;
            }
        }
    }
    more.then_some(out)
}

/// The list a command calls, or goes on in.
fn called(c: &Cmd) -> Option<&String> {
    if let Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, 0))), .. } = c { Some(t) } else { None }
}

impl Converter {
    /// The files' models (each a file's name and what it has: a character's body, then its caps), converted.
    /// `cap`: every texture made smaller until its bytes are at most that many (cap_textures).
    pub fn new(files: Vec<(String, Model)>, cap: Option<usize>) -> Result<Converter, String> {
        Converter { cap, ..Converter::default() }.made(files)
    }

    /// Those of a character that its mod gives moves, so that the functions its geo layouts have in Lua are called (n64/src/moves.c):
    /// its body split first (shapes::split), or, `walked`, every case of their switches kept, its scripts going through them.
    pub fn with_moves(files: Vec<(String, Model)>, cap: Option<usize>, walked: bool) -> Result<Converter, String> {
        Converter { cap, moves: true, cases: walked, ..Converter::default() }.made(files)
    }

    /// A Lua mod's model, `names` what its scripts have strings of.
    pub fn for_lua(file: String, m: Model, cap: Option<usize>, names: &HashSet<String>) -> Result<Converter, String> {
        let kept = m.dls.keys().filter(|n| names.contains(*n)).cloned().collect();
        Converter { cap, lua: true, kept, ..Converter::default() }.made(vec![(file, m)])
    }

    /// A level's models, `named` the geo layouts its scripts name, any number of them.
    pub(super) fn for_level(m: Model, named: Vec<String>) -> Result<Converter, String> {
        Converter { named, ..Converter::default() }.made(vec![(String::new(), m)])
    }

    fn made(mut self, files: Vec<(String, Model)>) -> Result<Converter, String> {
        self.funcs = builtin_functions();
        for (file, m) in files {
            self.add(&file, m);
        }
        if !self.named.is_empty() {
            self.tops = self.named.iter().map(|n| (n.clone(), n.clone())).collect();
        }
        if !self.lua && !self.cases {
            self.first_cases()?;
        }
        self.drop_unreached();
        self.kept.retain(|n| self.dls.contains_key(n));
        self.analyze()?;
        let moved: Vec<String> = self.kept.iter().filter(|n| self.cmds[*n].len() != self.dls[*n].len()).cloned().collect();
        for name in moved {
            self.issue("lists its Lua names, their commands not in coopdx's places", name);
        }
        Ok(self)
    }

    /// How many bytes of `objects`, what it wrote (write), are its textures'.
    pub fn texture_bytes(&self, objects: &[Object]) -> usize {
        objects.iter().filter(|o| self.textures.contains_key(&o.name)).map(|o| o.bytes.len()).sum()
    }

    fn issue(&mut self, kind: &'static str, what: impl Into<String>) {
        self.issues.entry(kind).or_default().insert(what.into());
    }

    /// m's nodes, renamed with its file's name where another file has one of the name with other data.
    fn add(&mut self, file: &str, m: Model) {
        let stem = file.split('.').next().unwrap().to_string();
        let mut rename: HashMap<String, String> = HashMap::new();
        let mut clash = |name: &String| {
            rename.insert(name.clone(), format!("{stem}_{name}"));
        };
        fn differ<V: PartialEq>(src: &IndexMap<String, V>, dst: &IndexMap<String, V>, clash: &mut impl FnMut(&String)) {
            for (name, data) in src {
                if dst.get(name).is_some_and(|d| d != data) {
                    clash(name);
                }
            }
        }
        differ(&m.lights, &self.lights, &mut clash);
        differ(&m.lights_t, &self.lights_t, &mut clash);
        differ(&m.ambients_t, &self.ambients_t, &mut clash);
        differ(&m.vertices, &self.vertices, &mut clash);
        differ(&m.dls, &self.dls, &mut clash);
        differ(&m.geos, &self.geos, &mut clash);
        differ(&m.texlists, &self.texlists, &mut clash);
        for (name, t) in &m.textures {
            if let Texture::Png(data) = t
                && !data.is_empty()
                && self.pngs.get(name).is_some_and(|d| d != data)
            {
                clash(name);
            }
        }
        let name_of = |n: &String| rename.get(n).cloned().unwrap_or_else(|| n.clone());
        let ren = |p: &Option<Ptr>| match p {
            Some(Ptr::To(n, off)) if rename.contains_key(n) => Some(Ptr::To(rename[n].clone(), *off)),
            _ => p.clone(),
        };
        let top = m.geos.keys().last().map(name_of);
        for (n, d) in m.lights {
            self.lights.insert(name_of(&n), d);
        }
        for (n, d) in m.lights_t {
            self.lights_t.insert(name_of(&n), d);
        }
        for (n, d) in m.ambients_t {
            self.ambients_t.insert(name_of(&n), d);
        }
        for (n, d) in m.vertices {
            self.vertices.insert(name_of(&n), d);
        }
        for (n, d) in m.dls {
            self.dls.insert(name_of(&n), d.iter().map(|(w0, w1, p)| (*w0, *w1, ren(p))).collect());
        }
        for (n, d) in m.geos {
            self.geos.insert(name_of(&n), d.iter().map(|(w, p)| (*w, ren(p))).collect());
        }
        for (n, d) in m.texlists {
            self.texlists.insert(name_of(&n), d.iter().map(ren).collect());
        }
        for (n, t) in m.textures {
            let n = name_of(&n);
            match t {
                Texture::Ref(target) => {
                    self.refs.insert(n, name_of(&target));
                }
                Texture::Png(data) if !data.is_empty() => {
                    self.pngs.insert(n, data);
                }
                Texture::Png(_) => {
                    self.palettes.insert(n);
                }
            }
        }
        // DynOS's actor: its file's last geo layout, by the file's name (Lua's name for the model)
        if let Some(top) = top {
            self.tops.insert(top, stem);
        }
        self.anims += m.anims;
        if m.anims != 0 {
            self.issue("animations", file);
        }
    }

    /// A switch picked by a Lua function keeps its first case alone.
    fn first_cases(&mut self) -> Result<(), String> {
        let mut issues = vec![];
        for (name, words) in self.geos.iter_mut() {
            let (mut drop, mut i) = (vec![], 0);
            let op = |words: &[(u32, Option<Ptr>)], j: usize| words.get(j).map(|w| w.0 & 255).ok_or(format!("{name}: a geo layout cut short"));
            while i < words.len() {
                let n = geo_length(words, i)?;
                let func = if n > 1 { words.get(i + 1).ok_or(format!("{name}: a geo layout cut short"))?.1.clone() } else { None };
                if let Some(Ptr::Lua(f)) = &func
                    && geo_switch(words[i].0 & 255)
                    && i + n < words.len()
                    && words[i + n].0 & 255 == 0x04
                {
                    let (mut starts, mut depth, mut j) = (vec![], 0, i + n);
                    loop {
                        let o = op(words, j)?;
                        depth += i32::from(o == 0x04) - i32::from(o == 0x05);
                        if depth == 0 {
                            break;
                        }
                        if depth == 1 && o != 0x04 && o != 0x05 {
                            starts.push(j);
                        }
                        j += geo_length(words, j)?;
                    }
                    if starts.len() > 1 {
                        drop.push((starts[1], j));
                        issues.push(format!("{f} ({} cases)", starts.len()));
                    }
                }
                i += n;
            }
            if !drop.is_empty() {
                *words = words.iter().enumerate().filter(|(k, _)| !drop.iter().any(|&(a, b)| a <= *k && *k < b)).map(|(_, w)| w.clone()).collect();
            }
        }
        for what in issues {
            self.issue("Lua switches, their first case alone", what);
        }
        Ok(())
    }

    /// Only what the files' geo layouts (tops) draw.
    fn drop_unreached(&mut self) {
        let (mut seen, mut todo): (HashSet<String>, Vec<String>) = (HashSet::new(), self.tops.keys().cloned().collect());
        while let Some(name) = todo.pop() {
            if !seen.insert(name.clone()) {
                continue;
            }
            let geos = self.geos.get(&name).into_iter().flatten().map(|w| &w.1);
            let dls = self.dls.get(&name).into_iter().flatten().map(|c| &c.2);
            let texlists = self.texlists.get(&name).into_iter().flatten();
            for p in geos.chain(dls).chain(texlists) {
                if let Some(Ptr::To(n, _)) = p {
                    todo.push(n.clone());
                }
            }
            if let Some(r) = self.refs.get(&name) {
                todo.push(r.clone());
            }
        }
        let keep = |n: &String| seen.contains(n);
        self.lights.retain(|n, _| keep(n));
        self.lights_t.retain(|n, _| keep(n));
        self.ambients_t.retain(|n, _| keep(n));
        self.vertices.retain(|n, _| keep(n));
        self.dls.retain(|n, _| keep(n));
        self.geos.retain(|n, _| keep(n));
        self.texlists.retain(|n, _| keep(n));
        self.pngs.retain(|n, _| keep(n));
        self.refs.retain(|n, _| keep(n));
        self.palettes.retain(keep);
    }

    fn tex_name(&self, name: &str) -> String {
        let mut name = name;
        for _ in 0..=self.refs.len() {
            match self.refs.get(name) {
                Some(next) => name = next,
                None => break,
            }
        }
        name.to_string()
    }

    fn list_name(&self, li: usize) -> String {
        self.cmds.get_index(li).unwrap().0.clone()
    }

    fn at(&self, r: Ref) -> &Cmd {
        &self.cmds[r.0][r.1]
    }

    fn at_mut(&mut self, r: Ref) -> &mut Cmd {
        &mut self.cmds[r.0][r.1]
    }

    fn tile_at(&self, r: Ref) -> Tile {
        match self.at(r) {
            Cmd::SetTile(t) => *t,
            c => unreachable!("{c:?} isn't a tile"),
        }
    }

    fn tile_mut(&mut self, r: Ref) -> &mut Tile {
        match self.at_mut(r) {
            Cmd::SetTile(t) => t,
            c => unreachable!("{c:?} isn't a tile"),
        }
    }

    fn vertex(&self, array: &str, i: i64) -> Result<&Vertex, String> {
        let vtx = self.vertices.get(array).ok_or_else(|| format!("{array}, loaded as vertices, isn't a vertex array"))?;
        usize::try_from(i).ok().and_then(|i| vtx.get(i)).ok_or_else(|| format!("{array}'s vertex {i}, which it hasn't"))
    }

    /// Each display list's commands, and each texture's format, size and palette, from the loads that load it and
    /// the render tiles that read it; textures fitted into TMEM.
    fn analyze(&mut self) -> Result<(), String> {
        for (name, words) in &self.dls {
            let mut cmds = vec![];
            for (w0, w1, ptr) in words {
                cmds.push(gbi::decode(*w0, *w1, ptr.clone()).map_err(|e| format!("{name}: {e}"))?);
            }
            self.cmds.insert(name.clone(), cmds);
        }
        self.inline_loads();
        for li in 0..self.cmds.len() {
            self.simulate(li)?;
        }
        for i in 0..self.textures.len() {
            let src = self.textures[i].src.clone();
            let read = self.pngs.get(&src).map(|png| png_decode(png));
            if let Some(Err(why)) = &read {
                self.issue("textures the app can't read, drawn grey", format!("{src} ({why})"));
            }
            let t = &self.textures[i];
            let decoded = match read {
                Some(Ok(png)) => png,
                _ => {
                    // empty (blank), or a picture of another kind (a JPEG named .png): grey, as big as its first tile
                    // size reads, or 32x32
                    let size = t.uses.first().and_then(|u| u.size).map(|s| self.at(s).clone());
                    let (w, h) = match size {
                        Some(Cmd::TileSize(r)) => (((r.lrs - r.uls) >> 2) + 1, ((r.lrt - r.ult) >> 2) + 1),
                        _ => (32, 32),
                    };
                    let (w, h) = (w.clamp(1, 256) as usize, h.clamp(1, 256) as usize);
                    (w, h, vec![[128, 128, 128, if self.vanilla.contains(&src) { 0 } else { 255 }]; w * h])
                }
            };
            let t = &mut self.textures[i];
            (t.w, t.h, t.px) = decoded;
        }
        self.make_palettes()?;
        self.fit_tmem()?;
        self.vertex_chains()?;
        for li in 0..self.cmds.len() {
            let name = self.list_name(li);
            let pinned = self.inherited[&name].clone();
            self.cmds[li] = self.batch_vertices(li, VERTEX_BUFFER, self.keep.get(&name).copied(), &pinned)?;
        }
        self.two_cycles();
        self.palettes()?;
        self.decals()
    }

    /// Whether a list sets a tile, or one that it calls.
    fn sets(&self, list: &str, tile: i64, depth: usize) -> bool {
        depth < 8 && self.cmds.get(list).is_some_and(|cmds| cmds.iter().any(|c| match c {
            Cmd::SetTile(t) => t.tile == tile,
            c => called(c).is_some_and(|t| self.sets(t, tile, depth + 1)),
        }))
    }

    /// A list's commands in the place of a call to it.
    fn put_in(&mut self, list: &[Cmd], name: &str, at: usize) {
        let mut list = list.to_vec();
        match list.last_mut() {
            Some(Cmd::Dl { branch, .. }) if *branch => *branch = false, // it goes on in another: a call to that
            _ => list.retain(|c| !matches!(c, Cmd::End)),
        }
        let cmds = &mut self.cmds[name];
        let last = matches!(cmds[at], Cmd::Dl { branch: true, .. });
        cmds.splice(at..=at, list.into_iter().chain(last.then_some(Cmd::End)));
    }

    /// simulate tells what a list loads from its own tiles. Vanilla's bob-ombs' lists (mods have copies of them) load through
    /// tiles that a list they call sets, or the ones that call them: each is put in the list it's called from.
    fn inline_loads(&mut self) {
        let mut left = HashSet::new();
        while let Some((name, (at, tile))) = self.cmds.iter().find_map(|(n, cmds)| Some((n.clone(), unset_load(cmds).filter(|_| !left.contains(n))?))) {
            let setter = (0..at).rev().find_map(|i| Some((i, called(&self.cmds[&name][i]).filter(|t| self.sets(t, tile, 0))?.clone())));
            if let Some((i, setter)) = setter.filter(|_| !self.kept.contains(&name)) {
                let list = self.cmds[&setter].clone();
                self.put_in(&list, &name, i);
                continue;
            }
            let callers: Vec<String> = self.cmds.iter().filter(|(_, cmds)| cmds.iter().any(|c| called(c) == Some(&name))).map(|(n, _)| n.clone()).collect();
            let in_geo = self.geos.values().flatten().any(|w| matches!(&w.1, Some(Ptr::To(t, _)) if *t == name));
            if callers.is_empty() || in_geo || callers.iter().chain([&name]).any(|n| self.kept.contains(n)) || callers.contains(&name) {
                left.insert(name); // (which simulate says)
                continue;
            }
            let list = self.cmds.shift_remove(&name).unwrap();
            for caller in &callers {
                while let Some(i) = self.cmds[caller].iter().position(|c| called(c) == Some(&name)) {
                    self.put_in(&list, caller, i);
                }
            }
        }
        for (_, cmds) in self.cmds.iter_mut().filter(|(n, _)| !self.kept.contains(*n)) {
            if let Some(own) = with_own_tiles(cmds) {
                *cmds = own;
            }
        }
    }

    /// The textures list li loads: which texture each load loads (the last texture image's) into which TMEM
    /// address, and the render tile that then reads that address. The loads before each triangle are a group.
    fn simulate(&mut self, li: usize) -> Result<(), String> {
        let dl = self.list_name(li);
        let mut timg: Option<(usize, Option<Ptr>, u32)> = None;
        let mut tiles: HashMap<i64, usize> = HashMap::new();
        let mut loaded: HashMap<i64, (String, usize, usize, usize)> = HashMap::new();
        let mut tlut: Option<(String, i64)> = None;
        let mut group: Vec<(String, Use)> = vec![];
        let mut read_by: HashSet<usize> = HashSet::new();
        for i in 0..self.cmds[li].len() {
            match self.cmds[li][i].clone() {
                Cmd::Timg { ptr: Pointer::Read(p), raw, .. } => timg = Some((i, p, raw)),
                Cmd::Tri(_) if !group.is_empty() => self.groups.push((li, std::mem::take(&mut group))),
                Cmd::SetTile(t) => {
                    tiles.insert(t.tile, i);
                    let load = self.load_tile(li, i, t.tile);
                    self.tile_mut((li, i)).load = load;
                    if !load && loaded.contains_key(&t.tmem) && !self.loaded_anew(li, i, t, &tiles) {
                        self.read(li, i, i, &loaded, &tlut, &mut group, &mut read_by)?;
                    }
                }
                c @ (Cmd::LoadBlock { .. } | Cmd::LoadTile(_) | Cmd::LoadTlut { .. }) => {
                    // fast64's reset at a material's end: a load from address 0, left out
                    if let Some((at, None, 0)) = timg {
                        self.cmds[li][at] = Cmd::Dropped;
                        self.cmds[li][i] = Cmd::Dropped;
                        continue;
                    }
                    let (image, src) = match &timg {
                        Some((at, Some(Ptr::To(name, _)), _)) => (*at, self.tex_name(name)),
                        // (a ROM hack's level's list begins with its editor's own load, of what was there, and nothing's drawn with it)
                        None if !self.drawn_after(li, i) => {
                            self.cmds[li][i] = Cmd::Dropped;
                            continue;
                        }
                        _ => return Err(format!("{dl}: a load with no texture image before it")),
                    };
                    let tile = match c {
                        Cmd::LoadBlock { tile, .. } | Cmd::LoadTlut { tile, .. } | Cmd::LoadTile(Rect { tile, .. }) => tile,
                        _ => unreachable!(),
                    };
                    if let Cmd::LoadTlut { count, .. } = c {
                        tlut = Some((src.clone(), count + 1));
                        self.palettes.insert(src);
                        continue;
                    }
                    if !self.pngs.contains_key(&src) {
                        // an empty texture (DynOS's of a CI texture's palette, or one its PNG wasn't there for), or one of
                        // vanilla's, by its name, which DynOS has from the game
                        if self.palettes.contains(&src) {
                            self.issue("textures the files have empty, drawn grey", src.clone());
                        } else {
                            self.vanilla.insert(src.clone());
                            self.issue("vanilla's own textures, which the app hasn't, left out", src.clone());
                        }
                        self.blank.insert(src.clone());
                    }
                    let ti = *tiles.get(&tile).ok_or_else(|| format!("{dl}: a load through tile {tile}, which isn't set"))?;
                    let tmem = self.tile_at((li, ti)).tmem;
                    loaded.insert(tmem, (src, i, ti, image));
                    for t in 0..8 {
                        if let Some(&k) = tiles.get(&t) {
                            let s = self.tile_at((li, k));
                            if !s.load && s.tmem == tmem {
                                self.read(li, i, k, &loaded, &tlut, &mut group, &mut read_by)?;
                            }
                        }
                    }
                }
                _ => {}
            }
        }
        if !group.is_empty() {
            self.groups.push((li, group));
        }
        Ok(())
    }

    /// Tile k reads the texture the last load at its TMEM address loaded (simulate's read).
    #[allow(clippy::too_many_arguments)]
    fn read(
        &mut self,
        li: usize,
        i: usize,
        k: usize,
        loaded: &HashMap<i64, (String, usize, usize, usize)>,
        tlut: &Option<(String, i64)>,
        group: &mut Vec<(String, Use)>,
        read_by: &mut HashSet<usize>,
    ) -> Result<(), String> {
        if !read_by.insert(k) {
            return Ok(());
        }
        let dl = self.list_name(li);
        let tile = self.tile_at((li, k));
        let (src, load, load_tile, image) = loaded[&tile.tmem].clone();
        let size = (i + 1..self.cmds[li].len()).find(|&j| matches!(&self.cmds[li][j], Cmd::TileSize(r) if r.tile == tile.tile));
        let mut tex = src.clone();
        if let Some(t) = self.textures.get(&tex)
            && (t.fmt, t.siz) != (tile.fmt, tile.siz)
        {
            let fmt = FMT_NAME.get(tile.fmt as usize).ok_or_else(|| format!("{dl}: a tile of format {}", tile.fmt))?;
            tex = format!("{src}_as_{fmt}{}", BITS[tile.siz as usize]);
            self.issue("textures read in two formats (a copy for each)", tex.clone());
        }
        // a CI texture read through another palette than before: a copy for each (on PC a mod's texture is drawn in
        // its PNG's colors whatever palette is loaded, DynOS uploading its own, data/dynos_mgr_tex.cpp)
        if tile.fmt == 2
            && let Some((pal, _)) = tlut
            && self.textures.get(&tex).is_some_and(|t| t.palettes.iter().any(|(p, _)| p != pal))
        {
            tex = format!("{tex}_with_{pal}");
            self.issue("textures read through two palettes (a copy for each)", tex.clone());
        }
        if let Cmd::Timg { tex: t, .. } = &mut self.cmds[li][image] {
            *t = Some(tex.clone());
        }
        let t = self.textures.entry(tex.clone()).or_insert_with(|| Tex {
            src,
            fmt: tile.fmt,
            siz: tile.siz,
            uses: vec![],
            palettes: IndexSet::new(),
            palette: None,
            w: 0,
            h: 0,
            px: vec![],
            was: (0, 0, 0),
            rect: false,
            halved: false,
            refit: HashSet::new(),
        });
        if tile.fmt == 2 {
            let tlut = tlut.as_ref().ok_or_else(|| format!("{dl}: {tex} is CI, with no palette loaded"))?;
            if tile.palette != 0 {
                return Err(format!("{dl}: {tex} reads palette {} of its TLUT, which this doesn't make", tile.palette));
            }
            t.palettes.insert(tlut.clone());
        }
        let u = Use { load: (li, load), load_tile: (li, load_tile), tile: (li, k), size: size.map(|j| (li, j)) };
        t.uses.push(u);
        group.push((tex, u));
        Ok(())
    }

    /// Whether something's drawn after command i, a load, before the next one.
    fn drawn_after(&self, li: usize, i: usize) -> bool {
        let mut next = self.cmds[li][i + 1..].iter();
        next.find(|c| matches!(c, Cmd::LoadBlock { .. } | Cmd::LoadTile(_) | Cmd::Tri(_) | Cmd::Dl { .. })).is_some_and(|c| matches!(c, Cmd::Tri(_) | Cmd::Dl { .. }))
    }

    /// Whether what `set` (command i, a tile's) reads as something's drawn is loaded after it: vanilla's star door has its tile set
    /// first, then its texture loaded.
    fn loaded_anew(&self, li: usize, i: usize, set: Tile, tiles: &HashMap<i64, usize>) -> bool {
        let mut at: HashMap<i64, i64> = tiles.iter().map(|(&t, &k)| (t, self.tile_at((li, k)).tmem)).collect();
        let mut anew = false;
        for c in &self.cmds[li][i + 1..] {
            match c {
                Cmd::SetTile(t) if t.tile == set.tile => return false,
                Cmd::SetTile(t) => _ = at.insert(t.tile, t.tmem),
                Cmd::LoadBlock { tile, .. } | Cmd::LoadTile(Rect { tile, .. }) => anew |= at.get(tile) == Some(&set.tmem),
                Cmd::Tri(_) | Cmd::Dl { .. } => return anew,
                _ => {}
            }
        }
        false
    }

    /// Whether the next load after command i, before any triangle, loads through tile.
    fn load_tile(&self, li: usize, i: usize, tile: i64) -> bool {
        for c in &self.cmds[li][i + 1..] {
            match c {
                Cmd::LoadBlock { tile: t, .. } | Cmd::LoadTlut { tile: t, .. } | Cmd::LoadTile(Rect { tile: t, .. }) => return *t == tile,
                Cmd::Tri(_) | Cmd::End => return false,
                Cmd::SetTile(s) if s.tile == tile => return false,
                _ => {}
            }
        }
        false
    }

    /// Each palette's colors, from the CI textures read through it; each CI texture's palette.
    fn make_palettes(&mut self) -> Result<(), String> {
        let mut users: IndexMap<String, Vec<String>> = IndexMap::new();
        for (name, t) in self.textures.iter_mut() {
            if t.fmt != 2 {
                continue;
            }
            if t.palettes.len() != 1 {
                return Err(format!("{name} is read through {} palettes", t.palettes.len()));
            }
            let (pal, count) = t.palettes[0].clone();
            t.palette = Some(pal.clone());
            users.entry(pal.clone()).or_default().push(name.clone());
            let most = self.palette_count.entry(pal).or_insert(0);
            *most = (*most).max(count);
        }
        for (pal, names) in users {
            let all4 = names.iter().all(|t| BITS[self.textures[t].siz as usize] == 4);
            let n = (if all4 { 16 } else { 256 }).min(self.palette_count[&pal]).max(0) as usize;
            let mut clear: IndexMap<u16, usize> = IndexMap::new();
            for t in &names {
                for p in &self.textures[t].px {
                    if rgba16(p) & 1 == 0 {
                        *clear.entry(rgba16(p)).or_default() += 1;
                    }
                }
            }
            if clear.len() > 1 {
                let most = clear.values().max().unwrap();
                let one = rgba_from16(*clear.iter().find(|(_, k)| *k == most).unwrap().0);
                for t in &names {
                    for p in self.textures[t].px.iter_mut() {
                        if rgba16(p) & 1 == 0 {
                            *p = one;
                        }
                    }
                }
            }
            let mut colors: IndexMap<u16, usize> = IndexMap::new();
            for t in &names {
                for p in &self.textures[t].px {
                    *colors.entry(rgba16(p)).or_default() += 1;
                }
            }
            let values = if colors.len() > n {
                self.issue("palettes quantized (more colors than its TLUT load loads)", format!("{pal}: {} to {n}", colors.len()));
                let mapping = quantize(&colors, n);
                for t in &names {
                    for p in self.textures[t].px.iter_mut() {
                        *p = rgba_from16(mapping[&rgba16(p)]);
                    }
                }
                mapping.values().copied().collect::<BTreeSet<_>>().into_iter().collect()
            } else {
                colors.keys().copied().collect::<BTreeSet<_>>().into_iter().collect()
            };
            self.palette_data.insert(pal, values);
        }
        Ok(())
    }

    /// What a use of tex takes of TMEM: the whole texture for a load block, the rectangle for a load tile.
    fn tmem_bytes(&self, tex: &str, u: &Use) -> i64 {
        match self.at(u.load) {
            Cmd::LoadTile(r) => ((r.lrt - r.ult).div_euclid(4) + 1) * self.tile_at(u.load_tile).line * 8,
            _ => {
                let t = &self.textures[tex];
                (t.w * t.h) as i64 * BITS[t.siz as usize] / 8
            }
        }
    }

    fn group_total(&self, uses: &IndexMap<String, Use>) -> i64 {
        uses.iter().map(|(n, u)| (self.tmem_bytes(n, u) + 7) / 8 * 8).sum()
    }

    /// Textures made 16-bit, then halved, until each group's fit TMEM.
    fn fit_tmem(&mut self) -> Result<(), String> {
        for i in 0..self.textures.len() {
            let blocks = self.textures[i].uses.iter().all(|u| matches!(self.at(u.load), Cmd::LoadBlock { .. }));
            let t = &mut self.textures[i];
            t.was = (t.w, t.h, BITS[t.siz as usize]);
            if t.fmt == 0 && t.siz == 3 && blocks {
                t.siz = 2;
            }
            // one its mod's Lua may put another picture in the place of: room for a 32x32 one, as on a PC any fits
            let t = &self.textures[i];
            let kept = blocks && !t.uses.is_empty() && t.uses.iter().all(|u| self.kept.contains(&self.list_name(u.load.0)));
            let t = &mut self.textures[i];
            while kept && t.fmt == 0 && t.w * t.h * 4 <= 32 * 32 {
                let (w, h) = (t.w * 2, t.h * 2);
                t.px = (0..w * h).map(|k| t.px[k / w / 2 * t.w + k % w / 2]).collect();
                (t.w, t.h) = (w, h);
            }
        }
        if let Some(cap) = self.cap {
            self.cap_textures(cap);
        }
        let mut changed = HashSet::new();
        for g in 0..self.groups.len() {
            let (li, group) = (self.groups[g].0, self.groups[g].1.clone());
            let dl = self.list_name(li);
            let mut uses: IndexMap<String, Use> = IndexMap::new();
            for (tex, u) in &group {
                uses.entry(tex.clone()).or_insert(*u);
            }
            let limit = if uses.keys().any(|n| self.textures[n].fmt == 2) { 2048 } else { 4096 };
            let mut spans: Vec<(i64, i64)> = uses
                .iter()
                .map(|(n, u)| {
                    let at = self.tile_at(u.load_tile).tmem * 8;
                    (at, at + self.tmem_bytes(n, u))
                })
                .collect();
            spans.sort();
            let overlap = spans.windows(2).any(|w| w[0].1 > w[1].0);
            if self.group_total(&uses) <= limit && !overlap {
                continue;
            }
            changed.insert(g);
            let mut tried: HashSet<(String, bool)> = HashSet::new();
            while self.group_total(&uses) > limit {
                let blocks: Vec<String> = uses
                    .iter()
                    .filter(|(n, u)| matches!(self.at(u.load), Cmd::LoadBlock { .. }) && self.textures[*n].w * self.textures[*n].h > 64)
                    .map(|(n, _)| n.clone())
                    .collect();
                if blocks.is_empty() {
                    // rectangles: the largest cut to what it's read of, or made IA 8-bit
                    let mut rects: Vec<String> = uses.iter().filter(|(_, u)| matches!(self.at(u.load), Cmd::LoadTile(_))).map(|(n, _)| n.clone()).collect();
                    rects.sort_by_key(|n| (-self.tmem_bytes(n, &uses[n]), n.clone()));
                    let mut done = false;
                    for step in rects.iter().flat_map(|n| [(n.clone(), true), (n.clone(), false)]) {
                        if !tried.insert(step.clone()) {
                            continue;
                        }
                        if if step.1 { self.crop(&step.0, &dl)? } else { self.ia8(&step.0, li) } {
                            done = true;
                            break;
                        }
                    }
                    if done {
                        continue;
                    }
                    // none: the largest halved (where dynos_to_c.py leaves them as they are, drawn wrong)
                    if let Some(n) = rects.iter().find(|n| self.textures[*n].w * self.textures[*n].h > 1) {
                        self.halve_rect(n);
                        continue;
                    }
                    let names: Vec<&str> = uses.keys().map(|s| s.as_str()).collect();
                    let what = format!("{} in {dl}: {} bytes", names.join(", "), self.group_total(&uses));
                    self.issue("textures that don't fit TMEM (loaded as rectangles, left as they are)", what);
                    break;
                }
                let n = blocks.iter().max_by_key(|n| (self.tmem_bytes(n, &uses[*n]), (*n).clone())).unwrap();
                let t = &mut self.textures[n];
                let along_w = t.w >= t.h;
                if (if along_w { t.w } else { t.h }) % 2 != 0 {
                    return Err(format!("{n}: a {}x{} texture, halved", t.w, t.h));
                }
                (t.w, t.h, t.px) = halve(t.w, t.h, &t.px, along_w, t.fmt != 2);
            }
        }
        let mut smaller = vec![];
        for (n, t) in &self.textures {
            if (t.w, t.h, BITS[t.siz as usize]) != t.was && t.w <= t.was.0 {
                let (ow, oh, ob) = t.was;
                smaller.push(format!("{n} {ow}x{oh} {ob}-bit to {}x{} {}-bit", t.w, t.h, BITS[t.siz as usize]));
            }
        }
        for what in smaller {
            self.issue("textures made smaller to fit TMEM", what);
        }
        // A changed group's textures one after another from TMEM's start; every load and tile of a texture made
        // smaller as it is now.
        for g in 0..self.groups.len() {
            let group = self.groups[g].1.clone();
            let (mut place, mut at): (HashMap<String, i64>, i64) = (HashMap::new(), 0);
            for (tex, u) in &group {
                if !place.contains_key(tex) {
                    place.insert(tex.clone(), at);
                    at += (self.tmem_bytes(tex, u) + 7) / 8;
                }
            }
            for (tex, u) in &group {
                self.refit(tex, u, changed.contains(&g).then(|| place[tex]))?;
            }
        }
        Ok(())
    }

    /// Each texture made smaller, as for TMEM, until its bytes are at most cap (one loaded in blocks halved as
    /// fit_tmem halves them, refit after; one loaded as rectangles as halve_rect halves it; one loaded both ways, or
    /// in blocks with an odd side, left): what makes a character's block small enough for the console's character
    /// memory when it otherwise isn't.
    fn cap_textures(&mut self, cap: usize) {
        for i in 0..self.textures.len() {
            loop {
                let t = &self.textures[i];
                if t.w * t.h * BITS[t.siz as usize] as usize / 8 <= cap || t.w * t.h <= 1 {
                    break;
                }
                let blocks = t.uses.iter().all(|u| matches!(self.at(u.load), Cmd::LoadBlock { .. }));
                let rects = t.uses.iter().all(|u| matches!(self.at(u.load), Cmd::LoadTile(_)));
                if rects {
                    let name = self.textures.get_index(i).unwrap().0.clone();
                    self.halve_rect(&name);
                } else if blocks && (if t.w >= t.h { t.w } else { t.h }) % 2 == 0 {
                    let t = &mut self.textures[i];
                    (t.w, t.h, t.px) = halve(t.w, t.h, &t.px, t.w >= t.h, t.fmt != 2);
                    t.halved = true;
                } else {
                    break;
                }
            }
        }
    }

    /// Texture n, loaded as a rectangle, halved along its longer side: each load of it loads half the rectangle, each
    /// tile reading it a TMEM line as long as its row and its coordinates shifted one more on that side (its mask one
    /// less), each tile size half as big, so the vertices' coordinates read the same parts of it.
    fn halve_rect(&mut self, n: &str) {
        let t = &self.textures[n];
        let along_w = if t.w == 1 { false } else if t.h == 1 { true } else { t.w >= t.h };
        let (w, h, px) = halve(t.w, t.h, &t.px, along_w, t.fmt != 2);
        let (uses, bits) = (t.uses.clone(), BITS[t.siz as usize]);
        let t = &mut self.textures[n];
        (t.w, t.h, t.px, t.rect, t.halved) = (w, h, px, true, true);
        let mut done = HashSet::new();
        for u in uses {
            if done.insert(u.load)
                && let Cmd::LoadTile(r) = self.at_mut(u.load)
            {
                if along_w { halve_span(&mut r.uls, &mut r.lrs) } else { halve_span(&mut r.ult, &mut r.lrt) }
            }
            let width = match self.at(u.load) {
                Cmd::LoadTile(r) => (r.lrs - r.uls) / 4 + 1,
                _ => w as i64,
            };
            let line = (width * bits + 63) / 64;
            self.tile_mut(u.load_tile).line = line;
            let tile = self.tile_mut(u.tile);
            tile.line = line;
            if done.insert(u.tile) {
                let (mask, shift) = if along_w { (&mut tile.masks, &mut tile.shifts) } else { (&mut tile.maskt, &mut tile.shiftt) };
                *mask = (*mask - 1).max(0);
                *shift = shift_up(*shift, 1);
            }
            if let Some(size) = u.size
                && done.insert(size)
                && let Cmd::TileSize(r) = self.at_mut(size)
            {
                if along_w { halve_span(&mut r.uls, &mut r.lrs) } else { halve_span(&mut r.ult, &mut r.lrt) }
            }
        }
    }

    /// The texels the triangles drawn with material dl read, (s0, s1, t0, t1) in its texture's tile's coordinates.
    fn material_texels(&self, dl: &str) -> Result<Option<[f64; 4]>, String> {
        let scale = self.cmds[dl].iter().find_map(|c| if let Cmd::Texture { s, t, .. } = c { Some((*s, *t)) } else { None });
        if scale != Some((0xFFFF, 0xFFFF)) {
            return Ok(None);
        }
        let mut st = vec![];
        for cmds in self.cmds.values() {
            let calls: Vec<&str> = cmds
                .iter()
                .filter_map(|c| match c {
                    Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(n, _))), .. } => Some(n.as_str()),
                    _ => None,
                })
                .collect();
            for (i, name) in calls.iter().enumerate() {
                if *name != dl {
                    continue;
                }
                for tri in &calls[i + 1..] {
                    let Some(tc) = self.cmds.get(*tri) else { break };
                    if !tc.iter().any(|c| matches!(c, Cmd::Tri(_))) {
                        break;
                    }
                    let mut slots: HashMap<i64, &Vertex> = HashMap::new();
                    for c in tc {
                        match c {
                            Cmd::Vtx { ptr, n, v0 } => {
                                let (a, i) = vtx_at(ptr).ok_or_else(|| format!("{tri}: a vertex load of no vertex array"))?;
                                for k in 0..*n {
                                    slots.insert(v0 + k, self.vertex(&a, i + k)?);
                                }
                            }
                            Cmd::Tri(ts) => {
                                for v in ts.iter().flatten() {
                                    let Some(x) = slots.get(v) else { return Ok(None) };
                                    st.push((f64::from(x.st[0]) / 32.0, f64::from(x.st[1]) / 32.0));
                                }
                            }
                            _ => {}
                        }
                    }
                }
            }
        }
        if st.is_empty() {
            return Ok(None);
        }
        let s = st.iter().map(|p| p.0);
        let t = st.iter().map(|p| p.1);
        Ok(Some([s.clone().fold(f64::INFINITY, f64::min), s.fold(f64::NEG_INFINITY, f64::max), t.clone().fold(f64::INFINITY, f64::min), t.fold(f64::NEG_INFINITY, f64::max)]))
    }

    /// Texture n, loaded as a rectangle by material dl alone, cut to the texels its triangles read and the next.
    fn crop(&mut self, n: &str, dl: &str) -> Result<bool, String> {
        let t = &self.textures[n];
        if t.fmt == 2 || t.halved || t.uses.iter().map(|u| u.load).collect::<HashSet<_>>().len() != 1 {
            return Ok(false);
        }
        let Some(texels) = self.material_texels(dl)? else { return Ok(false) };
        let t = &self.textures[n];
        if t.uses.iter().any(|u| {
            let tile = self.tile_at(u.tile);
            tile.shifts != 0 || tile.shiftt != 0 || u.size.is_none()
        }) {
            return Ok(false);
        }
        let first = |u: &Use| match self.at(u.size.unwrap()) {
            Cmd::TileSize(r) => (r.uls, r.ult),
            _ => unreachable!(),
        };
        let (uls, ult) = first(&t.uses[0]);
        if t.uses.iter().any(|u| first(u) != (uls, ult)) {
            return Ok(false);
        }
        let origin = (uls as f64 / 4.0, ult as f64 / 4.0);
        let (s0, s1, t0, t1) = (texels[0] - origin.0, texels[1] - origin.0, texels[2] - origin.1, texels[3] - origin.1);
        if s0 < 0.0 || t0 < 0.0 || s1 > t.w as f64 - 2.0 || t1 > t.h as f64 - 2.0 {
            return Ok(false);
        }
        let (x0, y0) = (s0 as usize, t0 as usize);
        let (w, h) = (s1 as usize + 2 - x0, t1 as usize + 2 - y0);
        if (w, h) == (t.w, t.h) {
            return Ok(false);
        }
        let px = (0..h).flat_map(|y| (0..w).map(move |x| (y, x))).map(|(y, x)| t.px[(y0 + y) * t.w + x0 + x]).collect();
        let (load, load_tile, uses, siz) = (t.uses[0].load, t.uses[0].load_tile, t.uses.clone(), t.siz);
        let t = &mut self.textures[n];
        (t.px, t.w, t.h, t.rect) = (px, w, h, true);
        let (w, h, x0, y0) = (w as i64, h as i64, x0 as i64, y0 as i64);
        match self.at_mut(load) {
            Cmd::LoadTile(r) => (r.uls, r.ult, r.lrs, r.lrt) = (0, 0, (w - 1) << 2, (h - 1) << 2),
            Cmd::LoadBlock { uls, ult, lrs, .. } => (*uls, *ult, *lrs) = (0, 0, (w - 1) << 2),
            _ => unreachable!(),
        }
        let line = (w * BITS[siz as usize] + 63) / 64;
        self.tile_mut(load_tile).line = line;
        // the cut's texels where they were, read without a mask (none wraps)
        for u in uses {
            let tile = self.tile_mut(u.tile);
            (tile.line, tile.masks, tile.maskt) = (line, 0, 0);
            if let Cmd::TileSize(r) = self.at_mut(u.size.unwrap()) {
                let (uls, ult) = (r.uls, r.ult);
                (r.uls, r.ult, r.lrs, r.lrt) = (uls + (x0 << 2), ult + (y0 << 2), uls + ((x0 + w - 1) << 2), ult + ((y0 + h - 1) << 2));
            }
        }
        Ok(true)
    }

    /// Texture n, loaded as a rectangle, grey, made IA 8-bit.
    fn ia8(&mut self, n: &str, li: usize) -> bool {
        let t = &mut self.textures[n];
        if t.fmt != 0 || BITS[t.siz as usize] != 16 || t.px.iter().any(|p| p[0] != p[1] || p[1] != p[2]) {
            return false;
        }
        (t.fmt, t.siz, t.rect) = (3, 1, true);
        let line = (t.w as i64 * 8 + 63) / 64;
        let uses = t.uses.clone();
        for c in self.cmds[li].iter_mut() {
            if let Cmd::Timg { fmt, siz, tex: Some(tex), .. } = c
                && tex == n
            {
                (*fmt, *siz) = (3, 1);
            }
        }
        for u in uses {
            for r in [u.load_tile, u.tile] {
                let tile = self.tile_mut(r);
                (tile.fmt, tile.siz, tile.line) = (3, 1, line);
            }
        }
        true
    }

    /// A use of tex: its load, load tile, render tile and tile size made to fit its format and size now.
    fn refit(&mut self, tex: &str, u: &Use, tmem: Option<i64>) -> Result<(), String> {
        let t = &self.textures[tex];
        let (w, h, siz, (ow, oh, ob), rect) = (t.w, t.h, t.siz, t.was, t.rect);
        let b = BITS[siz as usize];
        if let Some(tmem) = tmem {
            self.tile_mut(u.load_tile).tmem = tmem;
            self.tile_mut(u.tile).tmem = tmem;
        }
        if (w, h, b) == (ow, oh, ob) || rect {
            return Ok(());
        }
        if !matches!(self.at(u.load), Cmd::LoadBlock { .. }) {
            return Err(format!("{tex}: a texture loaded as a rectangle can't be made smaller"));
        }
        if !self.textures[tex].refit.insert(u.tile) {
            return Ok(());
        }
        let load_bits = if b == 32 { 32 } else { 16 };
        let texels = (w * h) as i64 * b / load_bits;
        let words = (w as i64 * b / 64).max(1);
        if let Cmd::LoadBlock { lrs, dxt, .. } = self.at_mut(u.load) {
            *lrs = texels - 1;
            *dxt = ((1 << 11) + words - 1) / words;
        }
        if b < 32 {
            self.tile_mut(u.load_tile).siz = 2;
        }
        let tile = self.tile_mut(u.tile);
        tile.siz = siz;
        tile.line = if b < 32 { (w as i64 * b / 8 + 7) / 8 } else { (w as i64 * 2 + 7) / 8 };
        for (along_w, done) in [(true, ow / w), (false, oh / h)] {
            if done == 0 {
                let steps = i64::from((if along_w { w / ow } else { h / oh }).ilog2());
                let tile = self.tile_mut(u.tile);
                let (mask, shift) = if along_w { (&mut tile.masks, &mut tile.shifts) } else { (&mut tile.maskt, &mut tile.shiftt) };
                *mask += if *mask == 0 { 0 } else { steps };
                *shift = shift_down(*shift, steps);
                if let Some(size) = u.size
                    && let Cmd::TileSize(r) = self.at_mut(size)
                {
                    let (lr, ul) = if along_w { (&mut r.lrs, r.uls) } else { (&mut r.lrt, r.ult) };
                    *lr = ((*lr - ul + 4) << steps) + ul - 4;
                }
                continue;
            }
            let steps = i64::from(done.ilog2());
            if steps == 0 {
                continue;
            }
            let tile = self.tile_mut(u.tile);
            let (mask, shift) = if along_w { (&mut tile.masks, &mut tile.shifts) } else { (&mut tile.maskt, &mut tile.shiftt) };
            *mask = (*mask - steps).max(0);
            *shift = shift_up(*shift, steps);
            if let Some(size) = u.size
                && let Cmd::TileSize(r) = self.at_mut(size)
            {
                let (lr, ul) = if along_w { (&mut r.lrs, r.uls) } else { (&mut r.lrt, r.ult) };
                *lr = ((*lr - ul + 4) >> steps) + ul - 4;
            }
        }
        Ok(())
    }

    /// The geo layouts a branch goes to.
    fn branched(&self) -> Result<HashSet<String>, String> {
        let mut out = HashSet::new();
        for words in self.geos.values() {
            let mut i = 0;
            while i < words.len() {
                if matches!(words[i].0 & 255, 0x00 | 0x02)
                    && let Some((_, Some(Ptr::To(n, _)))) = words.get(i + 1)
                {
                    out.insert(n.clone());
                }
                i += geo_length(words, i)?;
            }
        }
        Ok(out)
    }

    /// The geo layouts no branch goes to: those the game draws.
    fn roots(&self) -> Result<Vec<String>, String> {
        let branched = self.branched()?;
        Ok(self.geos.keys().filter(|n| !branched.contains(*n)).cloned().collect())
    }

    /// The tree of nodes geo layout root makes (in nodes; its root node returned).
    fn geo_tree(&self, root: &str, nodes: &mut Vec<Node>) -> Result<usize, String> {
        nodes.push(Node { op: 0xFF, layer: 0, dl: None, children: vec![] });
        let top = nodes.len() - 1;
        self.geo_run(root, nodes, &mut vec![top], 0)?;
        Ok(top)
    }

    fn geo_run(&self, name: &str, nodes: &mut Vec<Node>, stack: &mut Vec<usize>, depth: usize) -> Result<(), String> {
        if depth > DEEPEST {
            return Err(format!("{name}: geo layouts branching to one another in a loop"));
        }
        let words = &self.geos[name];
        let mut i = 0;
        while i < words.len() {
            let n = geo_length(words, i)?;
            let (op, b) = (words[i].0 & 255, (words[i].0 >> 8) & 255);
            let current = || stack.last().copied().ok_or_else(|| format!("{name}: a node closed that wasn't opened"));
            match op {
                0x04 => {
                    // (with no node before it, what's in it is the one's that it's in: src/engine/geo_layout.c's list of them)
                    let now = current()?;
                    stack.push(nodes[now].children.last().copied().unwrap_or(now));
                }
                0x05 => {
                    stack.pop();
                }
                0x01 | 0x03 => return Ok(()),
                0x00 | 0x02 => {
                    let target = match words.get(i + 1) {
                        Some((_, Some(Ptr::To(t, _)))) if self.geos.contains_key(t) => t,
                        _ => return Err(format!("{name}: a branch to something that isn't a geo layout")),
                    };
                    self.geo_run(target, nodes, stack, depth + 1)?;
                    if op == 0x02 && b == 0 {
                        return Ok(());
                    }
                }
                _ => {
                    let dl = geo_dl_word(op, b).and_then(|k| match words.get(i + k) {
                        Some((_, Some(Ptr::To(d, _)))) => Some(d.clone()),
                        _ => None,
                    });
                    let current = current()?;
                    nodes.push(Node { op, layer: i64::from(b & 15), dl, children: vec![] });
                    let k = nodes.len() - 1;
                    nodes[current].children.push(k);
                }
            }
            i += n;
        }
        Ok(())
    }

    /// Which display lists leave vertices that a skinned one draws with (keep: a parent, and the highest slot a
    /// child of it reads), and each list's slots read before it loads them (inherited).
    fn vertex_chains(&mut self) -> Result<(), String> {
        for (dl, cmds) in &self.cmds {
            let (mut loaded, mut before) = (HashSet::new(), BTreeSet::new());
            for c in cmds {
                match c {
                    Cmd::Vtx { n, v0, .. } => loaded.extend(*v0..v0 + n),
                    Cmd::Tri(ts) => before.extend(ts.iter().flatten().filter(|v| !loaded.contains(*v))),
                    _ => {}
                }
            }
            self.inherited.insert(dl.clone(), before);
        }
        if self.inherited.values().all(|s| s.is_empty()) {
            return Ok(());
        }
        let (mut nodes, mut keep) = (vec![], HashMap::new());
        for root in self.roots()? {
            let top = self.geo_tree(&root, &mut nodes)?;
            let children = nodes[top].children.clone();
            self.chain_walk(&nodes, &children, State::new(), &mut keep)?;
        }
        self.keep = keep;
        Ok(())
    }

    /// The display lists that load or draw vertices, in the order dl runs them.
    fn units(&self, dl: &str, out: &mut Vec<String>, depth: usize) -> Result<(), String> {
        if depth > DEEPEST {
            return Err(format!("{dl}: display lists calling one another in a loop"));
        }
        let cmds = self.cmds.get(dl).map_or(&[][..], |c| &c[..]);
        if cmds.iter().any(|c| matches!(c, Cmd::Vtx { .. } | Cmd::Tri(_))) {
            out.push(dl.to_string());
        }
        for c in cmds {
            if let Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, _))), branch, .. } = c
                && self.cmds.contains_key(t)
            {
                self.units(t, out, depth + 1)?;
                if *branch {
                    break;
                }
            }
        }
        Ok(())
    }

    fn chain_walk(&self, nodes: &[Node], list: &[usize], mut state: State, keep: &mut HashMap<String, i64>) -> Result<State, String> {
        for &k in list {
            let node = &nodes[k];
            if let Some(dl) = &node.dl
                && self.cmds.contains_key(dl)
            {
                let mut units = vec![];
                self.units(dl, &mut units, 0)?;
                for u in units {
                    if let Some(parents) = state.get(&node.layer)
                        && let Some(&most) = self.inherited[&u].iter().max()
                    {
                        for p in parents {
                            let e = keep.entry(p.clone()).or_insert(-1);
                            *e = (*e).max(most);
                        }
                    }
                    if self.cmds[&u].iter().any(|c| matches!(c, Cmd::Vtx { .. })) {
                        state.insert(node.layer, BTreeSet::from([u]));
                    }
                }
            }
            if geo_switch(node.op) {
                let mut ends = vec![];
                for &child in &node.children {
                    ends.push(self.chain_walk(nodes, &[child], state.clone(), keep)?);
                }
                if !ends.is_empty() {
                    let mut union = State::new();
                    for e in ends {
                        for (layer, lists) in e {
                            union.entry(layer).or_default().extend(lists);
                        }
                    }
                    state = union;
                }
            } else {
                state = self.chain_walk(nodes, &node.children, state, keep)?;
            }
        }
        Ok(state)
    }

    /// List li's triangles drawn in batches of vertices that fit the RSP's buffer (size), after the slots a
    /// skinned list reads from its parent (pinned); a parent's last vertices (to slot keep) loaded again at its end.
    fn batch_vertices(&self, li: usize, size: i64, keep: Option<i64>, pinned: &BTreeSet<i64>) -> Result<Vec<Cmd>, String> {
        let (dl, cmds) = self.cmds.get_index(li).unwrap();
        let most = cmds.iter().filter_map(|c| if let Cmd::Vtx { n, v0, .. } = c { Some(v0 + n) } else { None }).max().unwrap_or(0);
        if most <= size {
            return Ok(cmds.clone());
        }
        let base = pinned.iter().max().map_or(0, |m| m + 1);
        if size - base < 3 {
            return Err(format!("{dl}: its parent's vertices (slots 0-{}) leave no room in a {size}-vertex buffer", base - 1));
        }
        let mut out = vec![];
        let mut slots: HashMap<i64, (Slot, i64)> = pinned.iter().map(|&v| (v, (Slot::Pinned(v), 0))).collect();
        let mut tris: Vec<[Slot; 3]> = vec![];
        let mut epoch = 0;
        let mut last: HashMap<i64, (String, i64)> = HashMap::new();
        for c in cmds {
            match c {
                Cmd::Vtx { ptr, n, v0 } => {
                    let (a, i) = vtx_at(ptr).ok_or_else(|| format!("{dl}: a vertex load of no vertex array"))?;
                    for k in 0..*n {
                        slots.insert(v0 + k, (Slot::At(a.clone(), i + k), epoch));
                        last.insert(v0 + k, (a.clone(), i + k));
                    }
                }
                Cmd::Tri(ts) => {
                    for t in ts {
                        let mut tri = vec![];
                        for v in t {
                            let (s, e) = slots.get(v).ok_or_else(|| format!("{dl}: a triangle of slot {v}, which nothing loads"))?;
                            if matches!(s, Slot::At(..)) && *e != epoch {
                                return Err(format!("{dl}: a triangle whose vertices were loaded before another command"));
                            }
                            tri.push(s.clone());
                        }
                        tris.push(tri.try_into().unwrap());
                    }
                }
                Cmd::End if keep.is_some() => {
                    if !tris.is_empty() {
                        flush(&mut tris, &mut out, base, size);
                    }
                    let mut runs: Vec<(String, i64, i64, i64)> = vec![];
                    for v in 0..=keep.unwrap() {
                        let Some((a, i)) = last.get(&v) else { continue };
                        match runs.last_mut() {
                            Some(r) if r.0 == *a && r.1 + r.2 == *i && r.3 + r.2 == v => r.2 += 1,
                            _ => runs.push((a.clone(), *i, 1, v)),
                        }
                    }
                    out.extend(runs.into_iter().map(|(a, i, k, at)| Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(a, i as u32))), n: k, v0: at }));
                    out.push(c.clone());
                }
                _ => {
                    if !tris.is_empty() {
                        flush(&mut tris, &mut out, base, size);
                    }
                    epoch += 1;
                    out.push(c.clone());
                }
            }
        }
        if !tris.is_empty() {
            flush(&mut tris, &mut out, base, size);
        }
        if drawn(cmds, pinned, keep)? != drawn(&out, pinned, keep)? {
            return Err(format!("{dl}: its batches draw other triangles than it did (a bug here)"));
        }
        Ok(out)
    }

    /// fast64's one-cycle combines that read a second texture, made two-cycle; the layer's render mode set again
    /// after the triangles drawn with them.
    fn two_cycles(&mut self) {
        let texel1 = |lerp: &[&str; 16]| lerp[..8].iter().any(|a| *a == "TEXEL1" || *a == "TEXEL1_ALPHA");
        let (mut two, mut issues) = (HashSet::new(), vec![]);
        for (name, cmds) in self.cmds.iter_mut() {
            let (mut cycles2, mut out) = (false, vec![]);
            for mut c in std::mem::take(cmds) {
                match &mut c {
                    Cmd::OtherMode { high: true, shift: 20, n: 2, data } => {
                        cycles2 = *data == 0x100000;
                        if cycles2 {
                            two.insert(name.clone());
                        }
                    }
                    Cmd::Combine(lerp) if !cycles2 && texel1(lerp) => {
                        out.push(Cmd::OtherMode { high: true, shift: 20, n: 2, data: 0x100000 });
                        lerp[8..].copy_from_slice(&PASS);
                        cycles2 = true;
                        two.insert(name.clone());
                        issues.push(name.clone());
                    }
                    _ => {}
                }
                out.push(c);
            }
            *cmds = out;
        }
        for name in issues {
            self.issue("one-cycle combines with two textures, drawn in two cycles", name);
        }
        for (name, cmds) in self.cmds.iter_mut() {
            let triangles = cmds.iter().any(|c| matches!(c, Cmd::Tri(_)));
            let (mut out, mut after) = (vec![], false);
            for c in std::mem::take(cmds) {
                if matches!(c, Cmd::End) && (after || (two.contains(name) && triangles)) {
                    out.push(Cmd::LayerMode);
                    after = false;
                }
                let call = if let Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, _))), .. } = &c { Some(t.clone()) } else { None };
                out.push(c);
                if let Some(t) = call {
                    if two.contains(&t) {
                        after = true;
                    } else if after {
                        out.push(Cmd::LayerMode);
                        after = false;
                    }
                }
            }
            *cmds = out;
        }
    }

    /// The mode that list's triangles need, or those of lists it calls, if it's another by then (the first of them); `reads` as it is after it.
    fn wanted(&self, list: &str, reads: &mut Reads) -> Option<u32> {
        let mut wanted = None;
        for c in self.cmds.get(list).into_iter().flatten() {
            let now = match called(c) {
                Some(t) => self.wanted(t, reads),
                None if matches!(c, Cmd::Tri(_)) => reads.wanted(),
                None => {
                    reads.set(c);
                    None
                }
            };
            wanted = wanted.or(now);
        }
        wanted
    }

    /// A PC reads a CI texture through its palette whatever mode the lists have set (src/pc/gfx/gfx_pc.c never looks), so nobody sees there that
    /// some of fast64's undo a material before its triangles come (Mega Man X's face as he blinks, black here): the mode those need is set
    /// for them, and then as the list has it again.
    fn palettes(&mut self) -> Result<(), String> {
        for name in self.dl_order()? {
            if self.kept.contains(&name) {
                continue;
            }
            let (mut reads, mut out, mut put) = (Reads::default(), vec![], None);
            let set = |data| [Cmd::PipeSync, Cmd::OtherMode { high: true, shift: 14, n: 2, data }];
            for c in self.cmds[&name].clone() {
                let before = reads.mode;
                let wanted = match called(&c) {
                    Some(t) => self.wanted(t, &mut reads),
                    None if matches!(c, Cmd::Tri(_)) => reads.wanted(),
                    None => {
                        reads.set(&c);
                        None
                    }
                };
                if put.is_some() && wanted.is_none() && !matches!(c, Cmd::Vtx { .. }) {
                    out.extend(before.into_iter().flat_map(set));
                    put = None;
                }
                if wanted.is_some() && put != wanted {
                    out.extend(wanted.into_iter().flat_map(set));
                    put = wanted;
                }
                out.push(c);
            }
            self.cmds[&name] = out;
        }
        Ok(())
    }

    /// The triangles list dl draws, by their vertices' places (those whose slots it loads), in cache.
    fn triangles(&self, dl: &str, cache: &mut HashMap<String, Vec<[[i64; 3]; 3]>>) -> Result<(), String> {
        if !cache.contains_key(dl) {
            let (mut slots, mut out) = (HashMap::new(), vec![]);
            for c in &self.cmds[dl] {
                match c {
                    Cmd::Vtx { ptr, n, v0 } => {
                        let (a, i) = vtx_at(ptr).ok_or_else(|| format!("{dl}: a vertex load of no vertex array"))?;
                        for k in 0..*n {
                            slots.insert(v0 + k, self.vertex(&a, i + k)?.pos);
                        }
                    }
                    Cmd::Tri(ts) => {
                        for t in ts {
                            if t.iter().all(|v| slots.contains_key(v)) {
                                out.push(t.map(|v| slots[&v]));
                            }
                        }
                    }
                    _ => {}
                }
            }
            cache.insert(dl.to_string(), out);
        }
        Ok(())
    }

    /// The triangle lists mesh calls, in order, with its call's place.
    fn calls(&self, mesh: &str, cache: &mut HashMap<String, Vec<[[i64; 3]; 3]>>) -> Result<Vec<(usize, String)>, String> {
        let mut out = vec![];
        for (i, c) in self.cmds[mesh].iter().enumerate() {
            if let Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, _))), .. } = c
                && self.cmds.contains_key(t)
            {
                self.triangles(t, cache)?;
                if !cache[t].is_empty() {
                    out.push((i, t.clone()));
                }
            }
        }
        Ok(out)
    }

    fn decal_walk(&self, nodes: &[Node], list: &[usize], bone: Option<usize>, cases: &[(usize, usize)], drawn: &mut Vec<Drawn>) {
        for &k in list {
            let node = &nodes[k];
            let here = if geo_transform(node.op) { Some(k) } else { bone };
            if let Some(dl) = &node.dl
                && self.cmds.contains_key(dl)
            {
                let layer = if node.layer < 8 { node.layer } else { 9 };
                drawn.push(Drawn { bone: here, layer, order: drawn.len(), cases: cases.to_vec(), mesh: dl.clone() });
            }
            if geo_switch(node.op) {
                for (i, &child) in node.children.iter().enumerate() {
                    let mut c: Vec<(usize, usize)> = cases.iter().filter(|(s, _)| *s != k).copied().collect();
                    c.push((k, i));
                    self.decal_walk(nodes, &[child], here, &c, drawn);
                }
            } else {
                self.decal_walk(nodes, &node.children, here, cases, drawn);
            }
        }
    }

    /// Triangles drawn on others, drawn in decal mode, and the layer's render mode set again after them.
    fn decals(&mut self) -> Result<(), String> {
        let (mut nodes, mut drawn) = (vec![], vec![]);
        for root in self.roots()? {
            let top = self.geo_tree(&root, &mut nodes)?;
            let children = nodes[top].children.clone();
            self.decal_walk(&nodes, &children, None, &[], &mut drawn);
        }
        let mut cache = HashMap::new();
        let mut on: IndexMap<(String, usize), usize> = IndexMap::new();
        let mut uses: HashMap<(String, usize), usize> = HashMap::new();
        for d in &drawn {
            for (pos, top) in self.calls(&d.mesh, &mut cache)? {
                *uses.entry((d.mesh.clone(), pos)).or_default() += 1;
                for d2 in &drawn {
                    if d2.bone != d.bone || d.cases.iter().any(|&(s, k)| d2.cases.iter().find(|c| c.0 == s).map_or(k, |c| c.1) != k) {
                        continue;
                    }
                    let mut found = false;
                    for (pos2, base) in self.calls(&d2.mesh, &mut cache)? {
                        // (calls has each one's triangles in cache)
                        if (d2.layer, d2.order, pos2) < (d.layer, d.order, pos)
                            && base != top
                            && !same_triangles(&cache[&top], &cache[&base])
                            && lies_on(&cache[&top], &cache[&base])
                        {
                            found = true;
                            self.decal_lists.extend([top.clone(), base]);
                            break;
                        }
                    }
                    if found {
                        *on.entry((d.mesh.clone(), pos)).or_default() += 1;
                        break;
                    }
                }
            }
        }
        let mut found: IndexMap<String, HashSet<usize>> = IndexMap::new();
        for ((mesh, pos), n) in on {
            if n == uses[&(mesh.clone(), pos)] {
                found.entry(mesh).or_default().insert(pos);
            }
        }
        let mut issues = vec![];
        for (mesh, places) in found {
            let mut out = vec![];
            for (i, c) in std::mem::take(&mut self.cmds[&mesh]).into_iter().enumerate() {
                let here = places.contains(&i);
                if here {
                    out.push(Cmd::OtherMode { high: false, shift: 10, n: 2, data: 0xC00 }); // ZMODE_DEC
                    if let Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, _))), .. } = &c {
                        issues.push(t.clone());
                    }
                }
                out.push(c);
                if here {
                    out.push(Cmd::LayerMode);
                }
            }
            self.cmds[&mesh] = out;
        }
        for name in issues {
            self.issue("triangles drawn on others, in decal mode", name);
        }
        Ok(())
    }

    /// The triangles between a list's other commands, each run of them a list of its own that it calls, as fast64 has those of a
    /// texture. A ROM hack's level is one list, its textures' loads and thousands of triangles in turn, which pieces would leave
    /// as it is. Not a run that shares its loads' vertices with another, whose lights or colors may be others.
    fn runs(&mut self) {
        for name in self.cmds.keys().cloned().collect::<Vec<_>>() {
            let cmds = &self.cmds[&name];
            let of_triangles = |c: &Cmd| matches!(c, Cmd::Vtx { .. } | Cmd::Tri(_));
            if self.inherited.get(&name).is_some_and(|slots| !slots.is_empty()) || self.keep.contains_key(&name) || cmds.iter().all(|c| of_triangles(c) || matches!(c, Cmd::End)) {
                continue;
            }
            // each command's run, by the place it starts at, and which run loaded each slot's vertex
            let (mut run, mut start) = (vec![None; cmds.len()], None);
            for (i, c) in cmds.iter().enumerate() {
                start = of_triangles(c).then(|| start.unwrap_or(i));
                run[i] = start;
            }
            let (mut loaded, mut shared, mut count): (HashMap<i64, usize>, HashSet<usize>, BTreeMap<usize, usize>) = Default::default();
            for (c, run) in cmds.iter().zip(&run) {
                match (c, run) {
                    (Cmd::Vtx { n, v0, .. }, Some(run)) => loaded.extend((*v0..v0 + n).map(|v| (v, *run))),
                    (Cmd::Tri(ts), Some(run)) => {
                        *count.entry(*run).or_default() += ts.len();
                        for v in ts.iter().flatten() {
                            match loaded.get(v) {
                                Some(by) if by == run => {}
                                Some(by) => shared.extend([*by, *run]),
                                None => _ = shared.insert(*run),
                            }
                        }
                    }
                    _ => {}
                }
            }
            let own: BTreeSet<usize> = count.into_iter().filter(|(run, n)| *n >= FEWEST_IN_PIECES && !shared.contains(run)).map(|(run, _)| run).collect();
            let (mut out, mut lists): (Vec<Cmd>, Vec<(String, Vec<Cmd>)>) = Default::default();
            for (i, c) in std::mem::take(&mut self.cmds[&name]).into_iter().enumerate() {
                if run[i].is_none_or(|run| !own.contains(&run)) {
                    out.push(c);
                    continue;
                }
                if run[i] == Some(i) {
                    let list = format!("{name}_run{}", lists.len());
                    out.push(Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(list.clone(), 0))), raw: 0, branch: false });
                    lists.push((list, vec![]));
                }
                lists.last_mut().unwrap().1.push(c);
            }
            self.cmds[&name] = out;
            for (list, mut cmds) in lists {
                cmds.push(Cmd::End);
                self.inherited.insert(list.clone(), BTreeSet::new());
                self.cmds.insert(list, cmds);
            }
        }
    }

    /// A level's meshes in pieces, each drawn only if the box it's in is on the screen. A level is one mesh, or a few that are
    /// each as long as it is: CO's has 17,000 vertices, 34 ms of the RSP's for each frame, most of them behind the camera or
    /// beside it. So a list of triangles (fast64 has those of a texture together, with no other command) becomes the lists of
    /// those near each other; in the layers drawn through, where which comes first shows, of those that follow each other.
    /// Each some `loads` of the RSP's vertices: 2 are best, its box's test taking as long as a dozen vertices; and 160 bytes.
    pub(super) fn pieces(&mut self, loads: usize) -> Result<(), String> {
        self.runs();
        let mut through: HashMap<String, bool> = HashMap::new();
        let mut nodes = vec![];
        for root in self.roots()? {
            self.geo_tree(&root, &mut nodes)?;
        }
        for node in &nodes {
            let mut units = vec![];
            if let Some(dl) = node.dl.as_ref().filter(|dl| self.cmds.contains_key(*dl)) {
                self.units(dl, &mut units, 0)?;
            }
            units.into_iter().for_each(|u| *through.entry(u).or_default() |= node.layer >= 5);
        }
        let mut arrays = HashSet::new();
        for (name, through) in through.into_iter().collect::<BTreeMap<_, _>>() {
            let cmds = &self.cmds[&name];
            if self.inherited.get(&name).is_some_and(|slots| !slots.is_empty()) || self.keep.contains_key(&name) || cmds.iter().any(|c| !matches!(c, Cmd::Vtx { .. } | Cmd::Tri(_) | Cmd::End)) {
                continue;
            }
            let mut tris = vec![];
            for t in drawn(cmds, &BTreeSet::new(), None).map_err(|e| format!("{name}: {e}"))?.0 {
                let mut tri = vec![];
                for v in &t {
                    let Slot::At(array, i) = v else { unreachable!() };
                    arrays.insert(array.clone());
                    tri.push(self.vertex(array, *i)?.clone());
                }
                tris.push(tri.try_into().unwrap());
            }
            if tris.len() < FEWEST_IN_PIECES {
                continue;
            }
            let mut p = Pieces { name: name.clone(), most: loads * VERTEX_BUFFER as usize, through, vertices: vec![], lists: vec![] };
            let list = p.list(tris.iter().cloned().enumerate().collect());
            let array = p.array();
            for (list, cmds) in p.lists.into_iter().chain([(name.clone(), list)]) {
                self.cmds.insert(list, cmds);
            }
            self.vertices.insert(array, p.vertices);
            let mut after = vec![];
            self.vertices_of(&name, &mut after)?;
            if !through {
                tris.sort();
                after.sort();
            }
            if tris != after {
                return Err(format!("{name}: its pieces draw other triangles than it did (a bug here)"));
            }
        }
        for c in self.cmds.values().flatten() {
            if let Cmd::Vtx { ptr, .. } = c
                && let Some((array, _)) = vtx_at(ptr)
            {
                arrays.remove(&array);
            }
        }
        self.vertices.retain(|name, _| !arrays.contains(name));
        Ok(())
    }

    /// The triangles list `name` and those it calls draw, by their vertices.
    fn vertices_of(&self, name: &str, out: &mut Vec<[Vertex; 3]>) -> Result<(), String> {
        for t in drawn(&self.cmds[name], &BTreeSet::new(), None)?.0 {
            let mut tri = vec![];
            for v in &t {
                let Slot::At(array, i) = v else { unreachable!() };
                tri.push(self.vertex(array, *i)?.clone());
            }
            out.push(tri.try_into().unwrap());
        }
        for c in &self.cmds[name] {
            if let Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, _))), .. } = c {
                self.vertices_of(t, out)?;
            }
        }
        Ok(())
    }

    // --- Writing ---------------------------------------------------------------------------------------------

    /// p as the block has it (dynos_to_c.py's pointer).
    fn resolve(&mut self, p: &Pointer) -> Result<Pointer, String> {
        let Pointer::Read(p) = p else { return Ok(p.clone()) };
        Ok(match p {
            None => Pointer::Word(0),
            Some(Ptr::Func(i)) => {
                let n = self.funcs.len() as i64;
                let k = if *i < 0 { n + i64::from(*i) } else { i64::from(*i) };
                let f = usize::try_from(k).ok().and_then(|k| self.funcs.get(k)).ok_or_else(|| format!("geo function {i}, which coopdx hasn't"))?;
                Pointer::To(Target::Import(f.to_string()))
            }
            Some(Ptr::Lua(name)) => {
                if !self.moves {
                    self.issue("Lua functions (need a C function of the name)", name.clone());
                }
                Pointer::To(Target::Import(name.clone()))
            }
            Some(Ptr::To(name, off)) => {
                let name = self.alias.get(name).unwrap_or(name).clone();
                let sym = |at: u32| Pointer::To(Target::Sym(name.clone(), at));
                if self.lights.contains_key(&name) {
                    sym(if *off == 1 { 0 } else { 16 })
                } else if self.lights_t.contains_key(&name) || self.ambients_t.contains_key(&name) {
                    sym(0)
                } else if self.vertices.contains_key(&name) {
                    sym(off.wrapping_mul(16))
                } else if self.cmds.contains_key(&name) || self.geos.contains_key(&name) || self.texlists.contains_key(&name) {
                    sym(0)
                } else if self.pngs.contains_key(&self.tex_name(&name)) || self.palettes.contains(&name) {
                    Pointer::To(Target::Sym(self.tex_name(&name), 0))
                } else if self.tops.values().any(|t| *t == name) {
                    sym(0)
                } else {
                    return Err(format!("a pointer to {name}, which the files don't have (one of the game's own?)"));
                }
            }
        })
    }

    /// Whether name is one of the files' nodes resolve reads (a level's script also points to the game's own).
    pub(super) fn knows(&self, name: &str) -> bool {
        let name = self.alias.get(name).map(String::as_str).unwrap_or(name);
        self.lights.contains_key(name)
            || self.lights_t.contains_key(name)
            || self.ambients_t.contains_key(name)
            || self.vertices.contains_key(name)
            || self.cmds.contains_key(name)
            || self.geos.contains_key(name)
            || self.texlists.contains_key(name)
            || self.pngs.contains_key(&self.tex_name(name))
            || self.palettes.contains(name)
            || self.tops.values().any(|t| t == name)
    }

    /// A pointer of the files' as write's objects have it (once they're written).
    pub(super) fn resolve_read(&mut self, p: Option<Ptr>) -> Result<Pointer, String> {
        self.resolve(&Pointer::Read(p))
    }

    fn site(&mut self, site: [i64; 6]) -> usize {
        let n = self.color_sites.len();
        *self.color_sites.entry(site).or_insert(n)
    }

    /// List name's commands as its lines would be (dynos_to_c.py's emit_dl): a player part's two light copies as
    /// one, coopdx's player colors as the console's, pointers resolved, what isn't written left out.
    fn lines(&mut self, name: &str) -> Result<Vec<Cmd>, String> {
        let cmds = self.cmds[name].clone();
        let kept = self.kept.contains(name);
        let (mut out, mut prim, mut i) = (vec![], (0, 0, 255), 0);
        while i < cmds.len() {
            let c = &cmds[i];
            if let Cmd::PrimColor { m, l, rgba } = c {
                prim = (*m, *l, i64::from(rgba[3]));
            }
            if let (Cmd::CopyLight { dst: 1, src }, Some(Cmd::CopyLight { dst: 2, src: next })) = (c, cmds.get(i + 1))
                && src.rem_euclid(2) == 1
                && *next == src + 1
                && (3..=17).contains(src)
            {
                out.push(Cmd::CopyLightsPlayerPart((src - 3) / 2));
                out.extend(kept.then_some(Cmd::Noop));
                i += 2;
                continue;
            }
            i += 1;
            out.push(match c.clone() {
                Cmd::Vtx { ptr, n, v0 } => Cmd::Vtx { ptr: self.resolve(&ptr)?, n, v0 },
                // (the console has a player's colors ready for its character's lists alone)
                Cmd::EnvRgb([r, g, b]) if self.lua => Cmd::Color { op: 0xFB, rgba: (r << 24 | g << 16 | b << 8 | 0xFF) as u32 },
                Cmd::PPart { color, part, offset } if self.lua => {
                    self.issue("a player's colors, which an object hasn't on the console (Mario's)", name);
                    let [r, g, b] = MARIO[part.clamp(0, 7) as usize].map(|c| if offset == 0 { c } else { c / 2 });
                    match color {
                        0 => Cmd::PrimColor { m: prim.0, l: prim.1, rgba: [r, g, b, prim.2 as u8] },
                        _ => Cmd::Color { op: 0xFB, rgba: u32::from_be_bytes([r, g, b, 0xFF]) },
                    }
                }
                Cmd::EnvRgb([r, g, b]) => Cmd::PlayerColor(self.site([SITE_ENV_RGB, 0, 0, 0, r << 16 | g << 8 | b, 0])),
                Cmd::PPart { color, part, offset } => {
                    let (m, l, alpha) = if color == 0 { prim } else { (0, 0, 0) };
                    let kind = if color == 0 { SITE_PRIM_PART } else { SITE_ENV_PART };
                    Cmd::PlayerColor(self.site([kind, part, offset, alpha, 0, m << 8 | l]))
                }
                Cmd::Geometry { clear: 0, set: 0 } | Cmd::Dropped if kept => Cmd::Noop,
                Cmd::Geometry { clear: 0, set: 0 } => continue,
                Cmd::Geometry { clear, set } => {
                    let known = COOPDX_TO_F3DEX3.iter().fold(GEOMETRY, |k, &(coopdx, _)| k | coopdx);
                    for bit in [clear, set] {
                        if bit & COOPDX_ONLY != 0 {
                            self.issue("coopdx's geometry modes F3DEX3 hasn't (left out)", format!("0x{:X}", bit & COOPDX_ONLY));
                        }
                        if bit & !known & !COOPDX_ONLY != 0 {
                            self.issue("unknown geometry mode bits", format!("0x{:X}", bit & !known & !COOPDX_ONLY));
                        }
                    }
                    Cmd::Geometry { clear: f3dex3_geometry(clear), set: f3dex3_geometry(set) }
                }
                Cmd::Light { ptr, n } => Cmd::Light { ptr: self.resolve(&ptr)?, n },
                Cmd::Dl { ptr, raw, branch } => {
                    let ptr = if matches!(ptr, Pointer::Read(None)) { Pointer::Word(raw) } else { self.resolve(&ptr)? };
                    Cmd::Dl { ptr, raw: 0, branch }
                }
                Cmd::SetTile(t) => Cmd::SetTile(Tile { load: false, ..t }),
                Cmd::Timg { fmt, mut siz, mut width, ptr, tex, .. } => {
                    let t = tex.as_ref().and_then(|t| self.textures.get(t));
                    if let Some(t) = t {
                        if BITS[t.siz as usize] == 16 && t.was.2 == 32 && siz == 3 {
                            siz = 2; // a 32-bit texture made 16-bit (its load block's image)
                        }
                        if width > 1 && t.w != t.was.0 {
                            width = t.w as i64;
                        }
                    }
                    let ptr = match tex.filter(|t| self.textures.contains_key(t)) {
                        Some(tex) => Pointer::To(Target::Sym(self.alias.get(&tex).unwrap_or(&tex).clone(), 0)),
                        None => self.resolve(&ptr)?,
                    };
                    Cmd::Timg { fmt, siz, width, ptr, raw: 0, tex: None }
                }
                Cmd::Dropped => continue,
                c => c,
            });
        }
        Ok(out)
    }

    /// The display lists, each after those it calls.
    fn dl_order(&self) -> Result<Vec<String>, String> {
        fn visit(c: &Converter, name: &str, path: &mut Vec<String>, done: &mut HashSet<String>, order: &mut Vec<String>) -> Result<(), String> {
            if done.contains(name) {
                return Ok(());
            }
            if path.iter().any(|p| p == name) {
                return Err(format!("display lists call one another in a loop: {} > {name}", path.join(" > ")));
            }
            path.push(name.to_string());
            for cmd in &c.cmds[name] {
                if let Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, _))), .. } = cmd
                    && c.cmds.contains_key(t)
                {
                    visit(c, t, path, done, order)?;
                }
            }
            path.pop();
            done.insert(name.to_string());
            order.push(name.to_string());
            Ok(())
        }
        let (mut done, mut order) = (HashSet::new(), vec![]);
        for name in self.cmds.keys() {
            visit(self, name, &mut vec![], &mut done, &mut order)?;
        }
        Ok(order)
    }

    /// The lists with triangles so long, or so far from the origin, that the RSP hasn't the bits for where the camera has
    /// their corners (a flood's, 32768 from its middle), and how far they reach, those of the lists they call too: the
    /// console's to make smaller (n64/port.h's N64_LIST_REACH). Not those whose commands have to stay in coopdx's places.
    fn reaches(&self) -> Result<HashMap<String, i64>, String> {
        const LONG: i64 = 12000; // the RSP's room for y is 32767 at 2.4 a unit, and a model may be made half as big again
        const FAR: i64 = 20000; // past any level's far plane, but for one's
        let (mut cache, mut all): (_, HashMap<String, (i64, i64)>) = Default::default();
        for name in self.dl_order()? {
            let (mut long, mut far) = (0, 0);
            if self.triangles(&name, &mut cache).is_ok() {
                for (t, k) in cache[&name].iter().flat_map(|t| (0..3).map(move |k| (t, k))) {
                    let (low, high) = (t[0][k].min(t[1][k]).min(t[2][k]), t[0][k].max(t[1][k]).max(t[2][k]));
                    (long, far) = (long.max(high - low), far.max(high.max(-low)));
                }
            }
            for c in &self.cmds[&name] {
                if let Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, _))), .. } = c
                    && let Some(&(l, f)) = all.get(t)
                {
                    (long, far) = (long.max(l), far.max(f));
                }
            }
            all.insert(name, (long, far));
        }
        all.retain(|name, &mut (long, far)| (long > LONG || far > FAR) && !self.kept.contains(name));
        Ok(all.into_iter().map(|(name, (_, far))| (name, far.min(0xFFFF))).collect())
    }

    /// The geo layouts, each after those it points to.
    fn geo_order(&self) -> Vec<String> {
        fn visit(c: &Converter, name: &str, done: &mut HashSet<String>, order: &mut Vec<String>) {
            if !done.insert(name.to_string()) {
                return;
            }
            for (_, p) in &c.geos[name] {
                if let Some(Ptr::To(t, _)) = p
                    && c.geos.contains_key(t)
                {
                    visit(c, t, done, order);
                }
            }
            order.push(name.to_string());
        }
        let (mut done, mut order) = (HashSet::new(), vec![]);
        for name in self.geos.keys() {
            visit(self, name, &mut done, &mut order);
        }
        order
    }

    /// The emitted lists as rdp_models.py leaves them: the blender's first cycle passing after a switch to two
    /// cycles, and each list that does (or calls one that does) marked. Its cycle count carries from one list to the
    /// next (its pattern for a list's start doesn't match dynos_to_c.py's "static const Gfx").
    fn rdp_models(&self, lists: Vec<(String, Vec<Cmd>)>) -> Result<Vec<(String, Vec<Cmd>)>, String> {
        let texel1 = |lerp: &[&str; 16]| lerp[..8].iter().any(|a| *a == "TEXEL1" || *a == "TEXEL1_ALPHA");
        let cycle = |data| Cmd::OtherMode { high: true, shift: 20, n: 2, data };
        let (mut cycles, mut forced) = (1, false);
        let mut result = vec![];
        let mut places: HashMap<String, Vec<usize>> = HashMap::new(); // where each command of a kept list's went
        for (name, lines) in lists {
            let mut out: Vec<Cmd> = vec![];
            for mut c in lines {
                if self.kept.contains(&name) {
                    places.entry(name.clone()).or_default().push(out.len());
                }
                if c == cycle(0x100000) {
                    cycles = 2;
                    out.push(c);
                    out.push(Cmd::BlenderPassFirstCycle);
                    continue;
                }
                match &mut c {
                    Cmd::OtherMode { high: true, shift: 20, n: 2, data: 0 } => (cycles, forced) = (1, false),
                    Cmd::End if forced => {
                        out.push(cycle(0));
                        forced = false;
                    }
                    Cmd::Combine(lerp) if cycles == 1 && (forced || texel1(lerp)) => {
                        if !forced {
                            out.push(cycle(0x100000));
                            out.push(Cmd::BlenderPassFirstCycle);
                            forced = true;
                        }
                        lerp[8..].copy_from_slice(&PASS);
                    }
                    _ => {}
                }
                out.push(c);
            }
            result.push((name, out));
        }
        let call = |c: &Cmd| match c {
            Cmd::Dl { ptr: Pointer::To(Target::Sym(t, 0)), .. } => Some(t.clone()),
            _ => None,
        };
        let mut marked: HashSet<String> =
            result.iter().filter(|(_, l)| l.contains(&Cmd::BlenderPassFirstCycle)).map(|(n, _)| n.clone()).collect();
        loop {
            let callers: Vec<String> = result
                .iter()
                .filter(|(n, l)| !marked.contains(n) && l.iter().filter_map(call).any(|t| marked.contains(&t)))
                .map(|(n, _)| n.clone())
                .collect();
            if callers.is_empty() {
                break;
            }
            marked.extend(callers);
        }
        for (name, lines) in result.iter_mut() {
            if marked.contains(name) {
                lines.insert(0, Cmd::Mark { changed: true, reach: 0 });
                places.entry(name.clone()).and_modify(|p| p.iter_mut().skip(1).for_each(|at| *at += 1));
            }
        }
        // a kept list's command that's several here: a call to a list of them in its place, or, its end, a branch to one
        let mut called = vec![];
        for (name, lines) in result.iter_mut() {
            let Some(places) = places.get(name) else { continue };
            let mut out = vec![];
            for (i, &at) in places.iter().enumerate() {
                let (next, last) = (places.get(i + 1).copied().unwrap_or(lines.len()), i + 1 == places.len());
                let mut written = Object { name: String::new(), global: false, align: 8, bytes: vec![], fixups: vec![] };
                for c in &lines[at..next] {
                    gbi::encode(c, &mut written)?;
                }
                if written.bytes.len() == 8 {
                    out.push(lines[at].clone());
                    continue;
                }
                let list = format!("{name}_{i}");
                out.push(Cmd::Dl { ptr: Pointer::To(Target::Sym(list.clone(), 0)), raw: 0, branch: last });
                called.push((list, lines[at..next].iter().cloned().chain((!last).then_some(Cmd::End)).collect()));
            }
            *lines = out;
        }
        result.extend(called);
        Ok(result)
    }

    /// The models' objects, in the order the C source defines them (the compiler's order is from it, block.rs):
    /// lights, palettes, textures, texture lists, vertices, display lists, the player colors, geo layouts.
    pub fn write(&mut self) -> Result<Vec<Object>, String> {
        self.alias.clear();
        let mut objects = vec![];
        let object = |name: &str, global, align, bytes: Vec<u8>| Object { name: name.into(), global, align, bytes, fixups: vec![] };
        for (name, (amb, col, d)) in &self.lights {
            let d = d.map(|x| x as u8);
            let bytes = [col[0], col[1], col[2], 0, col[0], col[1], col[2], 0, d[0], d[1], d[2], 0, 0, 0, 0, 0, amb[0], amb[1], amb[2], 0, amb[0], amb[1], amb[2], 0];
            objects.push(object(name, false, 8, bytes.to_vec()));
        }
        for (name, (col, d)) in &self.lights_t {
            let d = d.map(|x| x as u8);
            objects.push(object(name, false, 8, vec![col[0], col[1], col[2], 0, col[0], col[1], col[2], 0, d[0], d[1], d[2], 0, 0, 0, 0, 0]));
        }
        for (name, col) in &self.ambients_t {
            objects.push(object(name, false, 8, vec![col[0], col[1], col[2], 0, col[0], col[1], col[2], 0]));
        }
        // a palette as long as its TLUT load, which reads that many
        for (pal, values) in &self.palette_data {
            let mut bytes: Vec<u8> = values.iter().flat_map(|v| v.to_be_bytes()).collect();
            bytes.resize((self.palette_count[pal] * 2).max(bytes.len() as i64) as usize, 0);
            objects.push(object(pal, false, 8, bytes));
        }
        for name in self.palettes.iter().filter(|p| !self.palette_data.contains_key(*p) && !self.blank.contains(*p)) {
            objects.push(object(name, false, 8, vec![0]));
        }
        // the same texture under another name (a body's and its caps' files) once
        let mut first: HashMap<(String, Vec<u8>), String> = HashMap::new();
        for (name, t) in &self.textures {
            if t.siz == 3 {
                return Err(format!("{name}: a 32-bit texture loaded as a rectangle, which rdp_models.py refuses"));
            }
            let pal = if t.fmt == 2 { t.palette.as_ref().and_then(|p| self.palette_data.get(p)).map(|v| &v[..]) } else { None };
            let data = encode_texture(t.fmt, t.siz, &t.px, pal).map_err(|e| format!("{name}: {e}"))?;
            let kind = format!("{}{}", FMT_NAME[t.fmt as usize], BITS[t.siz as usize]);
            if let Some(f) = first.get(&(kind.clone(), data.clone())) {
                self.alias.insert(name.clone(), f.clone());
                continue;
            }
            first.insert((kind, data.clone()), name.clone());
            objects.push(object(name, false, 8, data));
        }
        for (name, items) in self.texlists.clone() {
            let mut o = object(&name, false, 4, vec![]);
            for p in items {
                o.pointer(&self.resolve(&Pointer::Read(p))?);
            }
            objects.push(o);
        }
        // (what its Lua may change is its own: no other list has the same one)
        let changed: HashSet<String> = self.kept.iter().flat_map(|n| &self.cmds[n]).filter_map(|c| match c {
            Cmd::Vtx { ptr, .. } => vtx_at(ptr).map(|(array, _)| array),
            _ => None,
        }).collect();
        let mut seen: HashMap<Vec<Vertex>, String> = HashMap::new();
        for (name, vtx) in &self.vertices {
            let own = changed.contains(name);
            if let Some(f) = seen.get(vtx).filter(|_| !own) {
                self.alias.insert(name.clone(), f.clone());
                continue;
            }
            if !own {
                seen.insert(vtx.clone(), name.clone());
            }
            let mut bytes = vec![];
            for v in vtx {
                for x in v.pos {
                    // (a float's one past them, a flood's edge at 32768: else on the other side)
                    bytes.extend((x.clamp(i16::MIN.into(), i16::MAX.into()) as i16).to_be_bytes());
                }
                bytes.extend(v.flag.to_be_bytes());
                bytes.extend(v.st[0].to_be_bytes());
                bytes.extend(v.st[1].to_be_bytes());
                bytes.extend(v.color);
            }
            objects.push(object(name, false, 8, bytes));
        }
        // those a list calls first, so it calls the one copy of each
        let mut seen: HashMap<Vec<Cmd>, String> = HashMap::new();
        let mut emitted: Vec<(String, Vec<Cmd>)> = vec![];
        for name in self.dl_order()? {
            let lines = self.lines(&name)?;
            let own = self.kept.contains(&name);
            if let Some(f) = seen.get(&lines).filter(|_| !own) {
                self.alias.insert(name, f.clone());
                continue;
            }
            if !own {
                seen.insert(lines.clone(), name.clone());
            }
            emitted.push((name, lines));
        }
        let reaches = self.reaches()?;
        for (name, mut lines) in self.rdp_models(emitted)? {
            if let Some(&reach) = reaches.get(&name) {
                match lines.first_mut() {
                    Some(Cmd::Mark { reach: r, .. }) => *r = reach,
                    _ => lines.insert(0, Cmd::Mark { changed: false, reach }),
                }
            }
            let mut o = object(&name, false, 8, vec![]);
            for c in &lines {
                gbi::encode(c, &mut o).map_err(|e| format!("{name}: {e}"))?;
            }
            objects.push(o);
        }
        if self.color_sites.len() > MOST_SITES {
            return Err(format!("{} player colors, more than the game makes (src/game/mario_misc.c's 64)", self.color_sites.len()));
        }
        if !self.color_sites.is_empty() {
            let mut o = object("n64_color_sites", true, 4, vec![]);
            o.word(self.color_sites.len() as u32);
            for [kind, part, offset, alpha, rgb, ml] in self.color_sites.keys() {
                o.word((kind << 24 | part << 16 | offset << 8 | alpha) as u32);
                o.word((rgb << 8) as u32);
                o.word(*ml as u32);
            }
            objects.push(o);
        }
        // each after those it branches to; each file's own by the file's name
        self.alias.extend(self.tops.clone());
        for name in self.geo_order() {
            objects.push(self.geo_object(&name)?);
        }
        for f in self.lua_usage.keys().filter(|_| self.lua) {
            objects.push(object(&format!("lua_{f}"), false, 4, f.bytes().chain([0]).collect()));
        }
        Ok(objects)
    }

    /// Geo layout name's commands as the console's macros make them (dynos_to_c.py's emit_geo).
    fn geo_object(&mut self, name: &str) -> Result<Object, String> {
        let words = self.geos[name].clone();
        let top = self.tops.get(name).cloned();
        let mut o = Object { name: top.clone().unwrap_or_else(|| name.into()), global: top.is_some(), align: 4, bytes: vec![], fixups: vec![] };
        let word = |j: usize| words.get(j).map(|w| w.0).ok_or_else(|| format!("{name}: a geo layout cut short"));
        let hh = |j: usize| word(j).map(|w| (w & 0xFFFF) << 16 | w >> 16); // CMD_HH(a, b): a | b << 16 on a PC
        let bbh = |op: u32, b: u32, c: u32| op << 24 | (b & 0xFF) << 16 | (c & 0xFFFF);
        let mut i = 0;
        while i < words.len() {
            let w = words[i].0;
            let (op, b, half) = (w & 255, (w >> 8) & 255, w >> 16);
            let layer = b & 15;
            let ptr = |c: &mut Converter, o: &mut Object, j: usize| -> Result<(), String> {
                let p = match words.get(j) {
                    Some((_, Some(p))) => c.resolve(&Pointer::Read(Some(p.clone())))?,
                    Some((w, None)) => Pointer::Word(*w),
                    None => return Err(format!("{name}: a geo layout cut short")),
                };
                o.pointer(&p);
                Ok(())
            };
            let lua = |j: usize| match words.get(j) {
                Some((_, Some(Ptr::Lua(f)))) => Some(f.clone()),
                _ => None,
            };
            match op {
                0x00 | 0x02 => {
                    o.word(bbh(op, if op == 0x02 { b } else { 0 }, 0));
                    ptr(self, &mut o, i + 1)?;
                    i += 2;
                }
                0x01 | 0x03 | 0x04 | 0x05 | 0x0B | 0x17 => {
                    o.word(bbh(op, 0, 0));
                    i += 1;
                }
                0x0C => {
                    o.word(bbh(op, b, 0));
                    i += 1;
                }
                0x08 => {
                    o.word(bbh(op, 0, half));
                    o.word(hh(i + 1)?);
                    o.word(hh(i + 2)?);
                    i += 3;
                }
                0x09 => {
                    o.word(bbh(op, 0, half));
                    i += 1;
                }
                0x0A => {
                    o.word(bbh(op, b, half));
                    o.word(hh(i + 1)?);
                    if b != 0 {
                        ptr(self, &mut o, i + 2)?;
                        i += 1;
                    }
                    i += 2;
                }
                0x0F => {
                    o.word(bbh(op, 0, half));
                    for k in 1..4 {
                        o.word(hh(i + k)?);
                    }
                    ptr(self, &mut o, i + 4)?;
                    i += 5;
                }
                0x19 => {
                    o.word(bbh(op, 0, half));
                    ptr(self, &mut o, i + 1)?;
                    i += 2;
                }
                0x0D => {
                    o.word(bbh(op, 0, 0));
                    o.word(hh(i + 1)?);
                    i += 2;
                }
                // GEO_SWITCH_CASE_EXT and GEO_ASM_EXT, their function's name where the game reads it (n64/src/mod_gfx.c)
                0x22 | 0x23 if self.lua && lua(i + 1).is_some() => {
                    let f = lua(i + 1).unwrap();
                    o.word(bbh(op, 0, half));
                    o.pointer(&Pointer::To(Target::Sym(format!("lua_{f}"), 0)));
                    self.lua_usage.insert(f, "its own");
                    i += 2;
                }
                0x0E | 0x22 => {
                    if let Some(f) = lua(i + 1) {
                        self.lua_usage.insert(f, "switch");
                    }
                    o.word(bbh(0x0E, 0, half));
                    ptr(self, &mut o, i + 1)?;
                    i += 2;
                }
                0x10 => {
                    let (kind, dl) = ((b >> 4) & 7, b & 0x80);
                    let n = match kind {
                        0 => {
                            o.word(bbh(op, layer | dl, 0));
                            for k in 1..4 {
                                o.word(hh(i + k)?);
                            }
                            4
                        }
                        1 | 2 => {
                            o.word(bbh(op, kind << 4 | layer | dl, half));
                            o.word(hh(i + 1)?);
                            2
                        }
                        _ => {
                            o.word(bbh(op, 0x30 | layer | dl, half));
                            1
                        }
                    };
                    if dl != 0 {
                        ptr(self, &mut o, i + n)?;
                        i += 1;
                    }
                    i += n;
                }
                0x11 | 0x12 | 0x14 => {
                    o.word(bbh(op, layer | (b & 0x80), half));
                    o.word(hh(i + 1)?);
                    if b & 0x80 != 0 {
                        ptr(self, &mut o, i + 2)?;
                        i += 1;
                    }
                    i += 2;
                }
                0x13 => {
                    o.word(bbh(op, layer, half));
                    o.word(hh(i + 1)?);
                    ptr(self, &mut o, i + 2)?;
                    i += 3;
                }
                0x15 => {
                    o.word(bbh(op, layer, 0));
                    ptr(self, &mut o, i + 1)?;
                    i += 2;
                }
                0x16 => {
                    o.word(bbh(op, 0, half));
                    o.word(hh(i + 1)?);
                    i += 2;
                }
                0x18 | 0x23 => {
                    if let Some(f) = lua(i + 1) {
                        self.lua_usage.entry(f).or_insert("asm");
                    }
                    o.word(bbh(0x18, 0, half));
                    ptr(self, &mut o, i + 1)?;
                    i += 2;
                }
                0x1C => {
                    o.word(bbh(op, b, half));
                    o.word(hh(i + 1)?);
                    ptr(self, &mut o, i + 2)?;
                    i += 3;
                }
                0x1D if b & 0x40 == 0 => {
                    o.word(bbh(op, layer | (b & 0x80), 0));
                    o.word(word(i + 1)?);
                    if b & 0x80 != 0 {
                        ptr(self, &mut o, i + 2)?;
                        i += 1;
                    }
                    i += 2;
                }
                0x20 => {
                    o.word(bbh(op, 0, half));
                    i += 1;
                }
                0x1D | 0x24 => return Err(format!("{name}: a bone or a scale on three axes (geo command 0x{op:02X}), which the console's game hasn't")),
                _ => return Err(format!("{name}: geo command 0x{op:02X} at word {i}, which this doesn't write")),
            }
        }
        Ok(o)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn coopdx_s_geometry_modes_are_f3dex3_s() {
        // packed normals, fresnel's color and alpha moved; the lighting engine, light map and culling inverted left
        // out; the vanilla ones as they are
        assert_eq!(f3dex3_geometry(0x80 | 0x40 | 0x40_0000), 0x800 | 0x4000 | 0x8000);
        assert_eq!(f3dex3_geometry(0x4000 | 0x800 | 0x100 | 0x2_0000), 0x2_0000);
        assert_eq!(f3dex3_geometry(0x800 | 0x80), 0x800);
    }

    #[test]
    fn the_same_triangles_drawn_again_in_another_order_aren_t_drawn_in_decal_mode() {
        // grids of 2 by 2 squares: on a face eyes, a square of it; in another plane, on a glass helmet's highlights
        // (cut out by the alpha test, depths only where they are) its dome, the grid's triangles in another order
        let mut c = Converter::default();
        for (array, z) in [("v", 0), ("w", 500)] {
            c.vertices.insert(array.into(), (0..9).map(|p| Vertex { pos: [p % 3 * 100, p / 3 * 100, z], flag: 0, st: [0, 0], color: [0, 0, 127, 255] }).collect());
        }
        let squares: Vec<[i64; 3]> = [0, 1, 3, 4].iter().flat_map(|&p| [[p, p + 1, p + 4], [p, p + 4, p + 3]]).collect();
        let list = |array: &str, tris: &[[i64; 3]]| {
            vec![Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(array.into(), 0))), n: 9, v0: 0 }, Cmd::Tri(tris.to_vec()), Cmd::End]
        };
        let call = |list: &str| Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(list.into(), 0))), raw: 0, branch: false };
        let reversed: Vec<[i64; 3]> = squares.iter().rev().copied().collect();
        for (name, array, tris) in [("face", "v", &squares[..]), ("eyes", "v", &squares[..2]), ("highlights", "w", &squares[..]), ("dome", "w", &reversed[..])] {
            c.cmds.insert(name.into(), list(array, tris));
            c.cmds.insert(format!("{name}_mesh"), vec![call(name), Cmd::End]);
        }
        let dl = |layer: u32, list: &str| [(0x15 | layer << 8, None), (0, Some(Ptr::To(format!("{list}_mesh"), 0)))];
        let mut geo = vec![(0x0B, None), (0x04, None)];
        for (layer, list) in [(1, "face"), (1, "eyes"), (4, "highlights"), (5, "dome")] {
            geo.extend(dl(layer, list));
        }
        geo.extend([(0x05, None), (0x01, None)]);
        c.geos.insert("body".into(), geo);

        c.decals().unwrap();
        let decal = Cmd::OtherMode { high: false, shift: 10, n: 2, data: 0xC00 };
        assert_eq!(c.cmds["eyes_mesh"], [decal, call("eyes"), Cmd::LayerMode, Cmd::End]);
        assert_eq!(c.cmds["dome_mesh"], [call("dome"), Cmd::End]);
    }

    /// A material undone before its triangles are drawn, as fast64 has some for eyes that blink: a PC doesn't mind, but here the face was black.
    #[test]
    fn palettes_are_on_for_the_triangles_that_read_one_and_off_for_others() {
        let call = |list: &str| Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(list.into(), 0))), raw: 0, branch: false };
        let mode = |data| Cmd::OtherMode { high: true, shift: 14, n: 2, data };
        let (on, off) = (mode(0x8000), mode(0));
        let material = |fmt, color, mode: &Cmd| {
            let mut lerp = ["0"; 16];
            lerp[0] = color;
            let tile = Tile { fmt, siz: 1, line: 4, tmem: 0, tile: 0, palette: 0, cmt: 0, maskt: 0, shiftt: 0, cms: 0, masks: 0, shifts: 0, load: false };
            vec![Cmd::Combine(lerp), Cmd::Texture { s: 0xFFFF, t: 0xFFFF, level: 0, tile: 0, on: 1 }, mode.clone(), Cmd::SetTile(tile), Cmd::End]
        };
        let triangles = Cmd::Tri(vec![[0, 1, 2]]);
        let mut c = Converter::default();
        for (name, list) in [
            ("face", material(2, "TEXEL0", &on)),
            ("skin", material(2, "SHADE", &on)),
            ("cap", material(0, "TEXEL0", &on)),
            ("undo", vec![off.clone(), Cmd::End]),
            ("triangles", vec![triangles.clone(), Cmd::End]),
            // as they should be, and with a color that has no texture in it: left as they are
            ("open", vec![call("face"), call("triangles"), call("undo"), Cmd::End]),
            ("chin", vec![call("skin"), call("undo"), call("triangles"), Cmd::End]),
            ("blink", vec![call("face"), call("undo"), call("triangles"), call("undo"), Cmd::End]),
            // a texture without one, and palettes on; its triangles in the list itself
            ("hat", [material(0, "TEXEL0", &on)[..4].to_vec(), vec![triangles.clone(), triangles.clone(), Cmd::End]].concat()),
            ("whole", vec![call("blink"), call("cap"), call("triangles"), Cmd::End]),
        ] {
            c.cmds.insert(name.into(), list);
        }
        let was = c.cmds.clone();
        c.palettes().unwrap();
        let fixed: Vec<&String> = c.cmds.iter().filter(|(n, list)| was[*n] != **list).map(|(n, _)| n).collect();
        assert_eq!(fixed, ["blink", "hat", "whole"]);
        assert_eq!(c.cmds["blink"], [call("face"), call("undo"), Cmd::PipeSync, on.clone(), call("triangles"), Cmd::PipeSync, off.clone(), call("undo"), Cmd::End]);
        assert_eq!(c.cmds["hat"][4..], [Cmd::PipeSync, off.clone(), triangles.clone(), triangles, Cmd::PipeSync, on.clone(), Cmd::End]);
        assert_eq!(c.cmds["whole"], [call("blink"), call("cap"), Cmd::PipeSync, off, call("triangles"), Cmd::PipeSync, on, Cmd::End]);
    }

    #[test]
    fn a_list_that_loads_through_another_s_tile_is_put_together_with_it() {
        // vanilla's bob-omb's eyes: each of two lists sets the tiles, then calls one that loads the picture and draws
        let to = |name: &str| Pointer::Read(Some(Ptr::To(name.into(), 0)));
        let tile = |tile, tmem| {
            Cmd::SetTile(Tile { fmt: 0, siz: 2, line: 0, tmem, tile, palette: 0, cmt: 0, maskt: 0, shiftt: 0, cms: 0, masks: 0, shifts: 0, load: false })
        };
        let eyes = vec![
            Cmd::Timg { fmt: 0, siz: 2, width: 1, ptr: to("open"), raw: 0, tex: None },
            Cmd::LoadBlock { tile: 7, uls: 0, ult: 0, lrs: 2047, dxt: 256 },
            Cmd::Tri(vec![[0, 1, 2]]),
            Cmd::End,
        ];
        let call = |branch| Cmd::Dl { ptr: to("eyes"), raw: 0, branch };
        let mut c = Converter::default();
        c.pngs.insert("open".into(), vec![1]);
        c.cmds.insert("body".into(), vec![tile(7, 0), tile(0, 0), call(false), Cmd::PipeSync, Cmd::End]);
        c.cmds.insert("eyes".into(), eyes.clone());
        c.cmds.insert("other".into(), vec![tile(7, 0), tile(0, 0), call(true)]);
        assert!(c.simulate(1).is_err_and(|e| e.contains("tile 7, which isn't set")), "by itself it can't be told");
        c.inline_loads();
        assert_eq!(c.cmds.keys().collect::<Vec<_>>(), ["body", "other"]);
        assert_eq!(c.cmds["body"], [&[tile(7, 0), tile(0, 0)], &eyes[..3], &[Cmd::PipeSync, Cmd::End]].concat());
        assert_eq!(c.cmds["other"], [&[tile(7, 0), tile(0, 0)], &eyes[..]].concat());
        c.simulate(0).unwrap();
        c.simulate(1).unwrap();
        assert_eq!(c.groups.len(), 2, "each draws with the picture it loads");
        // and its other eyes': a list calls one that sets the tiles, then loads the picture
        let mut c = Converter::default();
        c.cmds.insert("tiles".into(), vec![tile(7, 0), tile(0, 0), Cmd::End]);
        c.cmds.insert("eyes".into(), [&[Cmd::Dl { ptr: to("tiles"), raw: 0, branch: false }], &eyes[..]].concat());
        c.inline_loads();
        assert_eq!(c.cmds["eyes"], [&[tile(7, 0), tile(0, 0)], &eyes[..]].concat());
        c.simulate(1).unwrap(); // (its picture vanilla's: left out)
        assert!(c.vanilla.contains("open") && c.groups.len() == 1);
        // two pictures of a size through the same tiles: each its own, so that one may be made smaller
        let size = Cmd::TileSize(Rect { tile: 0, uls: 0, ult: 0, lrs: 124, lrt: 124 });
        let once = [&[tile(7, 0), tile(0, 0), size.clone()], &eyes[..3], &eyes[..]].concat();
        let twice = [&[tile(7, 0), tile(0, 0), size.clone()], &eyes[..3], &eyes[..1], &[tile(7, 0), eyes[1].clone(), Cmd::TileSync, tile(0, 0), size], &eyes[2..]].concat();
        assert_eq!(with_own_tiles(&once), Some(twice.clone()));
        assert_eq!(with_own_tiles(&twice), None);
    }

    #[test]
    fn a_list_the_rsp_has_no_room_for_says_how_far_it_reaches() {
        let mut c = Converter::default();
        let list = |array: &str| vec![Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(array.into(), 0))), n: 3, v0: 0 }, Cmd::Tri(vec![[0, 1, 2]]), Cmd::End];
        // a triangle across a room, one from a flood's middle to near its edge, one of a cloud far off, and lists that draw them
        for (name, x) in [("room", [-4000, 4000, 0]), ("flood", [0, 14537, 9000]), ("cloud", [-33367, -32000, -31000])] {
            c.vertices.insert(format!("{name}_vtx"), x.iter().map(|&x| Vertex { pos: [x, 0, 100], flag: 0, st: [0, 0], color: [0; 4] }).collect());
            c.cmds.insert(format!("{name}_tri"), list(&format!("{name}_vtx")));
            let call = Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(format!("{name}_tri"), 0))), raw: 0, branch: false };
            c.cmds.insert(name.into(), vec![call, Cmd::End]);
        }
        c.kept.insert("cloud_tri".into()); // (whose commands its Lua counts)
        let mut reaches: Vec<_> = c.reaches().unwrap().into_iter().collect();
        reaches.sort();
        assert_eq!(reaches, [("cloud".to_string(), 33367), ("flood".into(), 14537), ("flood_tri".into(), 14537)]);
        let first = |o: &[Object], name: &str| o.iter().find(|o| o.name == name).map(|o| o.bytes[..8].to_vec()).unwrap();
        let written = c.write().unwrap();
        assert_eq!(first(&written, "flood"), [0xE0, 0, 0x38, 0xC9, 0, 0, 0, 0]);
        assert_eq!(first(&written, "room")[0], 0xDE);
    }

    #[test]
    fn a_level_s_mesh_is_drawn_in_pieces_each_only_if_its_box_is_on_the_screen() {
        // hills of 1,800 triangles, and as many of water, each triangle's vertices its own load's as fast64 has them
        let mut c = Converter::default();
        let mut geo = vec![];
        for (name, layer) in [("hills", 1), ("water", 5)] {
            let height = |x: i64, z: i64| (x * 37 + z * 91) % 13 * 60;
            let (mut vertices, mut cmds) = (vec![], vec![]);
            for (x, z) in (0..30).flat_map(|z| (0..30).map(move |x| (x, z))) {
                let at = |x: i64, z: i64| Vertex { pos: [x * 500 - 7500, height(x, z), z * 500 - 7500], flag: 0, st: [x as i16, z as i16], color: [0; 4] };
                cmds.push(Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(format!("{name}_vtx"), vertices.len() as u32))), n: 4, v0: 0 });
                cmds.push(Cmd::Tri(vec![[0, 1, 2], [2, 1, 3]]));
                vertices.extend([at(x, z), at(x, z + 1), at(x + 1, z), at(x + 1, z + 1)]);
            }
            cmds.push(Cmd::End);
            c.vertices.insert(format!("{name}_vtx"), vertices);
            c.cmds.insert(format!("{name}_tri"), cmds);
            c.cmds.insert(name.into(), vec![Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(format!("{name}_tri"), 0))), raw: 0, branch: false }, Cmd::End]);
            geo.extend([(0x15 | layer << 8, None), (0, Some(Ptr::To(name.into(), 0)))]);
        }
        geo.push((0x01, None));
        c.geos.insert("area".into(), geo);
        let drawn_by = |c: &Converter, name: &str| {
            let mut out = vec![];
            c.vertices_of(name, &mut out).unwrap();
            out
        };
        let (hills, water) = (drawn_by(&c, "hills"), drawn_by(&c, "water"));
        c.pieces(2).unwrap();
        let mut now = drawn_by(&c, "hills");
        assert!(now != hills);
        now.sort();
        let mut was = hills;
        was.sort();
        assert!(now == was);
        assert!(drawn_by(&c, "water") == water); // (drawn through: in its order)
        assert_eq!(c.vertices.keys().collect::<Vec<_>>(), ["hills_tri_vertices", "water_tri_vertices"]);
        // each list of triangles, or of such lists, tests a box that has all it draws, and the smallest are a few loads
        let (mut tested, mut small) = (0, 0);
        for (name, cmds) in c.cmds.iter().filter(|(name, _)| name.contains("_tri")) {
            let [Cmd::Vtx { ptr, n: 8, v0: 0 }, Cmd::Cull { first: 0, last: 7 }, rest @ ..] = &cmds[..] else { panic!("{name}: {cmds:?}") };
            let (array, at) = vtx_at(ptr).unwrap();
            let corners: Vec<_> = (0..8).map(|i| c.vertex(&array, at + i).unwrap().pos).collect();
            for v in drawn_by(&c, name).iter().flatten() {
                assert!((0..3).all(|k| corners.iter().any(|p| p[k] <= v.pos[k]) && corners.iter().any(|p| p[k] >= v.pos[k])), "{name}");
            }
            assert!(rest.iter().all(|c| !matches!(c, Cmd::Vtx { n, .. } if *n > VERTEX_BUFFER)));
            tested += 1;
            small += rest.iter().any(|c| matches!(c, Cmd::Tri(_))) as usize;
        }
        assert!(tested > small && (30..=140).contains(&small), "{small} of {tested}");
        for o in c.write().unwrap() {
            assert!(!o.name.ends_with("_tri") || o.bytes[8..16] == [3, 0, 0, 0, 0, 0, 0, 14]);
        }
    }

    /// A ROM hack's level is one list, its textures' loads and their triangles in turn: each run of enough of them is a list of its own,
    /// for pieces, but for one that shares its vertices with another; and what its editor loads first, nothing's drawn with.
    #[test]
    fn a_rom_hack_s_one_list_has_a_list_for_each_run_of_triangles() {
        let at = |i: u32| Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To("vtx".into(), i))), n: 4, v0: 0 };
        let two = Cmd::Tri(vec![[0, 1, 2], [2, 1, 3]]);
        let load = Cmd::LoadBlock { tile: 7, uls: 0, ult: 0, lrs: 2047, dxt: 256 };
        let tile = Cmd::SetTile(Tile { fmt: 0, siz: 2, line: 0, tmem: 0, tile: 7, palette: 0, cmt: 0, maskt: 0, shiftt: 0, cms: 0, masks: 0, shifts: 0, load: false });
        let quads = |from: u32, n: u32| (from..from + n).flat_map(|k| [at(4 * k), two.clone()]).collect::<Vec<_>>();
        let mut c = Converter::default();
        c.vertices.insert("vtx".into(), (0..160).map(|i| Vertex { pos: [i, i * 7 % 50, i * 3 % 40], flag: 0, st: [0, 0], color: [0; 4] }).collect());
        // 20 quads; 2, too few; 10 whose last's vertices are drawn again in another color; and 5
        let image = Cmd::Timg { fmt: 0, siz: 2, width: 1, ptr: Pointer::Read(Some(Ptr::To("grass".into(), 0))), raw: 0, tex: None };
        let whole = [vec![tile, load.clone(), image, load], quads(0, 20), vec![Cmd::PipeSync], quads(20, 2), vec![Cmd::PipeSync], quads(22, 10), vec![Cmd::PipeSync, two.clone(), Cmd::PipeSync], quads(32, 5), vec![Cmd::End]].concat();
        c.cmds.insert("whole".into(), whole.clone());
        c.pngs.insert("grass".into(), vec![1]);
        c.simulate(0).unwrap();
        assert!(c.cmds["whole"][1] == Cmd::Dropped && c.cmds["whole"][3] != Cmd::Dropped);
        c.runs();
        // the first run called in its place, and the rest as it was
        let call = Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To("whole_run0".into(), 0))), raw: 0, branch: false };
        assert_eq!(c.cmds["whole"][4..], [vec![call], whole[4 + 40..].to_vec()].concat());
        assert_eq!((&c.cmds["whole_run0"], c.cmds.len()), (&[quads(0, 20), vec![Cmd::End]].concat(), 2));
    }

    /// Vanilla's star door's second texture: its tile's set, then it's loaded where the first was. What the tile reads isn't the first.
    #[test]
    fn a_tile_set_before_its_texture_s_load_reads_that() {
        let to = |name: &str| Pointer::Read(Some(Ptr::To(name.into(), 0)));
        let tile = |tile| Cmd::SetTile(Tile { fmt: 0, siz: 2, line: 8, tmem: 0, tile, palette: 0, cmt: 0, maskt: 0, shiftt: 0, cms: 0, masks: 0, shifts: 0, load: false });
        let image = |name| Cmd::Timg { fmt: 0, siz: 2, width: 1, ptr: to(name), raw: 0, tex: None };
        let load = Cmd::LoadBlock { tile: 7, uls: 0, ult: 0, lrs: 1023, dxt: 256 };
        let (sync, tri) = (Cmd::TileSync, Cmd::Tri(vec![[0, 1, 2]]));
        let mut c = Converter::default();
        for name in ["left", "right"] {
            c.pngs.insert(name.into(), vec![1]);
        }
        let list = vec![tile(7), tile(0), image("left"), load.clone(), tri.clone(), sync.clone(), tile(0), image("right"), tile(7), load, tri, Cmd::End];
        c.cmds.insert("door".into(), list);
        c.simulate(0).unwrap();
        let read: Vec<Vec<&str>> = c.groups.iter().map(|(_, group)| group.iter().map(|(name, _)| name.as_str()).collect()).collect();
        assert_eq!(read, [["left"], ["right"]]);
    }

    #[test]
    fn a_texture_halved_is_its_texels_means_an_odd_one_s_last_with_itself() {
        let px = [[0, 0, 0, 255], [100, 50, 2, 255], [200, 10, 4, 0]];
        assert_eq!(halve(3, 1, &px, true, true), (2, 1, vec![[50, 25, 1, 255], [200, 10, 4, 0]]));
        // a CI texture's first of the two (its palette's colors)
        assert_eq!(halve(3, 1, &px, true, false), (2, 1, vec![px[0], px[2]]));
        assert_eq!(halve(1, 3, &px, false, true), (1, 2, vec![[50, 25, 1, 255], [200, 10, 4, 0]]));
    }

    #[test]
    fn a_tile_s_span_halved_covers_the_halved_texels() {
        // texels 0-15 to 0-7, 10.2 fixed point
        let (mut ul, mut lr) = (0, 15 << 2);
        halve_span(&mut ul, &mut lr);
        assert_eq!((ul, lr), (0, 7 << 2));
        // texels 32-63 to 16-31
        let (mut ul, mut lr) = (32 << 2, 63 << 2);
        halve_span(&mut ul, &mut lr);
        assert_eq!((ul, lr), (16 << 2, 31 << 2));
        // one texel stays one
        let (mut ul, mut lr) = (0, 0);
        halve_span(&mut ul, &mut lr);
        assert_eq!((ul, lr), (0, 0));
    }

    #[test]
    fn a_tile_s_shift_reads_its_texture_halved() {
        assert_eq!(shift_up(0, 1), 1); // none to a right shift
        assert_eq!(shift_up(2, 2), 4);
        assert_eq!(shift_up(15, 1), 0); // a left shift of one to none
        assert_eq!(shift_up(12, 1), 13); // a left shift of four to three
    }
}
