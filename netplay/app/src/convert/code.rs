//! A mod's code: a MIPS ELF relocatable object (one of the console's built-in mods made a pack's, n64/Makefile's
//! pack_mods) made a block the console links where it puts it, in its heap (n64/src/characters.c's add_mod): its
//! sections' bytes linked at 0, its instructions' first, then its read-only data, then its data, padded to 16; the
//! zeroed bytes after them; and its relocations, each a place in the block (MIPS's relocation's kind, its offset), what
//! it points to (the block's start or one of the game's names) and the addend.

use std::collections::HashMap;

/// The game's functions and variables a mod's code may use (n64/tools/code_exports.txt).
const EXPORTS: &str = include_str!("../../../../n64/tools/code_exports.txt");

pub fn exports() -> impl Iterator<Item = &'static str> {
    EXPORTS.lines().map(str::trim).filter(|l| !l.is_empty() && !l.starts_with('#'))
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Kind {
    Word = 0,   // R_MIPS_32
    Jump = 1,   // R_MIPS_26
    High = 2,   // R_MIPS_HI16
    Low = 3,    // R_MIPS_LO16
}

#[derive(Debug)]
pub struct Reloc {
    pub offset: u32,
    pub kind: Kind,
    /// None: the block's start; else one of the game's names
    pub symbol: Option<String>,
    pub addend: i32,
}

pub struct Code {
    pub name: String,
    pub data: Vec<u8>,
    pub bss: u32,
    pub relocs: Vec<Reloc>,
    /// its struct BuiltinMod (n64/src/mods.h), an offset in its data
    pub module: u32,
}

/// A mod's scripts compiled (lua_c.rs), one block, which the console runs from the cartridge, each 4 KB page of it copied
/// in as it's first run or read (n64/src/paging.c), wherever it puts it, at a multiple of 64 KB: linked at 0, what
/// depends on where it is is then each address's high half, and a jump's word, a quarter of the address it goes to; and
/// `fixes` says where those are: for each page its first place's index among the places after these (and last their
/// count), then each place in its page, a jump's one more, which makes it odd.
pub struct Paged {
    pub name: String,
    pub data: Vec<u8>,
    pub fixes: Vec<u16>,
    /// its struct laot_Mod (n64/lua/laotmod.h), an offset in its data
    pub module: u32,
    /// what it draws and plays (textures.rs, models.rs), in the cartridge after its fixes, read as it's used
    pub assets: Vec<u8>,
    /// the places in them of the game's names their blocks use (an import's index, pack.rs's)
    pub asset_imports: Vec<(usize, String)>,
    /// whether it's a Character Select mod's characters' moves (n64/src/moves.c)
    pub moves: bool,
}

const SHT_PROGBITS: u32 = 1;
const SHT_SYMTAB: u32 = 2;
const SHT_NOBITS: u32 = 8;
const SHT_REL: u32 = 9;
const SHF_WRITE: u32 = 1;
const SHF_ALLOC: u32 = 2;
const SHF_EXECINSTR: u32 = 4;

struct Section {
    kind: u32,
    flags: u32,
    offset: usize,
    size: usize,
    link: usize,
    info: usize,
    align: usize,
}

struct Symbol {
    name: String,
    value: u32,
    section: usize,
    global: bool,
    object: bool,
}

fn be32(b: &[u8], at: usize) -> Result<u32, String> {
    b.get(at..at + 4).map(|w| u32::from_be_bytes(w.try_into().unwrap())).ok_or_else(|| format!("cut short at {at:#x}"))
}

fn be16(b: &[u8], at: usize) -> Result<u16, String> {
    b.get(at..at + 2).map(|w| u16::from_be_bytes(w.try_into().unwrap())).ok_or_else(|| format!("cut short at {at:#x}"))
}

fn c_string(b: &[u8], at: usize) -> String {
    let s = b.get(at..).unwrap_or_default();
    String::from_utf8_lossy(&s[..s.iter().position(|&c| c == 0).unwrap_or(s.len())]).into_owned()
}

