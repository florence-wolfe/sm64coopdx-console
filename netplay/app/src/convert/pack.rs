//! Characters as a pack file (n64/src/characters.h's struct N64PackHeader and N64CharacterAsset), as
//! n64/tools/characters.py's pack writes one: its header, a row for each character, the names of the game's functions
//! their blocks use, their icons, and from a multiple of 16 on their blocks and their voices' ADPCM; then an end mark.

use super::block::Block;
use super::dynos::Ptr;
use super::model::geo_length;
use super::voice;
use std::collections::{HashMap, HashSet};

const TOOL: &str = include_str!("../../../../n64/tools/characters.py");
const MAGIC: &[u8; 8] = b"N64CPACK";
const HEADER: usize = 32;
const ROW: usize = 136;
/// A level's row (struct N64LevelAsset), after the characters'.
pub const LEVEL_ROW: usize = 72;
/// struct N64ModAsset
const MOD_ROW: usize = 56;
const CHECKSUM: usize = 24;
/// F3DEX3's vertex buffer, what the packs' display lists are for (the release's microcode).
const VERTEX_BUFFER: u32 = 56;

/// A character converted, as the pack takes it.
pub struct Converted {
    pub name: String,
    /// The coopdx character it plays as (CT_*).
    pub base: u8,
    pub block: Block,
    /// Its Lua functions (the game stands in for those its block uses).
    pub lua: Vec<String>,
    /// Its geo layouts' names: its body's, then its caps' (normal, metal, wing, metal wing).
    pub geos: [Option<String>; 5],
    pub palette: Option<[u32; 8]>,
    /// Its life icon, 16x16 RGBA16.
    pub icon: Option<Vec<u8>>,
    /// Its voices' ADPCM (voice.rs's bank), and the CharacterSounds they're for, a bit each.
    pub voices: (Vec<u8>, u64),
}

impl Converted {
    /// Its graph nodes' bytes (graph_nodes).
    pub fn graph_nodes(&self) -> Result<u32, String> {
        let geos: Vec<u32> = self.geos.iter().map(|g| self.symbol(g)).collect::<Result<_, _>>()?;
        graph_nodes(&self.block.data, &geos)
    }

    /// A symbol's offset in its block's data (None: 0).
    fn symbol(&self, name: &Option<String>) -> Result<u32, String> {
        name.as_ref().map_or(Ok(0), |n| self.block.symbols.get(n).copied().ok_or(format!("{}: no {n}", self.name)))
    }
}

/// characters.py's list of a name (`NAME = [...]`) and number (`NAME = N`).
/// The names of the game's characters' and levels' blocks may use (characters.py's EXPORTS).
pub fn exports() -> Vec<&'static str> {
    tool_list("EXPORTS")
}

/// And what a level's may have besides, by its name (n64/tools/builtin_names.py, which has them from the same places).
fn builtins() -> HashSet<&'static str> {
    let builtin = include_str!("../../../../data/dynos_mgr_builtin.cpp");
    let listed = |text: &'static str, before: &'static str| text.split(before).skip(1).map(|s| s[..s.find(|c: char| !(c.is_ascii_alphanumeric() || c == '_')).unwrap_or(s.len())].trim());
    let tables = ["ScriptPtrs", "Actors", "LvlMacros", "LvlGeos", "Cols", "Funcs"].iter().flat_map(|table| {
        let body = &builtin[builtin.find(&format!("sDynosBuiltin{table}[] = {{")).unwrap()..];
        let body = &body[..body.find("\n};").unwrap()];
        listed(body, "define_builtin(").chain(listed(body, "define_builtin_ptr(")).chain(listed(body, "define_builtin_function("))
    });
    tables.chain(listed(include_str!("../../../../data/behavior_table.c"), "BHV_ENTRY(")).collect()
}

fn tool_list(name: &str) -> Vec<&'static str> {
    let at = TOOL.find(&format!("\n{name} = [")).unwrap();
    let list = &TOOL[at..at + TOOL[at..].find(']').unwrap()];
    list.split('"').skip(1).step_by(2).collect()
}

fn tool_number(name: &str) -> u32 {
    let at = TOOL.find(&format!("\n{name} = ")).unwrap() + name.len() + 4;
    TOOL[at..].split(|c: char| !c.is_ascii_digit()).next().unwrap().parse().unwrap()
}

