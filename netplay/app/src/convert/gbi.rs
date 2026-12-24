//! Display list commands: read from coopdx's PC renderer's F3DEX2 words (DynOS's files), as
//! n64/tools/dynos_to_c.py's decode() reads them, and written as the console's F3DEX3 words, as the C compiler
//! makes them of the macros dynos_to_c.py writes (n64/include/PR/gbi_f3dex3.h, n64/override/PR/gbi.h and
//! n64/port.h in this repository).

use super::dynos::Ptr;
use super::{Object, Target};

/// What a command's pointer points to: as the file has it, then (Converter::resolve) as the block will.
#[derive(Clone, Debug, PartialEq, Eq, Hash)]
pub enum Pointer {
    Read(Option<Ptr>),
    To(Target),
    Word(u32),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct Rect {
    pub tile: i64,
    pub uls: i64,
    pub ult: i64,
    pub lrs: i64,
    pub lrt: i64,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct Tile {
    pub fmt: i64,
    pub siz: i64,
    pub line: i64,
    pub tmem: i64,
    pub tile: i64,
    pub palette: i64,
    pub cmt: i64,
    pub maskt: i64,
    pub shiftt: i64,
    pub cms: i64,
    pub masks: i64,
    pub shifts: i64,
    /// The next load before a triangle loads through it (dynos_to_c.py's simulate).
    pub load: bool,
}

#[derive(Clone, Debug, PartialEq, Eq, Hash)]
pub enum Cmd {
    Vtx { ptr: Pointer, n: i64, v0: i64 },
    /// One or two triangles.
    Tri(Vec<[i64; 3]>),
    EnvRgb([i64; 3]),
    CopyLight { dst: i64, src: i64 },
    PPart { color: i64, part: i64, offset: i64 },
    Texture { s: i64, t: i64, level: i64, tile: i64, on: i64 },
    Geometry { clear: u32, set: u32 },
    NumLights(i64),
    /// A G_MOVEWORD F3DEX3 has as F3DEX2 does: the fog's factors (G_MW_FOG), or coopdx's fresnel's, which are
    /// F3DEX3's (G_MW_FX, G_MWO_FRESNEL).
    MoveWord { index: i64, offset: i64, data: u32 },
    Light { ptr: Pointer, n: i64 },
    Dl { ptr: Pointer, raw: u32, branch: bool },
    End,
    OtherMode { high: bool, shift: i64, n: i64, data: u32 },
    LoadSync,
    PipeSync,
    TileSync,
    LoadTlut { tile: i64, count: i64 },
    TileSize(Rect),
    LoadTile(Rect),
    LoadBlock { tile: i64, uls: i64, ult: i64, lrs: i64, dxt: i64 },
    SetTile(Tile),
    /// The fill, fog, blend or environment color.
    Color { op: u32, rgba: u32 },
    PrimColor { m: i64, l: i64, rgba: [u8; 4] },
    /// gsDPSetCombineLERP's arguments.
    Combine([&'static str; 16]),
    Timg { fmt: i64, siz: i64, width: i64, ptr: Pointer, raw: u32, tex: Option<String> },
    Noop,
    /// A command left out (fast64's load from address 0).
    Dropped,
    /// gsSPN64LayerMode.
    LayerMode,
    // Written only: what the commands are written as (Converter::lines) and rdp_models.py adds.
    /// gsSPN64PlayerColor of the player color with that index.
    PlayerColor(usize),
    /// gsSPCullDisplayList: the list ends here if what's within those vertices is off the screen.
    Cull { first: i64, last: i64 },
    CopyLightsPlayerPart(i64),
    BlenderPassFirstCycle,
    /// n64/port.h's gsSPMarkBlenderChanged, or N64_LIST_REACH's no-op, or both: a list's first.
    Mark { changed: bool, reach: i64 },
}

const CC_A: [&str; 16] = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "1", "NOISE", "0", "0", "0", "0", "0", "0", "0", "0"];
const CC_B: [&str; 16] = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "CENTER", "K4", "0", "0", "0", "0", "0", "0", "0", "0"];
const CC_C: [&str; 32] = [
    "COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "SCALE", "COMBINED_ALPHA", "TEXEL0_ALPHA", "TEXEL1_ALPHA",
    "PRIMITIVE_ALPHA", "SHADE_ALPHA", "ENV_ALPHA", "LOD_FRACTION", "PRIM_LOD_FRAC", "K5", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0",
    "0", "0", "0", "0", "0", "0",
];
const CC_D: [&str; 8] = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "1", "0"];
const AC_ABD: [&str; 8] = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "1", "0"];
const AC_C: [&str; 8] = ["LOD_FRACTION", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "PRIM_LOD_FRAC", "0"];
/// A combine's second cycle passing the first's through (dynos_to_c.py's two_cycles).
pub const PASS: [&str; 8] = ["0", "0", "0", "COMBINED", "0", "0", "0", "COMBINED"];

