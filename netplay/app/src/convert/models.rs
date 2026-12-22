//! A mod's models (its actors/*.bin) and collisions (actors/*.col), which its Lua finds by their names: each model a
//! block as a character's (model.rs, block.rs), in the cartridge until an object is drawn with it (n64/src/mod_assets.c);
//! a collision, a few hundred bytes, in the mod's paged data, where the console reads it.

use super::block::{self, Block};
use super::dynos;
use super::model::Converter;
use super::source::Source;
use std::collections::HashSet;

/// A model's block, by its geo layout's name.
pub struct Model {
    pub name: String,
    pub block: Block,
    /// its geo layout's place in the block
    pub geo: u32,
    /// The display lists the mod's scripts name, which they may read and change: each one's name, place and commands.
    pub lists: Vec<(String, u32, u32)>,
}

pub struct Collision {
    pub name: String,
    pub words: Vec<i16>,
}

impl Model {
    /// Its block at the end of a mod's assets, as the console links one (n64/src/characters.c's n64_block_load): its data,
    /// its relocations, then its imports, whose names are the pack's to number; its place.
    pub fn put(&self, assets: &mut Vec<u8>, imports: &mut Vec<(usize, String)>) -> usize {
        let at = assets.len();
        assets.extend(&self.block.data);
        assets.extend(self.block.relocs.iter().flat_map(|r| r.to_be_bytes()));
        for (place, symbol) in &self.block.imports {
            assets.extend(place.to_be_bytes());
            imports.push((assets.len(), symbol.clone()));
            assets.extend([0; 4]);
        }
        assets.resize(assets.len().next_multiple_of(16), 0);
        at
    }
}

/// The most bytes a model's block has: its textures are made smaller until it does, each limit tried in turn.
const MOST: usize = 48 << 10;
const TEXTURE_CAPS: [Option<usize>; 5] = [None, Some(2048), Some(1024), Some(512), Some(256)];

fn convert(name: &str, raw: &[u8], cap: Option<usize>, names: &HashSet<String>, issues: &mut Vec<String>) -> Result<Model, String> {
    let mut c = Converter::for_lua(format!("{name}.bin"), dynos::Model::read(raw)?, cap, names)?;
    let objects = c.write()?;
    issues.extend(c.issues.iter().flat_map(|(kind, what)| what.iter().map(move |w| format!("actors/{name}.bin: {kind}: {w}"))));
    let block = block::link(&objects)?;
    let geo = *block.symbols.get(name).ok_or_else(|| format!("no geo layout named {name}"))?;
    let bytes = |n: &str| objects.iter().find(|o| o.name == n).map_or(0, |o| o.bytes.len() as u32);
    let lists = c.kept.iter().filter_map(|n| Some((n.clone(), *block.symbols.get(n)?, bytes(n) / 8))).collect();
    Ok(Model { name: name.into(), block, geo, lists })
}

fn stems<'a>(paths: &'a [String], end: &'a str) -> impl Iterator<Item = (&'a str, &'a String)> {
    paths.iter().filter_map(move |p| Some((p.strip_prefix("actors/")?.strip_suffix(end)?, p)))
}

