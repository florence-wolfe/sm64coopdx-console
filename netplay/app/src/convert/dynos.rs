//! DynOS's model files (a coopdx mod's actors/*.bin, as Character Select's mods ship their characters), as coopdx
//! writes them (data/dynos_bin_*.cpp in this repository) and n64/tools/dynos_to_c.py reads them: a zlib stream of
//! nodes, each display list command as coopdx's PC renderer's F3DEX2 words, pointers as names (and an offset), geo
//! functions as an index into data/dynos_mgr_builtin.cpp's table or a Lua function's name, geo commands as a
//! little-endian PC packs them, and textures as the PNGs they were made from. And those PNGs, read as dynos_to_c.py
//! reads them.

use indexmap::IndexMap;

const FUNC: u32 = 0x434E_5546;
const PNTR: u32 = 0x5254_4E50;
const LUAV: u32 = 0x5641_554C;
const TEXR: u32 = 0x5258_4554;
const T_LIGHT: u8 = 1;
const T_TEXTURE: u8 = 2;
const T_VERTEX: u8 = 3;
const T_DL: u8 = 4;
const T_GEO: u8 = 5;
const T_ANIM: u8 = 8;
const T_ANIM_TABLE: u8 = 9;
const T_GFXDYN: u8 = 10;
const T_COLLISION: u8 = 11;
const T_LEVEL_SCRIPT: u8 = 12;
const T_MACRO: u8 = 13;
const T_TRAJECTORY: u8 = 14;
const T_MOVTEX: u8 = 15;
const T_MOVTEXQC: u8 = 16;
const T_ROOMS: u8 = 17;
const T_LIGHT_T: u8 = 18;
const T_AMBIENT_T: u8 = 19;
const T_TEXLIST: u8 = 20;
const T_LIGHT_0: u8 = 24;
/// A vertex array's first position when its positions are floats (from there on).
const F32_SENTINEL: [i16; 3] = [0x3346, 0x5632, 0x5854];
/// The most a file or a PNG's pixels are let take, uncompressed (a character's are a few MB).
const MOST_BYTES: usize = 64 << 20;

/// A pointer in a node: to a Lua function by its name, to one of the game's by its index in
/// data/dynos_mgr_builtin.cpp's table, or to a node by its name, with an offset (a vertex's index, a light's part).
#[derive(Clone, Debug, PartialEq, Eq, Hash)]
pub enum Ptr {
    Lua(String),
    Func(i32),
    To(String, u32),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub struct Vertex {
    pub pos: [i64; 3],
    pub flag: i16,
    pub st: [i16; 2],
    pub color: [u8; 4],
}

/// A Lights1: its ambient color, its light's color and direction.
pub type Lights = ([u8; 3], [u8; 3], [i8; 3]);

#[derive(Clone)]
pub enum Texture {
    /// Another texture's, by its name.
    Ref(String),
    /// A PNG (empty: a CI texture's palette, which DynOS doesn't keep).
    Png(Vec<u8>),
}

/// One file's nodes, by kind, each by name in the file's order.
#[derive(Clone, Default)]
pub struct Model {
    pub lights: IndexMap<String, Lights>,
    pub lights_t: IndexMap<String, ([u8; 3], [i8; 3])>,
    pub ambients_t: IndexMap<String, [u8; 3]>,
    pub textures: IndexMap<String, Texture>,
    pub texlists: IndexMap<String, Vec<Option<Ptr>>>,
    pub vertices: IndexMap<String, Vec<Vertex>>,
    pub dls: IndexMap<String, Vec<(u32, u32, Option<Ptr>)>>,
    pub geos: IndexMap<String, Vec<(u32, Option<Ptr>)>>,
    pub anims: u32,
    // a level's (levels/*.lvl), which a character's file hasn't: its collision, its macro objects, its objects'
    // paths and its moving textures as the game's 16-bit words, its level scripts' words as its geo layouts', its
    // moving textures' lists (each an id and a pointer) and its rooms
    pub collisions: IndexMap<String, Vec<i16>>,
    pub level_scripts: IndexMap<String, Vec<(u32, Option<Ptr>)>>,
    pub macros: IndexMap<String, Vec<i16>>,
    pub trajectories: IndexMap<String, Vec<i16>>,
    pub movtexs: IndexMap<String, Vec<i16>>,
    pub movtexqcs: IndexMap<String, Vec<(i16, Option<Ptr>)>>,
    pub rooms: IndexMap<String, Vec<u8>>,
}

struct Reader<'a> {
    b: &'a [u8],
    o: usize,
}