fn bits(w: u32, shift: u32, n: u32) -> i64 {
    i64::from((w >> shift) & ((1 << n) - 1))
}

pub fn decode(w0: u32, w1: u32, ptr: Option<Ptr>) -> Result<Cmd, String> {
    let tri = |w: u32| [bits(w, 16, 8) / 2, bits(w, 8, 8) / 2, bits(w, 0, 8) / 2];
    let ptr_ = || Pointer::Read(ptr.clone());
    Ok(match w0 >> 24 {
        0x01 => {
            let n = bits(w0, 12, 8);
            Cmd::Vtx { ptr: ptr_(), n, v0: bits(w0, 1, 7) - n }
        }
        0x05 => Cmd::Tri(vec![tri(w0)]),
        0x06 => Cmd::Tri(vec![tri(w0), tri(w1)]),
        0x07 => Cmd::Tri(vec![tri(w1), [bits(w1, 16, 8) / 2, bits(w1, 0, 8) / 2, bits(w1, 24, 8) / 2]]),
        0xD1 => Cmd::EnvRgb([bits(w1, 24, 8), bits(w1, 16, 8), bits(w1, 8, 8)]),
        0xD2 => {
            if bits(w0, 0, 8) != 0x0A {
                return Err(format!("a G_COPYMEM of index {}", bits(w0, 0, 8)));
            }
            Cmd::CopyLight { dst: (bits(w0, 8, 8) * 8 - 24).div_euclid(24), src: (bits(w0, 16, 8) * 8 - 24).div_euclid(24) }
        }
        0xD3 => {
            let idx = i64::from(w1) - 3;
            Cmd::PPart { color: bits(w0, 16, 8), part: idx.div_euclid(2), offset: idx.rem_euclid(2) }
        }
        0xD7 => Cmd::Texture { s: bits(w1, 16, 16), t: bits(w1, 0, 16), level: bits(w0, 11, 3), tile: bits(w0, 8, 3), on: bits(w0, 1, 7) },
        0xD9 => Cmd::Geometry { clear: !w0 & 0xFF_FFFF, set: w1 },
        // G_MW_NUMLIGHT, F3DEX2's: the count times 24
        0xDB if bits(w0, 16, 8) == 0x02 => Cmd::NumLights(i64::from(w1 / 24)),
        0xDB if bits(w0, 16, 8) == 0x08 || (bits(w0, 16, 8) == 0x00 && bits(w0, 0, 16) == 0x0C) => {
            Cmd::MoveWord { index: bits(w0, 16, 8), offset: bits(w0, 0, 16), data: w1 }
        }
        0xDB => return Err(format!("a G_MOVEWORD of index {}", bits(w0, 16, 8))),
        0xDC => {
            if bits(w0, 0, 8) != 0x0A {
                return Err(format!("a G_MOVEMEM of index {}", bits(w0, 0, 8)));
            }
            Cmd::Light { ptr: ptr_(), n: (bits(w0, 8, 8) * 8 - 24).div_euclid(24) }
        }
        0xDE => Cmd::Dl { ptr: ptr_(), raw: w1, branch: bits(w0, 16, 8) == 1 },
        0xDF => Cmd::End,
        op @ (0xE2 | 0xE3) => {
            let n = bits(w0, 0, 8) + 1;
            Cmd::OtherMode { high: op == 0xE3, shift: 32 - bits(w0, 8, 8) - n, n, data: w1 }
        }
        0xE6 => Cmd::LoadSync,
        0xE7 => Cmd::PipeSync,
        0xE8 => Cmd::TileSync,
        0xF0 => Cmd::LoadTlut { tile: bits(w1, 24, 3), count: bits(w1, 14, 10) },
        op @ (0xF2 | 0xF4) => {
            let r = Rect { tile: bits(w1, 24, 3), uls: bits(w0, 12, 12), ult: bits(w0, 0, 12), lrs: bits(w1, 12, 12), lrt: bits(w1, 0, 12) };
            if op == 0xF2 { Cmd::TileSize(r) } else { Cmd::LoadTile(r) }
        }
        0xF3 => Cmd::LoadBlock { tile: bits(w1, 24, 3), uls: bits(w0, 12, 12), ult: bits(w0, 0, 12), lrs: bits(w1, 12, 12), dxt: bits(w1, 0, 12) },
        0xF5 => Cmd::SetTile(Tile {
            fmt: bits(w0, 21, 3),
            siz: bits(w0, 19, 2),
            line: bits(w0, 9, 9),
            tmem: bits(w0, 0, 9),
            tile: bits(w1, 24, 3),
            palette: bits(w1, 20, 4),
            cmt: bits(w1, 18, 2),
            maskt: bits(w1, 14, 4),
            shiftt: bits(w1, 10, 4),
            cms: bits(w1, 8, 2),
            masks: bits(w1, 4, 4),
            shifts: bits(w1, 0, 4),
            load: false,
        }),
        op @ (0xF7 | 0xF8 | 0xF9 | 0xFB) => Cmd::Color { op, rgba: w1 },
        0xFA => Cmd::PrimColor { m: bits(w0, 8, 8), l: bits(w0, 0, 8), rgba: w1.to_be_bytes() },
        0xFC => {
            let (a, c) = (|w, s| CC_A[bits(w, s, 4) as usize], |w, s| CC_C[bits(w, s, 5) as usize]);
            let (b, d) = (|w, s| CC_B[bits(w, s, 4) as usize], |w, s| CC_D[bits(w, s, 3) as usize]);
            let (abd, ac) = (|w, s| AC_ABD[bits(w, s, 3) as usize], |w, s| AC_C[bits(w, s, 3) as usize]);
            Cmd::Combine([
                a(w0, 20), b(w1, 28), c(w0, 15), d(w1, 15), abd(w0, 12), abd(w1, 12), ac(w0, 9), abd(w1, 9),
                a(w0, 5), b(w1, 24), c(w0, 0), d(w1, 6), abd(w1, 21), abd(w1, 3), ac(w1, 18), abd(w1, 0),
            ])
        }
        0xFD => Cmd::Timg { fmt: bits(w0, 21, 3), siz: bits(w0, 19, 2), width: bits(w0, 0, 12) + 1, ptr: ptr_(), raw: w1, tex: None },
        0x00 | 0xE0 => Cmd::Noop,
        // G_CULLDL: skip the list if its first vertices' box is off the screen, which fast64 starts a level's meshes
        // with; left out (dynos_to_c.py has none: no character has one), each mesh drawn
        0x03 => Cmd::Dropped,
        op => return Err(format!("a command 0x{op:02X} ({w0:08X} {w1:08X})")),
    })
}