/// The mod's models and collisions by their names (`names`: the strings its scripts have), and what was left out.
pub fn models(source: &Source, names: &HashSet<String>) -> (Vec<Model>, Vec<Collision>, Vec<String>) {
    let (mut models, mut collisions, mut issues) = (vec![], vec![], vec![]);
    let paths = source.paths();
    let read = |path: &str| source.read(path).unwrap_or_else(|| Err("it's gone".into()));
    for (name, path) in stems(&paths, ".bin") {
        let made = read(path).and_then(|raw| {
            let mut last = Err(String::new());
            for cap in TEXTURE_CAPS {
                let mut found = vec![];
                last = convert(name, &raw, cap, names, &mut found).map(|m| (m, found));
                if last.as_ref().map_or(true, |(m, _)| m.block.data.len() <= MOST) {
                    break;
                }
            }
            last
        });
        match made {
            Ok((m, found)) => {
                issues.extend(found);
                models.push(m);
            }
            Err(e) => issues.push(format!("{path}: {e}")),
        }
    }
    // (by its file's name, as DynOS has it: what's in it may have another)
    for (name, path) in stems(&paths, ".col") {
        match read(path).and_then(|raw| dynos::Model::read(&raw)) {
            Ok(m) => collisions.extend(m.collisions.into_values().next().map(|words| Collision { name: name.into(), words })),
            Err(e) => issues.push(format!("{path}: {e}")),
        }
    }
    models.sort_by(|a, b| a.name.cmp(&b.name));
    collisions.sort_by(|a, b| a.name.cmp(&b.name));
    (models, collisions, issues)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn test_mod() -> Source {
        Source::Folder(std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../n64/tools/lua_tests/textures"))
    }

    fn word(b: &[u8], at: u32) -> u32 {
        u32::from_be_bytes(b[at as usize..at as usize + 4].try_into().unwrap())
    }

    #[test]
    fn a_mod_s_models_and_collisions_have_their_files_names() {
        let (models, collisions, issues) = models(&test_mod(), &HashSet::new());
        assert_eq!(models.iter().map(|m| m.name.as_str()).collect::<Vec<_>>(), ["test_flag_geo", "test_platform_geo", "test_sign_geo"]);
        assert!(models.iter().all(|m| m.lists.is_empty()));
        // (in its file the collision has another name)
        assert_eq!((collisions.len(), collisions[0].name.as_str()), (1, "test_platform_collision"));
        assert_eq!(collisions[0].words[..5], [0x40, 8, -200, 0, -200]);
        assert_eq!(collisions[0].words.last(), Some(&0x42));
        assert_eq!(issues, Vec::<String>::new());
    }

    #[test]
    fn a_model_s_block_is_put_as_the_console_links_it() {
        let block = Block { data: vec![7; 32], relocs: vec![4, 8], imports: vec![(12, "geo_f".into())], symbols: Default::default() };
        let (mut assets, mut imports) = (vec![0; 16], vec![]);
        assert_eq!(Model { name: "m".into(), block, geo: 0, lists: vec![] }.put(&mut assets, &mut imports), 16);
        assert_eq!((word(&assets, 48), word(&assets, 52), word(&assets, 56), assets.len()), (4, 8, 12, 64));
        assert_eq!(imports, [(60, "geo_f".to_string())]); // (where the pack puts its number)
    }

    #[test]
    fn a_list_its_scripts_name_has_coopdx_s_commands_in_their_places() {
        let names = HashSet::from(["mat_test_sign".to_string()]);
        let (models, ..) = models(&test_mod(), &names);
        let (sign, ops) = (&models[2], |at: u32, n: u32| (0..n).map(|i| word(&models[2].block.data, at + 8 * i) >> 24).collect::<Vec<_>>());
        let (name, at, length) = &sign.lists[0];
        assert_eq!((name.as_str(), *length), ("mat_test_sign", 11));
        // the switch to two cycles and the block's load are more than one here: a call each; its image is the sixth
        assert_eq!(ops(*at, *length)[1..], [0xFC, 0xDE, 0xD7, 0xE8, 0xFD, 0xF5, 0xDE, 0xF5, 0xF2, 0xDF]);
        assert_eq!(ops(word(&sign.block.data, at + 7 * 8 + 4), 3), [0xE6, 0xF3, 0xDF]);
        // its texture 32x32, room for another picture, where the file's is 16x16: as many of the vertices' units across
        let tile = word(&sign.block.data, at + 8 * 8 + 4);
        assert_eq!((tile >> 4 & 15, tile & 15, word(&sign.block.data, at + 9 * 8 + 4)), (5, 15, 31 << 14 | 31 << 2));
    }

    /// What each of a mod's models takes, by how small its textures are made (MODELS_MOD: the mod's folder).
    #[test]
    #[ignore]
    fn sizes() {
        let folder = std::path::PathBuf::from(std::env::var("MODELS_MOD").unwrap());
        for e in std::fs::read_dir(folder.join("actors")).unwrap() {
            let path = e.unwrap().path();
            let name = path.file_stem().unwrap().to_str().unwrap().to_string();
            let raw = std::fs::read(&path).unwrap();
            if path.extension().is_some_and(|x| x == "col") {
                let m = dynos::Model::read(&raw).unwrap();
                println!("col {name}: {:?}", m.collisions.iter().map(|(n, w)| (n, w.len() * 2)).collect::<Vec<_>>());
                continue;
            }
            let mut line = format!("{name:18}");
            for cap in TEXTURE_CAPS {
                let mut issues = vec![];
                match convert(&name, &raw, cap, &HashSet::new(), &mut issues) {
                    Ok(m) => line += &format!(" {:7}", m.block.data.len()),
                    Err(e) => line += &format!(" ERR {e}"),
                }
                if cap.is_none() {
                    issues.iter().for_each(|i| println!("  {i}"));
                }
            }
            println!("{line}");
        }
    }
}