/// A MIPS relocatable object (one of the built-in mods) made a block of code, named `name`.
pub fn convert(name: &str, elf: &[u8]) -> Result<Code, String> {
    let (code, names, _) = object(name, elf)?;
    let module = names.iter().filter(|(n, _, object)| *object && n.starts_with("gMod")).collect::<Vec<_>>();
    let [(_, module, _)] = module[..] else {
        return Err(format!("{name}: {} gMod structs (struct BuiltinMod), not one", module.len()));
    };
    Ok(Code { module: *module, ..code })
}

/// A mod's scripts compiled, its objects made one block, named `name`: all they name must be in one of them (the
/// runtime's functions they call by address, n64/lua/laot.h), and none of it written.
pub fn paged(name: &str, objects: &[(String, Vec<u8>)]) -> Result<Paged, String> {
    let (mut data, mut parts, mut globals) = (vec![], vec![], HashMap::new());
    for (file, elf) in objects {
        let (code, names, writes) = object(file, elf)?;
        if writes {
            return Err(format!("{file}: it has data to write, which the cartridge can't have"));
        }
        let at = data.len() as u32;
        data.extend(code.data);
        parts.push((file, at, code.relocs));
        for (n, value, _) in names {
            if globals.insert(n.clone(), at + value).is_some() {
                return Err(format!("{file}: another {n}"));
            }
        }
    }
    let mut places = vec![];
    for (file, at, relocs) in parts {
        for r in relocs {
            let to = match &r.symbol {
                None => at,
                Some(symbol) => *globals.get(symbol).ok_or_else(|| format!("{file}: it uses {symbol}, which isn't its mod's"))?,
            };
            let (place, to) = (at + r.offset, to.wrapping_add(r.addend as u32));
            put(&mut data, place as usize, r.kind, to);
            match r.kind {
                Kind::Word => places.push(place),
                Kind::High => places.push(place + 2),
                Kind::Low => {}
                // over more than a branch reaches, in a function of that much then
                Kind::Jump if place.abs_diff(to) > MOST_COPIED => places.push(place + 1),
                Kind::Jump => return Err(format!("{file}: a jump at {place:#x} in a function that the console may run elsewhere")),
            }
        }
    }
    places.sort_unstable();
    let pages = data.len().div_ceil(PAGE) as u32;
    let mut fixes = vec![];
    for page in 0..=pages {
        let before = places.partition_point(|&p| p < page * PAGE as u32);
        fixes.push(u16::try_from(before).map_err(|_| format!("{name}: more than 65535 addresses to fix"))?);
    }
    fixes.extend(places.iter().map(|p| (p % PAGE as u32) as u16));
    let module = *globals.get("laot_mod").ok_or_else(|| format!("{name}: no laot_mod"))?;
    Ok(Paged { name: name.to_string(), data, fixes, module, assets: vec![], asset_imports: vec![], moves: false })
}

/// The console's pages (n64/src/paging.c).
const PAGE: usize = 0x1000;

/// The longest function it runs a copy of, which only branches go about in (n64/src/lua_code.c's MOST).
const MOST_COPIED: u32 = 0x3000;

/// `value` put where a relocation has it.
fn put(data: &mut [u8], at: usize, kind: Kind, value: u32) {
    let word = u32::from_be_bytes(data[at..at + 4].try_into().unwrap());
    let word = match kind {
        Kind::Word => value,
        Kind::Jump => (word & 0xFC00_0000) | ((value >> 2) & 0x03FF_FFFF),
        Kind::High => (word & 0xFFFF_0000) | ((value.wrapping_add(0x8000) >> 16) & 0xFFFF),
        Kind::Low => (word & 0xFFFF_0000) | (value & 0xFFFF),
    };
    data[at..at + 4].copy_from_slice(&word.to_be_bytes());
}

/// A name an object gives the others, its place in its data, and whether it's a variable.
type Name = (String, u32, bool);