/// _SHIFTL: v's low w bits, at s.
fn shl(v: i64, s: u32, w: u32) -> u32 {
    (v as u32 & ((1 << w) - 1)) << s
}

fn ccmux(name: &str) -> i64 {
    match name {
        "COMBINED" => 0,
        "TEXEL0" => 1,
        "TEXEL1" => 2,
        "PRIMITIVE" => 3,
        "SHADE" => 4,
        "ENVIRONMENT" => 5,
        "CENTER" | "SCALE" | "1" => 6,
        "COMBINED_ALPHA" | "NOISE" | "K4" => 7,
        "TEXEL0_ALPHA" => 8,
        "TEXEL1_ALPHA" => 9,
        "PRIMITIVE_ALPHA" => 10,
        "SHADE_ALPHA" => 11,
        "ENV_ALPHA" => 12,
        "LOD_FRACTION" => 13,
        "PRIM_LOD_FRAC" => 14,
        "K5" => 15,
        "0" => 31,
        _ => unreachable!("{name}"),
    }
}

fn acmux(name: &str) -> i64 {
    match name {
        "COMBINED" | "LOD_FRACTION" => 0,
        "TEXEL0" => 1,
        "TEXEL1" => 2,
        "PRIMITIVE" => 3,
        "SHADE" => 4,
        "ENVIRONMENT" => 5,
        "PRIM_LOD_FRAC" | "1" => 6,
        "0" => 7,
        _ => unreachable!("{name}"),
    }
}

const G_MOVEMEM: i64 = 0xDC;
const G_MV_LIGHT: i64 = 10;
/// N64_PLAYER_LIGHTS_SEGMENT, N64_LAYER_MODE_SEGMENT and N64_PLAYER_COLORS_SEGMENT (n64/port.h).
const PLAYER_LIGHTS: i64 = 0x0F;
const LAYER_MODE: u32 = 0x0D;
const PLAYER_COLORS: u32 = 0x0E;
const BLENDER_CHANGED_MARK: u32 = 0x424C_4E44;

fn gfx(out: &mut Object, w0: u32, w1: u32) {
    out.word(w0);
    out.word(w1);
}

