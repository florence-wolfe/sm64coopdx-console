//! Characters as a pack file (n64/src/characters.h's struct N64PackHeader and N64CharacterAsset), as
//! n64/tools/characters.py's pack writes one: its header, a row for each character, the names of the game's functions
//! their blocks use, their icons, and from a multiple of 16 on their blocks and their voices' ADPCM; then an end mark.

use super::block::Block;
use super::voice;

const TOOL: &str = include_str!("../../../../n64/tools/characters.py");
const MAGIC: &[u8; 8] = b"N64CPACK";
const HEADER: usize = 32;
const ROW: usize = 136;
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

/// characters.py's list of a name (`NAME = [...]`) and number (`NAME = N`).
fn tool_list(name: &str) -> Vec<&'static str> {
    let at = TOOL.find(&format!("\n{name} = [")).unwrap();
    let list = &TOOL[at..at + TOOL[at..].find(']').unwrap()];
    list.split('"').skip(1).step_by(2).collect()
}

fn tool_number(name: &str) -> u32 {
    let at = TOOL.find(&format!("\n{name} = ")).unwrap() + name.len() + 4;
    TOOL[at..].split(|c: char| !c.is_ascii_digit()).next().unwrap().parse().unwrap()
}

/// What a pack and the game reading it must have been made alike in (gN64PackAbi): characters.py's pack_abi, the
/// CRC-32 of the text Python writes of its format, the vertex buffer and the voices' sound ids.
pub fn abi() -> u32 {
    let (ids, count) = voice::voice_ids();
    let ids: Vec<String> = ids.iter().map(|(name, id)| format!("('{name}', {id})")).collect();
    let text = format!("({}, {VERTEX_BUFFER}, [{}], {count})", tool_number("PACK_FORMAT"), ids.join(", "));
    crate::packs::crc32(&[text.as_bytes()])
}

pub fn pack(characters: &[Converted]) -> Result<Vec<u8>, String> {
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
        let sym = |name: &Option<String>| name.as_ref().map_or(Ok(0), |n| b.symbols.get(n).copied().ok_or(format!("{}: no {n}", c.name)));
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
            row.extend(sym(g)?.to_be_bytes());
        }
        row.extend([0; 8]); // its cap enemies': Mario's
        row.extend(b.symbols.get("n64_color_sites").copied().unwrap_or(0).to_be_bytes());
        row.extend([u8::from(c.palette.is_some()), 0, 0, 0]);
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
    // the places, now that the head's size is known
    let names: Vec<u8> = imports.iter().flat_map(|n| n.bytes().chain([0])).collect();
    let icons_at = HEADER + ROW * rows.len() + names.len();
    let head = (icons_at + 512 * icons.len()).next_multiple_of(16);
    let abi = abi();
    let mut body = vec![];
    body.extend(MAGIC);
    body.extend(((head + blob.len()) as u32).to_be_bytes());
    body.extend(abi.to_be_bytes());
    body.extend((head as u32).to_be_bytes());
    body.extend((rows.len() as u16).to_be_bytes());
    body.extend((imports.len() as u16).to_be_bytes());
    body.extend([0; 8]); // its checksum (below) and padding
    for (i, mut row) in rows.into_iter().enumerate() {
        let word = |row: &mut Vec<u8>, at: usize, v: u32| row[at..at + 4].copy_from_slice(&v.to_be_bytes());
        let offset = u32::from_be_bytes(row[36..40].try_into().unwrap());
        word(&mut row, 36, offset + head as u32);
        word(&mut row, 116, fixups[i].map_or(0, |k| (icons_at + 512 * k) as u32));
        word(&mut row, 124, (head + voice_at[i]) as u32);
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
