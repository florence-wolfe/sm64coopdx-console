//! A mod's textures (its textures/*.tex, DynOS's: a name and the PNG it was made from) as the console's HUD draws them
//! (n64/src/mod_assets.c): each in cells that TMEM takes, which stay in the cartridge until one's drawn. A picture's
//! texels are a byte, one of its palette's 256 colors; what's white with soft edges (a font, a circle) is a mask, its
//! alpha only, in the color it's drawn with. The console's screen is 320x240, so the big ones are made smaller; scripts
//! are told the size they had, which is what they place and scale them by.

use super::dynos::{self, png_decode, Model, Rgba};
use super::model::{quantize, rgba16};
use super::source::Source;
use indexmap::IndexMap;

/// How a texture's texels are (n64/lua/laotmod.h's LAOT_PICTURE and on).
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Kind {
    /// a palette of 256 RGBA16 colors, then a byte a texel
    Picture = 0,
    /// a byte of alpha a texel
    Mask = 1,
    /// four bits
    Mask4 = 2,
}

pub struct Texture {
    pub name: String,
    /// as its mod has it
    pub width: usize,
    pub height: usize,
    /// and here
    pub w: usize,
    pub h: usize,
    pub kind: Kind,
    /// each cell's texels
    pub cell: (usize, usize),
    /// its place among the mod's assets
    pub at: usize,
}

/// A cell's bytes: half of TMEM, the other half a palette's.
const CELL: usize = 2048;
/// The most texels a texture has here: a small one's (128x128 or less, as its mod has it), a big one's, and a big mask's
/// (a font's sheet, whose glyphs are small).
const SMALL: usize = 64 * 64;
const BIG: usize = 128 * 128;
const SHEET: usize = 256 * 256;

/// Half the size, each texel the mean of four, by their alpha (what's clear has no color to give).
fn half(w: usize, h: usize, px: &[Rgba]) -> (usize, usize, Vec<Rgba>) {
    let (w2, h2) = (w.div_ceil(2), h.div_ceil(2));
    let texel = |x: usize, y: usize| px[y.min(h - 1) * w + x.min(w - 1)];
    let mut out = Vec::with_capacity(w2 * h2);
    for y in 0..h2 {
        for x in 0..w2 {
            let four = [texel(2 * x, 2 * y), texel(2 * x + 1, 2 * y), texel(2 * x, 2 * y + 1), texel(2 * x + 1, 2 * y + 1)];
            let alpha: u32 = four.iter().map(|p| u32::from(p[3])).sum();
            let mean = |c: usize| match alpha {
                0 => (four.iter().map(|p| u32::from(p[c])).sum::<u32>() + 2) / 4,
                _ => (four.iter().map(|p| u32::from(p[c]) * u32::from(p[3])).sum::<u32>() + alpha / 2) / alpha,
            };
            out.push([mean(0) as u8, mean(1) as u8, mean(2) as u8, ((alpha + 2) / 4) as u8]);
        }
    }
    (w2, h2, out)
}

/// Whether it's a mask: grey, with soft edges or nothing but white.
fn is_mask(px: &[Rgba]) -> bool {
    let mut seen = px.iter().filter(|p| p[3] > 8);
    let grey = seen.clone().all(|p| p[0].abs_diff(p[1]) <= 8 && p[1].abs_diff(p[2]) <= 8 && p[0].abs_diff(p[2]) <= 8);
    let soft = px.iter().filter(|p| (9..247).contains(&p[3])).count() * 50 > px.len();
    grey && (soft || (px.iter().any(|p| p[3] <= 8) && seen.all(|p| p[0] >= 247)))
}