/// A MIPS relocatable object (big-endian ELF32) made a block of code, named `name` (but its `module`); the names it
/// gives; and whether it has data that's written.
fn object(name: &str, elf: &[u8]) -> Result<(Code, Vec<Name>, bool), String> {
    let err = |why: String| format!("{name}: {why}");
    if elf.get(..6) != Some(&[0x7F, b'E', b'L', b'F', 1, 2]) || be16(elf, 16).map_err(err)? != 1 || be16(elf, 18).map_err(err)? != 8 {
        return Err(err("not a big-endian 32-bit MIPS relocatable object".into()));
    }
    let (shoff, shentsize, shnum) = (be32(elf, 0x20).map_err(err)? as usize, be16(elf, 0x2E).map_err(err)? as usize, be16(elf, 0x30).map_err(err)? as usize);
    let mut sections = vec![];
    for i in 0..shnum {
        let at = shoff + i * shentsize;
        let w = |k: usize| be32(elf, at + 4 * k).map(|v| v as usize).map_err(err);
        sections.push(Section { kind: w(1)? as u32, flags: w(2)? as u32, offset: w(4)?, size: w(5)?, link: w(6)?, info: w(7)?, align: w(8)?.max(1) });
    }
    // its symbols, from its (one) symbol table
    let table = sections.iter().find(|s| s.kind == SHT_SYMTAB).ok_or_else(|| err("no symbol table".into()))?;
    let strings = sections.get(table.link).ok_or_else(|| err("no symbol names".into()))?.offset;
    let mut symbols = vec![];
    for at in (table.offset..table.offset + table.size).step_by(16) {
        let info = *elf.get(at + 12).ok_or_else(|| err("cut short".into()))?;
        symbols.push(Symbol {
            name: c_string(elf, strings + be32(elf, at).map_err(err)? as usize),
            value: be32(elf, at + 4).map_err(err)?,
            section: be16(elf, at + 14).map_err(err)? as usize,
            global: matches!(info >> 4, 1 | 2), // global or weak (n64/src/mods.h declares the game's mods weak)
            object: info & 0xF == 1,
        });
    }
    // its sections' places: instructions, read-only data, data, then the zeroed ones
    let placed = |s: &Section| s.flags & SHF_ALLOC != 0 && (s.kind == SHT_PROGBITS || s.kind == SHT_NOBITS) && s.size != 0;
    let group = |s: &Section| match (s.kind, s.flags & SHF_EXECINSTR != 0, s.flags & SHF_WRITE != 0) {
        (SHT_NOBITS, ..) => 3,
        (_, true, _) => 0,
        (_, false, false) => 1,
        _ => 2,
    };
    let mut base: HashMap<usize, u32> = HashMap::new();
    let mut data: Vec<u8> = vec![];
    let mut bss = 0usize;
    for g in 0..4 {
        if g == 3 {
            data.resize(data.len().next_multiple_of(16), 0);
        }
        for (i, s) in sections.iter().enumerate().filter(|(_, s)| placed(s) && group(s) == g) {
            if g == 3 {
                bss = bss.next_multiple_of(s.align);
                base.insert(i, (data.len() + bss) as u32);
                bss += s.size;
            } else {
                data.resize(data.len().next_multiple_of(s.align), 0);
                base.insert(i, data.len() as u32);
                data.extend(elf.get(s.offset..s.offset + s.size).ok_or_else(|| err("a section cut short".into()))?);
            }
        }
    }
    // its relocations, each its addend whole (REL: in the place; a HI16's low half in the LO16 after it)
    let mut relocs = vec![];
    for rel in sections.iter().filter(|s| s.kind == SHT_REL) {
        let Some(&target) = base.get(&rel.info) else { continue }; // a section not placed's (.pdr)
        if target as usize >= data.len() {
            return Err(err("relocations in its zeroed bytes".into()));
        }
        let entries: Vec<(u32, u32)> = (rel.offset..rel.offset + rel.size).step_by(8).map(|at| Ok((be32(elf, at)?, be32(elf, at + 4)?))).collect::<Result<_, String>>().map_err(err)?;
        for (k, &(offset, info)) in entries.iter().enumerate() {
            let (sym, kind) = ((info >> 8) as usize, info & 0xFF);
            let place = (target + offset) as usize;
            let word = be32(&data, place).map_err(err)?;
            let symbol = symbols.get(sym).ok_or_else(|| err(format!("a relocation's symbol {sym}, past its table")))?;
            let (to, start) = if symbol.section == 0 {
                (Some(symbol.name.clone()), 0)
            } else {
                let start = base.get(&symbol.section).ok_or_else(|| err(format!("{} in a section it doesn't place", symbol.name)))?;
                (None, start.wrapping_add(symbol.value))
            };
            let low = |w: u32| w as u16 as i16 as i32;
            let (kind, addend) = match kind {
                0 => continue, // R_MIPS_NONE
                2 => (Kind::Word, word as i32),
                4 => (Kind::Jump, ((word & 0x03FF_FFFF) << 2) as i32),
                5 => {
                    let lo = entries[k + 1..].iter().find(|&&(_, i)| i & 0xFF == 6 && (i >> 8) as usize == sym)
                        .ok_or_else(|| err(format!("a HI16 relocation at {place:#x} with no LO16 after it")))?;
                    (Kind::High, (((word & 0xFFFF) << 16) as i32).wrapping_add(low(be32(&data, (target + lo.0) as usize).map_err(err)?)))
                }
                6 => (Kind::Low, low(word)),
                _ => return Err(err(format!("a relocation of a kind the console doesn't link ({kind}) at {place:#x}"))),
            };
            relocs.push(Reloc { offset: place as u32, kind, symbol: to, addend: addend.wrapping_add(start as i32) });
        }
    }
    let names = symbols.into_iter().filter(|s| s.global).filter_map(|s| Some((s.name, base.get(&s.section)? + s.value, s.object))).collect();
    let writes = sections.iter().any(|s| placed(s) && s.flags & SHF_WRITE != 0);
    Ok((Code { name: name.to_string(), data, bss: bss as u32, relocs, module: 0 }, names, writes))
}