/// characters.py's GRAPH_NODES, each geo command's (by its first byte) graph node's bytes on the console, and its
/// GRAPH_NODE_SCALE_XYZ's, a scale command's with three scales.
fn tool_graph_nodes() -> (HashMap<u32, u32>, u32) {
    let size = |entry: &str| -> u32 { entry.split(", ").nth(1).unwrap().trim_end_matches(|c: char| !c.is_ascii_digit()).parse().unwrap() };
    let at = TOOL.find("\nGRAPH_NODES = {").unwrap();
    let nodes = TOOL[at..at + TOOL[at..].find('}').unwrap()].split("0x").skip(1).map(|e| (u32::from_str_radix(&e[..2], 16).unwrap(), size(e)));
    let at = TOOL.find("\nGRAPH_NODE_SCALE_XYZ = (").unwrap();
    (nodes.collect(), size(&TOOL[at..at + TOOL[at..].find(')').unwrap() + 1]))
}

/// The bytes the graph nodes a block's geo layouts make take after its data, rounded up to 16 (the room the game
/// makes for them, n64/src/characters.c; characters.py's graph_nodes): its body's and its caps' (geos, offsets in
/// data, a cap it hasn't 0), each branch followed, as the game makes them.
pub fn graph_nodes(data: &[u8], geos: &[u32]) -> Result<u32, String> {
    let (nodes, xyz) = tool_graph_nodes();
    // each command's words as geo_length reads them (DynOS's, a command's first byte the low one); a pointer the
    // console's
    let words: Vec<(u32, Option<Ptr>)> = data.chunks_exact(4).map(|w| (u32::from_le_bytes(w.try_into().unwrap()), None)).collect();
    let word = |i: usize| words.get(i).map(|w| w.0).ok_or("a geo layout past its block's end");
    let mut total = 0;
    for (k, &g) in geos.iter().enumerate() {
        if k > 0 && g == 0 {
            continue;
        }
        let (mut i, mut back, mut steps) = (g as usize / 4, vec![], 0);
        loop {
            steps += 1;
            if steps > words.len() {
                return Err(format!("geo layout {g:#x}: branches in a loop"));
            }
            let (op, b) = (word(i)? & 255, (word(i)? >> 8) & 255);
            match op {
                // a branch, and back after it (GEO_BRANCH's 1, GEO_BRANCH_AND_LINK)
                0x00 | 0x02 => {
                    if op == 0x00 || b == 1 {
                        back.push(i + 2);
                    }
                    i = word(i + 1)?.swap_bytes() as usize / 4;
                }
                0x01 | 0x03 => match back.pop() {
                    Some(r) => i = r,
                    None => break,
                },
                _ => {
                    let node = if op == 0x1D && b & 0x40 != 0 { Some(xyz) } else { nodes.get(&op).copied() };
                    total += node.unwrap_or(0).next_multiple_of(8);
                    i += geo_length(&words, i)?;
                }
            }
        }
    }
    Ok(total.next_multiple_of(16))
}

/// What a pack and the game reading it must have been made alike in (gN64PackAbi): characters.py's pack_abi, the
/// CRC-32 of the text Python writes of its format, the vertex buffer and the voices' sound ids.
pub fn abi() -> u32 {
    let (ids, count) = voice::voice_ids();
    let ids: Vec<String> = ids.iter().map(|(name, id)| format!("('{name}', {id})")).collect();
    let text = format!("({}, {VERTEX_BUFFER}, [{}], {count})", tool_number("PACK_FORMAT"), ids.join(", "));
    crate::packs::crc32(&[text.as_bytes()])
}

