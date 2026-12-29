//! A character's block (n64/src/characters.h's): its objects placed as the linker places the C compiler's
//! (n64/asset.ld takes the data, then the small data, of objects 8 bytes or less with -G 8, each in the order
//! the compiler emits them, the reverse of the source's), and the places of its pointers, which the game makes
//! point where it loads the block (n64/src/characters.c): those into the block (relocs) and those to the game's
//! functions or a Lua function's stand-in (imports), as n64/tools/characters.py's block finds them.

use super::{Object, Target};
use std::collections::{BTreeSet, HashMap, HashSet};

/// Where the linker puts the game's functions (n64/tools/characters.py's provide), each a word apart in the
/// order of their names: what an import's word has, which the game writes over.
const IMPORT_BASE: u32 = 0xF000_0000;

pub struct Block {
    pub data: Vec<u8>,
    pub relocs: Vec<u32>,
    pub imports: Vec<(u32, String)>,
    pub symbols: HashMap<String, u32>,
}

/// The objects the compiler keeps (the global ones, and those they point to, and so on), in the block's order.
fn order(objects: &[Object]) -> Result<Vec<usize>, String> {
    let index: HashMap<&str, usize> = objects.iter().enumerate().map(|(i, o)| (o.name.as_str(), i)).collect();
    let mut kept = vec![false; objects.len()];
    let mut todo: Vec<usize> = (0..objects.len()).filter(|&i| objects[i].global).collect();
    while let Some(i) = todo.pop() {
        if std::mem::replace(&mut kept[i], true) {
            continue;
        }
        for (_, target) in &objects[i].fixups {
            if let Target::Sym(name, _) = target {
                todo.push(*index.get(name.as_str()).ok_or_else(|| format!("{}: a pointer to {name}, which isn't there", objects[i].name))?);
            }
        }
    }
    let small = |o: &Object| !o.bytes.is_empty() && o.bytes.len() <= 8;
    let order = (0..objects.len()).rev().filter(|&i| kept[i] && !small(&objects[i]));
    Ok(order.chain((0..objects.len()).rev().filter(|&i| kept[i] && small(&objects[i]))).collect())
}

/// Those of them, each with its address from start, one after another.
fn place(objects: &[Object], order: impl Iterator<Item = usize>, start: u32) -> Vec<(usize, u32)> {
    let (mut at, mut out) = (start, vec![]);
    for i in order {
        at = at.next_multiple_of(objects[i].align as u32);
        out.push((i, at));
        at += objects[i].bytes.len() as u32;
    }
    out
}

#[cfg(test)]
pub fn layout(objects: &[Object], start: u32) -> Result<Vec<(usize, u32)>, String> {
    Ok(place(objects, order(objects)?.into_iter(), start))
}

pub fn link(objects: &[Object]) -> Result<Block, String> {
    Ok(link_parts(objects, &[])?.0)
}

/// The same with some of the objects (each part's, by their names) in parts, which take turns in one place, right after the others:
/// each a block by itself, linked where it's loaded there (n64/src/levels.c), so that what it says of the others' places is less that.
pub fn link_parts(objects: &[Object], parts: &[HashSet<String>]) -> Result<(Block, Vec<Block>), String> {
    let order = order(objects)?;
    let part_of = |i: usize| parts.iter().position(|p| p.contains(&objects[i].name));
    let mut placed = vec![(0, place(objects, order.iter().copied().filter(|&i| part_of(i).is_none()), 0))];
    let end = placed[0].1.last().map_or(0, |&(i, at)| at + objects[i].bytes.len() as u32).next_multiple_of(16);
    placed.extend((0..parts.len()).map(|p| (end, place(objects, order.iter().copied().filter(|&i| part_of(i) == Some(p)), end))));
    let all = || placed.iter().flat_map(|(_, placed)| placed);
    let symbols: HashMap<String, u32> = all().map(|&(i, at)| (objects[i].name.clone(), at)).collect();
    let names: BTreeSet<&str> = all()
        .flat_map(|&(i, _)| &objects[i].fixups)
        .filter_map(|(_, t)| if let Target::Import(name) = t { Some(name.as_str()) } else { None })
        .collect();
    let names: Vec<&str> = names.into_iter().collect();
    let mut blocks = vec![];
    for (start, placed) in &placed {
        let mut block = Block { data: vec![], relocs: vec![], imports: vec![], symbols: HashMap::new() };
        for &(i, at) in placed {
            let (o, at) = (&objects[i], at - start);
            block.data.resize(at as usize, 0);
            block.data.extend(&o.bytes);
            for (off, target) in &o.fixups {
                let place = at + *off as u32;
                let word = match target {
                    Target::Sym(name, add) => {
                        block.relocs.push(place);
                        symbols[name].wrapping_add(*add).wrapping_sub(*start)
                    }
                    Target::Import(name) => {
                        block.imports.push((place, name.clone()));
                        IMPORT_BASE + 4 * names.binary_search(&name.as_str()).unwrap() as u32
                    }
                };
                block.data[place as usize..place as usize + 4].copy_from_slice(&word.to_be_bytes());
            }
        }
        // as long as the linker makes it, a multiple of 16 bytes
        block.data.resize(block.data.len().next_multiple_of(16), 0);
        blocks.push(block);
    }
    let mut level = blocks.remove(0);
    level.symbols = symbols;
    Ok((level, blocks))
}