/// Its block linked at `at`, as the console links it (n64/src/characters.c's add_mod), the game's names at `address`.
#[cfg(test)]
pub fn link(code: &Code, at: u32, address: impl Fn(&str) -> u32) -> Vec<u8> {
    let mut out = code.data.clone();
    for r in &code.relocs {
        let value = r.symbol.as_deref().map_or(at, &address).wrapping_add(r.addend as u32);
        put(&mut out, r.offset as usize, r.kind, value);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The built-in mods made packs' (n64/Makefile's pack_mods, BUILD the build's directory): each linked as the
    /// console links it the same as the linker links it (NAME.ref.bin, at 0x80400000, the Nth of the game's names at
    /// 0x80208000 + 0x1234 N).
    #[test]
    #[ignore]
    fn the_built_in_mods_link_as_the_linker_links_them() {
        let build = std::env::var("BUILD").unwrap_or("../../build/n64-f3dex3".into());
        let names: Vec<&str> = exports().collect();
        let address = |n: &str| 0x8020_8000 + 0x1234 * names.iter().position(|&e| e == n).unwrap() as u32;
        for name in ["faster_swimming", "personal_star_count", "horse", "hide_and_seek"] {
            let elf = std::fs::read(format!("{build}/pack_mods/{name}.o")).unwrap();
            let code = convert(name, &elf).unwrap();
            let reference = std::fs::read(format!("{build}/pack_mods/{name}.ref.bin")).unwrap();
            let linked = link(&code, 0x8040_0000, address);
            assert_eq!(linked.len().next_multiple_of(16), reference.len().next_multiple_of(16), "{name}'s size");
            let differ = (0..reference.len().min(linked.len())).step_by(4).filter(|&i| linked[i..i + 4] != reference[i..i + 4]).collect::<Vec<_>>();
            assert!(differ.is_empty(), "{name}: {} words differ, the first at {:#x}", differ.len(), differ[0]);
            println!("{name}: {} bytes, {} zeroed, {} relocations, the same", code.data.len(), code.bss, code.relocs.len());
        }
    }
}