pub fn pack(characters: &[Converted], levels: &[super::level::Level], mods: &[super::code::Code], paged: &[super::code::Paged]) -> Result<Vec<u8>, String> {
    let exports = tool_list("EXPORTS");
    let mut blob = vec![];
    let mut rows: Vec<Vec<u8>> = vec![];
    let mut imports: Vec<String> = vec![];
    let mut icons: Vec<&[u8]> = vec![];
    let mut fixups = vec![]; // each row's: its icon (an index into icons), its voices (in blob)
    let mut placed: Vec<(&[u8], usize)> = vec![];
    let mut voiced = vec![];
    for c in characters {
        let name = c.name.as_bytes();
        if name.len() > 31 {
            return Err(format!("{}: a name longer than a row's 31 bytes", c.name));
        }
        let b = &c.block;
        let offset = blob.len();
        blob.extend(&b.data);
        for r in &b.relocs {
            blob.extend(r.to_be_bytes());
        }
        for (off, symbol) in &b.imports {
            if !exports.contains(&symbol.as_str()) && !c.lua.contains(symbol) {
                return Err(format!("{}: it uses {symbol}, which is neither the game's to give nor its mod's Lua", c.name));
            }
            let index = imports.iter().position(|n| n == symbol).unwrap_or_else(|| {
                imports.push(symbol.clone());
                imports.len() - 1
            });
            blob.extend(off.to_be_bytes());
            blob.extend((index as u16).to_be_bytes());
            blob.extend([0, 0]);
        }
        blob.resize(blob.len().next_multiple_of(16), 0);
        let mut row = vec![0; 32];
        row[..name.len()].copy_from_slice(name);
        row.push(0); // character: a mod's take the game's next
        row.push(c.base);
        row.extend(0u16.to_be_bytes());
        row.extend((offset as u32).to_be_bytes()); // its place, past the head (below)
        row.extend((b.data.len() as u32).to_be_bytes());
        row.extend((b.relocs.len() as u16).to_be_bytes());
        row.extend((b.imports.len() as u16).to_be_bytes());
        for g in &c.geos {
            row.extend(c.symbol(g)?.to_be_bytes());
        }
        row.extend([0; 8]); // its cap enemies': Mario's
        row.extend(b.symbols.get("n64_color_sites").copied().unwrap_or(0).to_be_bytes());
        row.extend([u8::from(c.palette.is_some()), 0]);
        let nodes = u16::try_from(c.graph_nodes()? / 16).map_err(|_| format!("{}: graph nodes past a row's count of them", c.name))?;
        row.extend(nodes.to_be_bytes());
        for rgb in c.palette.unwrap_or_default() {
            row.extend(rgb.to_be_bytes());
        }
        let icon = c.icon.as_ref().map(|icon| {
            icons.push(icon);
            icons.len() - 1
        });
        row.extend([0; 4]); // its icon's place in the head (below)
        row.extend(b.symbols.get("n64_voice_bank").copied().unwrap_or(0).to_be_bytes());
        row.extend([0; 4]); // its voices' place (below)
        let kinds = c.voices.1;
        row.extend(kinds.to_be_bytes());
        debug_assert_eq!(row.len(), ROW);
        rows.push(row);
        fixups.push(icon);
        voiced.push(&c.voices.0[..]);
    }
    // each character's voices' ADPCM once (two characters may have the same)
    let mut voice_at = vec![];
    for data in voiced {
        let at = match placed.iter().find(|p| p.0 == data) {
            Some(p) => p.1,
            None => {
                placed.push((data, blob.len()));
                blob.extend(data);
                blob.len() - data.len()
            }
        };
        voice_at.push(at);
    }
    blob.resize(blob.len().next_multiple_of(16), 0);
    // each level's block, as a character's, and its row: its name, its block's place, sizes and tables, its script
    let mut level_rows: Vec<Vec<u8>> = vec![];
    let builtins = builtins();
    for l in levels {
        let name = l.name.as_bytes();
        if name.len() > 31 {
            return Err(format!("{}: a name longer than a row's 31 bytes", l.name));
        }
        let b = &l.block;
        let offset = blob.len();
        // its block, and what its areas have of their own (level.rs has their places)
        for b in [b].into_iter().chain(&l.parts) {
            blob.extend(&b.data);
            for r in &b.relocs {
                blob.extend(r.to_be_bytes());
            }
            for (off, symbol) in &b.imports {
                let symbol = &match symbol.as_str() {
                    s if exports.contains(&s) => s.to_string(),
                    s if builtins.contains(s) || s.contains("SegmentRom") => format!("@{s}"),
                    _ => return Err(format!("{}: it uses {symbol}, which isn't the game's to give", l.name)),
                };
                let index = imports.iter().position(|n| n == symbol).unwrap_or_else(|| {
                    imports.push(symbol.clone());
                    imports.len() - 1
                });
                blob.extend(off.to_be_bytes());
                blob.extend((index as u16).to_be_bytes());
                blob.extend([0, 0]);
            }
            blob.resize(blob.len().next_multiple_of(16), 0);
        }
        let mut row = vec![0; 32];
        row[..name.len()].copy_from_slice(name);
        row.extend((offset as u32).to_be_bytes()); // its place, past the head (below)
        row.extend((b.data.len() as u32).to_be_bytes());
        row.extend((b.relocs.len() as u16).to_be_bytes());
        row.extend((b.imports.len() as u16).to_be_bytes());
        row.extend([0, 0]); // its first import (the game's)
        row.extend([l.cells, l.cell_shift]);
        row.extend(l.script.to_be_bytes());
        row.extend(l.segments.to_be_bytes());
        row.extend(l.surfaces.to_be_bytes());
        row.extend(l.nodes.to_be_bytes());
        row.extend(l.areas.to_be_bytes());
        row.extend(l.quads.to_be_bytes());
        row.extend([l.instead, 0, 0, 0]);
        debug_assert_eq!(row.len(), LEVEL_ROW);
        level_rows.push(row);
    }
    // each mod's block, its code and data then its relocations (each its place, what it points to, its addend; n64/src/
    // characters.h's struct N64CodeReloc), and its row: its name, its block's place and sizes, its struct BuiltinMod
    let mut mod_rows: Vec<Vec<u8>> = vec![];
    let code_exports: Vec<&str> = super::code::exports().collect();
    for m in mods {
        let name = m.name.as_bytes();
        if name.len() > 31 {
            return Err(format!("{}: a name longer than a row's 31 bytes", m.name));
        }
        if m.data.len() % 16 != 0 {
            return Err(format!("{}: its data not a multiple of 16 bytes", m.name));
        }
        let offset = blob.len();
        blob.extend(&m.data);
        for r in &m.relocs {
            let symbol = match &r.symbol {
                None => u32::MAX, // N64_RELOC_SELF
                Some(symbol) => {
                    if !code_exports.contains(&symbol.as_str()) {
                        return Err(format!("{}: it uses {symbol}, which isn't the game's to give", m.name));
                    }
                    imports.iter().position(|n| n == symbol).unwrap_or_else(|| {
                        imports.push(symbol.clone());
                        imports.len() - 1
                    }) as u32
                }
            };
            blob.extend((r.offset | (r.kind as u32) << 30).to_be_bytes());
            blob.extend(symbol.to_be_bytes());
            blob.extend(r.addend.to_be_bytes());
        }
        blob.resize(blob.len().next_multiple_of(16), 0);
        let mut row = vec![0; 32];
        row[..name.len()].copy_from_slice(name);
        row.extend((offset as u32).to_be_bytes()); // its place, past the head (below)
        row.extend((m.data.len() as u32).to_be_bytes());
        row.extend(m.bss.to_be_bytes());
        row.extend((m.relocs.len() as u32).to_be_bytes());
        row.extend(m.module.to_be_bytes());
        row.extend([0; 4]); // read into the heap
        debug_assert_eq!(row.len(), MOD_ROW);
        mod_rows.push(row);
    }
    // each compiled Lua mod's block, its code then where its pages have addresses (code.rs's Paged), and its row
    for m in paged {
        let name = m.name.as_bytes();
        if name.len() > 31 {
            return Err(format!("{}: a name longer than a row's 31 bytes", m.name));
        }
        let offset = blob.len();
        blob.extend(&m.data);
        for f in &m.fixes {
            blob.extend(f.to_be_bytes());
        }
        blob.resize(blob.len().next_multiple_of(16), 0);
        let assets = blob.len();
        blob.extend(&m.assets);
        // (a name the game hasn't is a geo function of its Lua's: the game says which it has as it starts)
        for (at, symbol) in &m.asset_imports {
            let index = imports.iter().position(|n| n == symbol).unwrap_or_else(|| {
                imports.push(symbol.clone());
                imports.len() - 1
            });
            blob[assets + at..assets + at + 2].copy_from_slice(&(index as u16).to_be_bytes());
        }
        blob.resize(blob.len().next_multiple_of(16), 0);
        let mut row = vec![0; 32];
        row[..name.len()].copy_from_slice(name);
        row.extend((offset as u32).to_be_bytes()); // its place, past the head (below)
        row.extend((m.data.len() as u32).to_be_bytes());
        row.extend((m.assets.len().next_multiple_of(16) as u32).to_be_bytes()); // no zeroed bytes: its assets'
        row.extend((m.fixes.len() as u32).to_be_bytes());
        row.extend(m.module.to_be_bytes());
        row.extend((1 + u32::from(m.moves)).to_be_bytes()); // paged
        debug_assert_eq!(row.len(), MOD_ROW);
        mod_rows.push(row);
    }
    // the places, now that the head's size is known
    let names: Vec<u8> = imports.iter().flat_map(|n| n.bytes().chain([0])).collect();
    let icons_at = HEADER + ROW * rows.len() + LEVEL_ROW * level_rows.len() + MOD_ROW * mod_rows.len() + names.len();
    let head = (icons_at + 512 * icons.len()).next_multiple_of(16);
    let abi = abi();
    let mut body = vec![];
    body.extend(MAGIC);
    body.extend(((head + blob.len()) as u32).to_be_bytes());
    body.extend(abi.to_be_bytes());
    body.extend((head as u32).to_be_bytes());
    body.extend((rows.len() as u16).to_be_bytes());
    body.extend((imports.len() as u16).to_be_bytes());
    body.extend([0; 4]); // its checksum (below)
    body.extend((level_rows.len() as u16).to_be_bytes());
    body.extend((mod_rows.len() as u16).to_be_bytes());
    for (i, mut row) in rows.into_iter().enumerate() {
        let word = |row: &mut Vec<u8>, at: usize, v: u32| row[at..at + 4].copy_from_slice(&v.to_be_bytes());
        let offset = u32::from_be_bytes(row[36..40].try_into().unwrap());
        word(&mut row, 36, offset + head as u32);
        word(&mut row, 116, fixups[i].map_or(0, |k| (icons_at + 512 * k) as u32));
        word(&mut row, 124, (head + voice_at[i]) as u32);
        body.extend(row);
    }
    for mut row in level_rows.into_iter().chain(mod_rows) {
        let offset = u32::from_be_bytes(row[32..36].try_into().unwrap());
        row[32..36].copy_from_slice(&(offset + head as u32).to_be_bytes());
        body.extend(row);
    }
    body.extend(names);
    for icon in icons {
        body.extend(icon);
    }
    body.resize(head, 0);
    body.extend(blob);
    let checksum = crate::packs::crc32(&[&body]);
    body[CHECKSUM..CHECKSUM + 4].copy_from_slice(&checksum.to_be_bytes());
    // the end mark
    body.extend(MAGIC);
    body.extend([0; 4]);
    body.extend(abi.to_be_bytes());
    body.extend([0; 16]);
    Ok(body)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn graph_nodes_are_those_each_geo_layout_makes_its_branches_followed() {
        let words: [u32; 19] = [
            // 0: a part, an animated part's node (40 bytes), and back
            0x1300_0000, 0, 0, 0x0300_0000,
            // 4: a display list's node (32) and the end, back after a GEO_BRANCH_AND_LINK
            0x1500_0000, 0, 0x0100_0000,
            // 7: the body: a node's start (28, taking 32), the display list's, the part and back, the part again,
            // whose back is its end
            0x0B00_0000, 0x0000_0000, 16, 0x0201_0000, 0, 0x0200_0000, 0,
            // 14: the cap: a scale of three scales (44, taking 48) and the end
            0x1D40_0000, 0x0001_0000, 0x0001_0000, 0x0001_0000, 0x0100_0000,
        ];
        let data: Vec<u8> = words.iter().flat_map(|w| w.to_be_bytes()).collect();
        assert_eq!(graph_nodes(&data, &[7 * 4, 14 * 4, 0, 0, 0]), Ok(32 + 32 + 40 + 40 + 48));
        // a branch to itself
        assert!(graph_nodes(&[0x02, 0, 0, 0, 0, 0, 0, 0], &[0]).unwrap_err().contains("loop"));
    }
}