/// A texture's cells (and its palette before them), as the console's row says.
fn convert(name: String, png: &[u8], at: usize) -> Result<(Texture, Vec<u8>), String> {
    let (width, height, mut px) = png_decode(png)?;
    if width == 0 || height == 0 || width > 1024 || height > 1024 {
        return Err(format!("{width}x{height}, which the console can't have"));
    }
    let (mut w, mut h) = (width, height);
    let mask = is_mask(&px);
    let (small, sheet) = (w * h <= BIG, mask && w * h > SHEET);
    let most = if small { SMALL } else if sheet { SHEET } else if mask { SMALL } else { BIG };
    while w * h > most {
        (w, h, px) = half(w, h, &px);
    }
    let kind = if sheet { Kind::Mask4 } else if mask { Kind::Mask } else { Kind::Picture };
    let bits = if kind == Kind::Mask4 { 4 } else { 8 };
    let cw = w.next_multiple_of(8).min(64);
    let ch = h.min(CELL * 8 / bits / cw).min(128);
    let mut out = vec![];
    let mut index = vec![]; // each texel's byte
    if mask {
        index.extend(px.iter().map(|p| (u32::from(p[3]) * u32::from(p[0].max(p[1]).max(p[2])) / 255) as u8));
    } else {
        let colors: Vec<u16> = px.iter().map(|p| if p[3] < 128 { 0 } else { rgba16(&[p[0], p[1], p[2], 255]) }).collect();
        let mut counts: IndexMap<u16, usize> = IndexMap::new();
        colors.iter().for_each(|&c| *counts.entry(c).or_default() += 1);
        let few = if counts.len() > 256 { quantize(&counts, 256) } else { counts.keys().map(|&c| (c, c)).collect() };
        let mut palette: IndexMap<u16, ()> = IndexMap::new();
        for c in &colors {
            index.push(palette.insert_full(few[c], ()).0 as u8);
        }
        out.extend(palette.keys().flat_map(|c| c.to_be_bytes()));
        out.resize(512, 0);
    }
    let texel = |x: usize, y: usize| index[y.min(h - 1) * w + x.min(w - 1)];
    for y in (0..h).step_by(ch) {
        for x in (0..w).step_by(cw) {
            let cell = (y..y + ch).flat_map(|v| (x..x + cw).map(move |u| (u, v))).map(|(u, v)| texel(u, v));
            match kind {
                Kind::Mask4 => {
                    let cell: Vec<u8> = cell.map(|a| ((u32::from(a) * 15 + 127) / 255) as u8).collect();
                    out.extend(cell.chunks(2).map(|p| p[0] << 4 | p[1]));
                }
                _ => out.extend(cell),
            }
        }
    }
    out.resize(out.len().next_multiple_of(16), 0);
    Ok((Texture { name, width, height, w, h, kind, cell: (cw, ch), at }, out))
}