impl<'a> Reader<'a> {
    fn take(&mut self, n: usize) -> Result<&'a [u8], String> {
        let bytes = self.b.get(self.o..self.o.saturating_add(n)).ok_or("it ends in the middle of a node")?;
        self.o += n;
        Ok(bytes)
    }

    fn u8(&mut self) -> Result<u8, String> {
        Ok(self.take(1)?[0])
    }

    fn u32(&mut self) -> Result<u32, String> {
        Ok(u32::from_le_bytes(self.take(4)?.try_into().unwrap()))
    }

    fn s32(&mut self) -> Result<i32, String> {
        Ok(self.u32()? as i32)
    }

    /// A count, then that many 16-bit words.
    fn halves(&mut self) -> Result<Vec<i16>, String> {
        let n = self.u32()? as usize;
        Ok(self.take(n.checked_mul(2).ok_or("a count too big")?)?.chunks(2).map(|b| i16::from_le_bytes([b[0], b[1]])).collect())
    }

    /// A name: its length, then its bytes, each a character (Latin-1).
    fn string(&mut self) -> Result<String, String> {
        let n = self.u8()?;
        Ok(self.take(n.into())?.iter().map(|&b| char::from(b)).collect())
    }

    fn pointer(&mut self, value: u32) -> Result<Option<Ptr>, String> {
        Ok(match value {
            LUAV => Some(Ptr::Lua(self.string()?)),
            FUNC => Some(Ptr::Func(self.s32()?)),
            PNTR => {
                let name = self.string()?;
                Some(Ptr::To(name, self.u32()?))
            }
            _ => None,
        })
    }
}

/// zlib's stream, uncompressed: at most `most` bytes, all there are.
pub fn inflate(data: &[u8], most: usize) -> Result<Vec<u8>, String> {
    miniz_oxide::inflate::decompress_to_vec_zlib_with_limit(data, most).map_err(|e| format!("its zlib stream: {e}"))
}