/// gsDma2p.
fn dma2(out: &mut Object, c: i64, adrs: &Pointer, len: i64, idx: i64, ofs: i64) {
    out.word(shl(c, 24, 8) | shl((len - 1) / 8, 19, 5) | shl(ofs / 8, 8, 8) | shl(idx, 0, 8));
    out.pointer(adrs);
}

fn num_lights(out: &mut Object, n: i64) -> Result<(), String> {
    if !(0..=9).contains(&n) {
        return Err(format!("gsSPNumLights(NUMLIGHTS_{n}), which F3DEX3 hasn't"));
    }
    // gsMoveWd(G_MW_NUMLIGHT, G_MWO_NUMLIGHT, NUML(n))
    gfx(out, 0xDB << 24 | shl(2, 16, 8), (n * 0x10) as u32);
    Ok(())
}

/// gsSPLight, as n64/override/PR/gbi.h has it for F3DEX3: the light count and the directional light (1), or the
/// ambient one (2).
fn light(out: &mut Object, l: &Pointer, n: i64) -> Result<(), String> {
    match n {
        1 => {
            num_lights(out, 1)?;
            dma2(out, G_MOVEMEM, l, 16, G_MV_LIGHT, 0x10);
        }
        2 => dma2(out, G_MOVEMEM, l, 8, G_MV_LIGHT, 0x20),
        _ => return Err(format!("gsSPLight(..., {n}), which the console's microcode hasn't")),
    }
    Ok(())
}

/// N64_PLAYER_LIGHT: a player part's light (or ambient light) in segment N64_PLAYER_LIGHTS_SEGMENT.
fn player_light(part: i64, ambient: bool) -> Pointer {
    Pointer::Word(((PLAYER_LIGHTS << 24) + part * 24 + if ambient { 16 } else { 0 }) as u32)
}

fn other_mode(out: &mut Object, high: bool, shift: i64, n: i64, data: u32) {
    gfx(out, shl(if high { 0xE3 } else { 0xE2 }, 24, 8) | shl(32 - shift - n, 8, 8) | shl(n - 1, 0, 8), data);
}