/// The mod's textures by their names, as the console looks for them, their bytes, and what was left out.
pub fn textures(source: &Source) -> (Vec<Texture>, Vec<u8>, Vec<String>) {
    let (mut found, mut data, mut issues): (Vec<Texture>, Vec<u8>, Vec<String>) = (vec![], vec![], vec![]);
    for path in source.paths().into_iter().filter(|p| p.starts_with("textures/") && p.ends_with(".tex")) {
        let read = source.read(&path).unwrap_or_else(|| Err("it's gone".into())).and_then(|raw| Model::read(&raw));
        let made = read.and_then(|m| {
            let Some((name, dynos::Texture::Png(png))) = m.textures.into_iter().next() else { return Err("no texture in it".into()) };
            if found.iter().any(|t| t.name == name) {
                return Err(format!("another {name}"));
            }
            convert(name, &png, data.len())
        });
        match made {
            Ok((texture, bytes)) => {
                data.extend(bytes);
                found.push(texture);
            }
            Err(e) => issues.push(format!("{path}: {e}")),
        }
    }
    found.sort_by(|a, b| a.name.as_bytes().cmp(b.name.as_bytes()));
    (found, data, issues)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A PNG of the pixels, uncompressed.
    fn png(w: usize, h: usize, pixel: impl Fn(usize, usize) -> Rgba) -> Vec<u8> {
        let chunk = |kind: &[u8], data: &[u8]| {
            let body = [kind, data].concat();
            [&(data.len() as u32).to_be_bytes()[..], &body, &crate::packs::crc32(&[&body]).to_be_bytes()].concat()
        };
        let rows: Vec<u8> = (0..h).flat_map(|y| std::iter::once(0).chain((0..w).flat_map(|x| pixel(x, y)).collect::<Vec<_>>())).collect();
        let head = [&(w as u32).to_be_bytes()[..], &(h as u32).to_be_bytes(), &[8, 6, 0, 0, 0]].concat();
        let body = miniz_oxide::deflate::compress_to_vec_zlib(&rows, 1);
        [&b"\x89PNG\r\n\x1a\n"[..], &chunk(b"IHDR", &head), &chunk(b"IDAT", &body), &chunk(b"IEND", b"")].concat()
    }

    #[test]
    fn a_png_ends_where_it_says_whatever_is_after_it() {
        let mut data = png(2, 1, |x, _| [x as u8, 2, 3, 255]);
        data.extend([0, 0]); // (as some mods' have)
        assert_eq!(png_decode(&data), Ok((2, 1, vec![[0, 2, 3, 255], [1, 2, 3, 255]])));
    }

    /// A texel as the console draws it, from its cell: its RGBA16 color, or a mask's alpha.
    fn texel(t: &Texture, data: &[u8], x: usize, y: usize) -> u16 {
        let ((cw, ch), columns) = (t.cell, t.w.div_ceil(t.cell.0));
        let (cell, at) = (y / ch * columns + x / cw, y % ch * cw + x % cw);
        match t.kind {
            Kind::Picture => {
                let i = usize::from(data[512 + cell * cw * ch + at]);
                u16::from_be_bytes([data[2 * i], data[2 * i + 1]])
            }
            Kind::Mask => u16::from(data[cell * cw * ch + at]),
            Kind::Mask4 => u16::from(data[(cell * cw * ch + at) / 2] >> (4 * (1 - at % 2)) & 15),
        }
    }

    #[test]
    fn a_small_picture_is_as_it_was() {
        let color = |x: usize, y: usize| if x == 40 { [9, 9, 9, 0] } else { [(x / 8 * 32) as u8, (y / 8 * 32) as u8, 255, 255] };
        let (t, data) = convert("p".into(), &png(64, 64, color), 0).unwrap();
        assert_eq!((t.width, t.w, t.h, t.kind, t.cell), (64, 64, 64, Kind::Picture, (64, 32)));
        assert_eq!(data.len(), 512 + 64 * 64);
        for (x, y) in (0..64).flat_map(|x| (0..64).map(move |y| (x, y))) {
            let c = color(x, y);
            assert_eq!(texel(&t, &data, x, y), if c[3] == 0 { 0 } else { rgba16(&c) }, "at {x}, {y}");
        }
    }

    #[test]
    fn a_big_one_is_smaller_and_its_size_kept() {
        // a wide one: two cells across, each half its own
        let (t, data) = convert("p".into(), &png(512, 256, |x, _| if x < 256 { [255, 0, 0, 255] } else { [0, 0, 255, 255] }), 32).unwrap();
        assert_eq!((t.width, t.height, t.w, t.h, t.cell, t.at), (512, 256, 128, 64, (64, 32), 32));
        assert_eq!((texel(&t, &data, 63, 40), texel(&t, &data, 64, 40)), (0xF801, 0x003F));
        // and what's clear gives its color to nothing beside it
        let (t, data) = convert("p".into(), &png(128, 128, |x, _| if x % 4 < 3 { [200, 100, 0, 255] } else { [0, 0, 0, 0] }), 0).unwrap();
        assert_eq!((t.w, texel(&t, &data, 1, 0)), (64, rgba16(&[200, 100, 0, 255])));
    }

    #[test]
    fn what_is_white_with_soft_edges_is_a_mask() {
        let soft = |x: usize, _| [255, 255, 255, (x * 4 % 256) as u8];
        let (t, data) = convert("m".into(), &png(64, 64, soft), 0).unwrap();
        assert_eq!((t.kind, data.len(), texel(&t, &data, 33, 63)), (Kind::Mask, 64 * 64, 132));
        let (t, data) = convert("font".into(), &png(512, 512, |x, y| [255, 255, 255, if (x / 64 + y / 64) % 2 == 0 { 255 } else { (x % 16) as u8 }]), 0).unwrap();
        assert_eq!((t.kind, t.w, t.cell, data.len()), (Kind::Mask4, 256, (64, 64), 256 * 128));
        assert_eq!((texel(&t, &data, 5, 5), texel(&t, &data, 40, 5)), (15, 0));
        assert!(convert("grey".into(), &png(64, 64, |x, _| [x as u8, x as u8, x as u8, 255]), 0).unwrap().0.kind == Kind::Picture);
    }
}