impl Model {
    pub fn read(raw: &[u8]) -> Result<Model, String> {
        let unpacked;
        let raw = if raw.starts_with(b"DYNOSBIN") {
            let size = u64::from_le_bytes(raw.get(8..16).ok_or("its header is cut short")?.try_into().unwrap());
            let size = usize::try_from(size).ok().filter(|&n| n <= MOST_BYTES).ok_or("it's too big")?;
            unpacked = inflate(&raw[16..], size)?;
            if unpacked.len() != size {
                return Err(format!("{} bytes uncompressed, its header says {size}", unpacked.len()));
            }
            &unpacked[..]
        } else {
            raw
        };
        let mut m = Model::default();
        let mut r = Reader { b: raw, o: 0 };
        while r.o < raw.len() {
            let t = r.u8()?;
            match t {
                // Lights1 or Lights0: the ambient light (8 bytes), then the light (16)
                T_LIGHT | T_LIGHT_0 => {
                    let name = r.string()?;
                    let b = r.take(24)?;
                    m.lights.insert(name, ([b[0], b[1], b[2]], [b[8], b[9], b[10]], [b[16] as i8, b[17] as i8, b[18] as i8]));
                }
                T_LIGHT_T => {
                    let name = r.string()?;
                    let b = r.take(12)?;
                    m.lights_t.insert(name, ([b[0], b[1], b[2]], [b[8] as i8, b[9] as i8, b[10] as i8]));
                }
                T_AMBIENT_T => {
                    let name = r.string()?;
                    let b = r.take(8)?;
                    m.ambients_t.insert(name, [b[0], b[1], b[2]]);
                }
                T_TEXTURE => {
                    let name = r.string()?;
                    let mark = r.o;
                    if r.u32()? == TEXR {
                        let target = r.string()?;
                        m.textures.insert(name, Texture::Ref(target));
                        continue;
                    }
                    r.o = mark;
                    let n = usize::try_from(r.s32()?).map_err(|_| format!("{name}: a texture of negative length"))?;
                    m.textures.insert(name, Texture::Png(r.take(n)?.to_vec()));
                }
                T_TEXLIST => {
                    let name = r.string()?;
                    let n = r.u32()?;
                    let mut items = vec![];
                    for _ in 0..n {
                        let value = r.u32()?;
                        items.push(r.pointer(value)?);
                    }
                    m.texlists.insert(name, items);
                }
                T_VERTEX => {
                    let name = r.string()?;
                    let n = r.u32()?;
                    let (mut vtx, mut floats) = (vec![], false);
                    for i in 0..n {
                        let pos = if floats {
                            let b = r.take(12)?;
                            let mut pos = [0; 3];
                            for (k, p) in pos.iter_mut().enumerate() {
                                // Python's round(): to the even one of two as near
                                let f = f64::from(f32::from_le_bytes(b[k * 4..k * 4 + 4].try_into().unwrap())).round_ties_even();
                                if !f.is_finite() {
                                    return Err(format!("{name}: a vertex at {f}"));
                                }
                                *p = f as i64;
                            }
                            pos
                        } else {
                            let b = r.take(6)?;
                            let ob = [0, 2, 4].map(|k| i16::from_le_bytes([b[k], b[k + 1]]));
                            if i == 0 && ob == F32_SENTINEL {
                                r.take(10)?;
                                floats = true;
                                continue;
                            }
                            ob.map(i64::from)
                        };
                        let b = r.take(10)?;
                        let half = |k: usize| i16::from_le_bytes([b[k], b[k + 1]]);
                        vtx.push(Vertex { pos, flag: half(0), st: [half(2), half(4)], color: [b[6], b[7], b[8], b[9]] });
                    }
                    m.vertices.insert(name, vtx);
                }
                T_DL => {
                    let name = r.string()?;
                    let n = r.u32()?;
                    let mut cmds = vec![];
                    for _ in 0..n {
                        let (w0, w1) = (r.u32()?, r.u32()?);
                        cmds.push((w0, w1, r.pointer(w1)?));
                    }
                    m.dls.insert(name, cmds);
                }
                T_GEO => {
                    let name = r.string()?;
                    let n = r.u32()?;
                    let mut words = vec![];
                    for _ in 0..n {
                        let w = r.u32()?;
                        words.push((w, r.pointer(w)?));
                    }
                    m.geos.insert(name, words);
                }
                T_GFXDYN => {
                    r.string()?;
                    r.u32()?;
                    r.u8()?;
                }
                T_COLLISION | T_MACRO | T_TRAJECTORY | T_MOVTEX => {
                    let name = r.string()?;
                    let words = r.halves()?;
                    match t {
                        T_COLLISION => m.collisions.insert(name, words),
                        T_MACRO => m.macros.insert(name, words),
                        T_TRAJECTORY => m.trajectories.insert(name, words),
                        _ => m.movtexs.insert(name, words),
                    };
                }
                T_LEVEL_SCRIPT => {
                    let name = r.string()?;
                    let n = r.u32()?;
                    let mut words = vec![];
                    for _ in 0..n {
                        let w = r.u32()?;
                        words.push((w, r.pointer(w)?));
                    }
                    m.level_scripts.insert(name, words);
                }
                T_MOVTEXQC => {
                    let name = r.string()?;
                    let n = r.u32()?;
                    let mut items = vec![];
                    for _ in 0..n {
                        let b = r.take(2)?;
                        let id = i16::from_le_bytes([b[0], b[1]]);
                        let value = r.u32()?;
                        items.push((id, r.pointer(value)?));
                    }
                    m.movtexqcs.insert(name, items);
                }
                T_ROOMS => {
                    let name = r.string()?;
                    let n = r.u32()? as usize;
                    m.rooms.insert(name, r.take(n)?.to_vec());
                }
                // animations come last; the console's characters have Mario's
                T_ANIM | T_ANIM_TABLE => {
                    m.anims += 1;
                    break;
                }
                _ => return Err(format!("a node of type {t} at byte {}, which this doesn't read", r.o - 1)),
            }
        }
        Ok(m)
    }
}

pub type Rgba = [u8; 4];