/// c as the words its macros make.
pub fn encode(c: &Cmd, out: &mut Object) -> Result<(), String> {
    let w1f = |t: &[i64; 3]| shl(t[0] * 2, 16, 8) | shl(t[1] * 2, 8, 8) | shl(t[2] * 2, 0, 8);
    let load_sync = |out: &mut Object| gfx(out, 0xE6 << 24, 0);
    match c {
        Cmd::Vtx { ptr, n, v0 } => {
            out.word(shl(0x01, 24, 8) | shl(*n, 12, 8) | shl(v0 + n, 1, 7));
            out.pointer(ptr);
        }
        Cmd::Tri(tris) if tris.len() == 1 => gfx(out, 0x05 << 24 | w1f(&tris[0]), 0),
        Cmd::Tri(tris) => gfx(out, 0x06 << 24 | w1f(&tris[0]), w1f(&tris[1])),
        Cmd::CopyLight { dst, src } => {
            num_lights(out, 1)?;
            light(out, &player_light((src - 3) / 2, (src - 3) % 2 != 0), *dst)?;
        }
        Cmd::Texture { s, t, level, tile, on } => {
            gfx(out, 0xD7 << 24 | shl(*level, 11, 3) | shl(*tile, 8, 3) | shl(*on, 1, 7), shl(*s, 16, 16) | shl(*t, 0, 16))
        }
        Cmd::Geometry { clear, set } => {
            if *clear != 0 {
                gfx(out, 0xD9 << 24 | (!clear & 0xFF_FFFF), 0);
            }
            if *set != 0 {
                gfx(out, 0xD9 << 24 | 0xFF_FFFF, *set);
            }
        }
        Cmd::NumLights(n) => num_lights(out, *n)?,
        Cmd::MoveWord { index, offset, data } => gfx(out, 0xDB << 24 | shl(*index, 16, 8) | shl(*offset, 0, 16), *data),
        Cmd::Light { ptr, n } => light(out, ptr, *n)?,
        Cmd::Dl { ptr, branch, .. } => {
            out.word(0xDE << 24 | shl(i64::from(*branch), 16, 8));
            out.pointer(ptr);
        }
        Cmd::End => gfx(out, 0xDF << 24, 0),
        Cmd::Cull { first, last } => gfx(out, 0x03 << 24 | shl(first * 2, 0, 16), shl(last * 2, 0, 16)),
        Cmd::OtherMode { high, shift, n, data } => other_mode(out, *high, *shift, *n, *data),
        Cmd::LoadSync => load_sync(out),
        Cmd::PipeSync => gfx(out, 0xE7 << 24, 0),
        Cmd::TileSync => gfx(out, 0xE8 << 24, 0),
        Cmd::LoadTlut { tile, count } => {
            load_sync(out);
            gfx(out, 0xF0 << 24, shl(*tile, 24, 3) | shl(*count, 14, 10));
        }
        Cmd::TileSize(r) | Cmd::LoadTile(r) => {
            let op = if matches!(c, Cmd::TileSize(_)) { 0xF2 } else { 0xF4 };
            if op == 0xF4 {
                load_sync(out);
            }
            gfx(out, op << 24 | shl(r.uls, 12, 12) | shl(r.ult, 0, 12), shl(r.tile, 24, 3) | shl(r.lrs, 12, 12) | shl(r.lrt, 0, 12));
        }
        Cmd::LoadBlock { tile, uls, ult, lrs, dxt } => {
            load_sync(out);
            gfx(out, 0xF3 << 24 | shl(*uls, 12, 12) | shl(*ult, 0, 12), shl(*tile, 24, 3) | shl((*lrs).min(2047), 12, 12) | shl(*dxt, 0, 12));
        }
        Cmd::SetTile(t) => gfx(
            out,
            0xF5 << 24 | shl(t.fmt, 21, 3) | shl(t.siz, 19, 2) | shl(t.line, 9, 9) | shl(t.tmem, 0, 9),
            shl(t.tile, 24, 3)
                | shl(t.palette, 20, 4)
                | shl(t.cmt & 3, 18, 2)
                | shl(t.maskt, 14, 4)
                | shl(t.shiftt, 10, 4)
                | shl(t.cms & 3, 8, 2)
                | shl(t.masks, 4, 4)
                | shl(t.shifts, 0, 4),
        ),
        Cmd::Color { op, rgba } => gfx(out, op << 24, *rgba),
        Cmd::PrimColor { m, l, rgba } => gfx(out, 0xFA << 24 | shl(*m, 8, 8) | shl(*l, 0, 8), u32::from_be_bytes(*rgba)),
        Cmd::Combine(a) => {
            let (cc, ac) = (|i: usize| ccmux(a[i]), |i: usize| acmux(a[i]));
            let c0w0 = shl(cc(0), 20, 4) | shl(cc(2), 15, 5) | shl(ac(4), 12, 3) | shl(ac(6), 9, 3);
            let c1w0 = shl(cc(8), 5, 4) | shl(cc(10), 0, 5);
            let c0w1 = shl(cc(1), 28, 4) | shl(cc(3), 15, 3) | shl(ac(5), 12, 3) | shl(ac(7), 9, 3);
            let c1w1 = shl(cc(9), 24, 4) | shl(ac(12), 21, 3) | shl(ac(14), 18, 3) | shl(cc(11), 6, 3) | shl(ac(13), 3, 3) | shl(ac(15), 0, 3);
            gfx(out, 0xFC << 24 | shl(i64::from(c0w0 | c1w0), 0, 24), c0w1 | c1w1);
        }
        Cmd::Timg { fmt, siz, width, ptr, .. } => {
            out.word(0xFD << 24 | shl(*fmt, 21, 3) | shl(*siz, 19, 2) | shl(width - 1, 0, 12));
            out.pointer(ptr);
        }
        Cmd::Noop => gfx(out, 0xE0 << 24, 0),
        Cmd::LayerMode => gfx(out, 0xDE << 24, LAYER_MODE << 24),
        Cmd::PlayerColor(i) => gfx(out, 0xDE << 24, (PLAYER_COLORS << 24) + *i as u32 * 16),
        Cmd::CopyLightsPlayerPart(part) => {
            light(out, &player_light(*part, false), 1)?;
            light(out, &player_light(*part, true), 2)?;
        }
        Cmd::BlenderPassFirstCycle => {
            // G_BL_CLR_IN 0, G_BL_0 3, G_BL_CLR_IN 0, G_BL_1 2
            for (shift, value) in [(30, 0), (26, 3), (22, 0), (18, 2)] {
                other_mode(out, false, shift, 2, value << shift);
            }
        }
        Cmd::Mark { changed, reach } => gfx(out, 0xE0 << 24 | shl(*reach, 0, 24), if *changed { BLENDER_CHANGED_MARK } else { 0 }),
        Cmd::EnvRgb(_) | Cmd::PPart { .. } | Cmd::Dropped => unreachable!("{c:?} is written as another"),
    }
    Ok(())
}
