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
/// names a level by its script.
pub fn convert(file: &str, raw: &[u8]) -> Result<Level, String> {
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
    // its geo layouts' file named apart from its script (the converter names a file's last geo layout by it)
    let mut c = Converter::new(vec![(format!("{name}_area"), model)], None)?;
    let mut objects = c.write()?;
    let mut issues = std::mem::take(&mut c.issues);
    let values = constants();

    // a pointer of the level's: to its own parts, to the graphics the converter wrote, or to the game's
    let pointer = |c: &mut Converter, p: &Option<Ptr>, word: u32| -> Result<Pointer, String> {
        Ok(match p {
            None => Pointer::Word(word),
            Some(Ptr::Lua(token)) => {
                let v = values.get(token.as_str()).ok_or_else(|| format!("Lua's {token}"))?;
                Pointer::Word(*v as u32)
            }
            Some(Ptr::To(n, off)) if scripts.contains_key(n) => Pointer::To(Target::Sym(n.clone(), off * 4)),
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
            let mut left_out = None;
            for (k, kind) in rest.iter().enumerate() {
                let (w, p) = &words[i + 1 + k];
                match kind {
                    Word::W => cmd_words.word(*w),
                    Word::Hh => cmd_words.word((w & 0xFFFF) << 16 | w >> 16),
                    Word::Bbbb => cmd_words.word(w.swap_bytes()),
                    Word::P => match pointer(&mut c, p, *w) {
                        Ok(p) => cmd_words.pointer(&p),
                        // an object of the mod's own (its behavior or model a Lua name the game hasn't): left out
                        Err(e) if matches!(cmd, 0x3F | 0x40 | 0x43) && e.starts_with("Lua's") => {
                            left_out = Some(e.trim_start_matches("Lua's ").to_string());
                            cmd_words.word(0);
                        }
                        Err(e) => return Err(format!("{n}: {e}")),
                    },
                }
            }
            match left_out {
                Some(token) => {
                    issues.entry("objects of the mod's own (left out)").or_default().insert(token);
                    nop(&mut o);
                }
                None => {
                    let at = o.bytes.len();
                    o.fixups.extend(cmd_words.fixups.into_iter().map(|(off, t)| (at + off, t)));
                    o.bytes.extend(cmd_words.bytes);
                }
            }
            i += count;
        }
        objects.push(o);
    }
    let block = block::link(&objects)?;
    let script = block.symbols[&name];
    let need = (block.data.len() + block.relocs.len() * 4 + block.imports.len() * 8).next_multiple_of(16);
    if need > super::level_memory() {
        return Err(format!("{file}: too big for the console: {} KB, its level memory {} KB", need / 1024, super::level_memory() / 1024));
    }
    Ok(Level { name, block, script, issues })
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
                Ok(l) => println!(
                    "{file}: {} KB, {} relocs, imports {:?}, left out {:?}",
                    l.block.data.len() / 1024,
                    l.block.relocs.len(),
                    l.block.imports.iter().map(|i| i.1.as_str()).collect::<BTreeSet<_>>(),
                    l.issues
                ),
                Err(e) => println!("{file}: {e}"),
            }
        }
    }
}