/// A PNG's width, height and pixels, not interlaced: 8-bit (what fast64 and DynOS write), 16-bit, the high 8 of each, or of a few bits
/// (a palette's, or grey).
pub fn png_decode(data: &[u8]) -> Result<(usize, usize, Vec<Rgba>), String> {
    if !data.starts_with(b"\x89PNG\r\n\x1a\n") {
        return Err("not a PNG".into());
    }
    let (mut o, mut idat, mut palette, mut trns, mut header) = (8, vec![], None, None, None);
    while o < data.len() {
        let head = data.get(o..o + 8).ok_or("a PNG cut short")?;
        let n = u32::from_be_bytes(head[0..4].try_into().unwrap()) as usize;
        let body = data.get(o + 8..).ok_or("a PNG cut short")?;
        let body = &body[..n.min(body.len())];
        o = o.saturating_add(12).saturating_add(n);
        match &head[4..8] {
            b"IHDR" => header = Some(body.get(..13).ok_or("a PNG's header cut short")?.to_vec()),
            b"PLTE" => palette = Some(body.chunks(3).map(|c| [c[0], c.get(1).copied().unwrap_or(0), c.get(2).copied().unwrap_or(0)]).collect::<Vec<_>>()),
            b"tRNS" => trns = Some(body.to_vec()),
            b"IDAT" => idat.extend_from_slice(body),
            b"IEND" => break, // (some have a byte or two after it)
            _ => {}
        }
    }
    let h = header.ok_or("a PNG with no header")?;
    let (w, hgt) = (u32::from_be_bytes(h[0..4].try_into().unwrap()) as usize, u32::from_be_bytes(h[4..8].try_into().unwrap()) as usize);
    let (depth, ctype, interlace) = (h[8], h[9], h[12]);
    if !(matches!(depth, 8 | 16) || matches!((depth, ctype), (1 | 2 | 4, 0 | 3))) || interlace != 0 {
        return Err(format!("a PNG of depth {depth}, interlace {interlace}"));
    }
    let channels = match ctype {
        0 | 3 => 1,
        2 => 3,
        4 => 2,
        6 => 4,
        _ => return Err(format!("a PNG of color type {ctype}")),
    };
    if w.saturating_mul(hgt) > MOST_BYTES / 4 {
        return Err(format!("a {w}x{hgt} PNG, too big"));
    }
    let bytes = usize::from(depth / 8).max(1);
    let channels = channels * bytes; // (a pixel's bytes, till they're its channels below)
    let stride = if depth < 8 { (w * usize::from(depth)).div_ceil(8) } else { w * channels };
    let raw = inflate(&idat, (stride + 1) * hgt)?;
    let mut rows: Vec<Vec<u8>> = vec![];
    let mut prev = vec![0u8; stride];
    for y in 0..hgt {
        let f = *raw.get(y * (stride + 1)).ok_or("a PNG's pixels cut short")?;
        let mut line = raw.get(y * (stride + 1) + 1..(y + 1) * (stride + 1)).ok_or("a PNG's pixels cut short")?.to_vec();
        for i in 0..stride {
            let a = if i >= channels { line[i - channels] } else { 0 };
            let (b, c) = (prev[i], if i >= channels { prev[i - channels] } else { 0 });
            let (ai, bi, ci) = (i32::from(a), i32::from(b), i32::from(c));
            line[i] = line[i].wrapping_add(match f {
                1 => a,
                2 => b,
                3 => ((ai + bi) / 2) as u8,
                4 => {
                    let p = ai + bi - ci;
                    let (pa, pb, pc) = ((p - ai).abs(), (p - bi).abs(), (p - ci).abs());
                    if pa <= pb && pa <= pc { a } else if pb <= pc { b } else { c }
                }
                _ => 0,
            });
        }
        prev = line.clone();
        if depth < 8 {
            let most = (1u16 << depth) - 1;
            let bits = |x: usize| u16::from(line[x * usize::from(depth) / 8] >> (8 - usize::from(depth) - x * usize::from(depth) % 8)) & most;
            line = (0..w).map(|x| if ctype == 3 { bits(x) as u8 } else { (bits(x) * 255 / most) as u8 }).collect();
        }
        rows.push(line);
    }
    let mut px = Vec::with_capacity(w * hgt);
    for line in &rows {
        for x in 0..w {
            let p: Vec<u8> = line[x * channels..(x + 1) * channels].iter().step_by(bytes).copied().collect();
            px.push(match ctype {
                0 => [p[0], p[0], p[0], 255],
                2 => [p[0], p[1], p[2], 255],
                3 => {
                    let c = palette.as_ref().and_then(|pal| pal.get(usize::from(p[0]))).ok_or("a PNG's pixel past its palette")?;
                    let alpha = trns.as_ref().and_then(|t| t.get(usize::from(p[0])).copied()).unwrap_or(255);
                    [c[0], c[1], c[2], alpha]
                }
                4 => [p[0], p[0], p[0], p[1]],
                _ => [p[0], p[1], p[2], p[3]],
            });
        }
    }
    Ok((w, hgt, px))
}
