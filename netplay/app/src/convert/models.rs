//! A mod's models (its actors/*.bin) and collisions (actors/*.col), which its Lua finds by their names: each model a
//! block as a character's (model.rs, block.rs), in the cartridge until an object is drawn with it (n64/src/mod_assets.c);
//! a collision, a few hundred bytes, in the mod's paged data, where the console reads it.

use super::block::{self, Block};
use super::dynos;
use super::model::{ColorSites, Converter};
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
    /// A character's shape's (model/shapes.rs): its graph nodes' bytes, which the console makes after its data; else 0.
    pub nodes: u32,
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

/// The most bytes a model's textures have, all of them: they're made smaller until they do, each limit tried in turn. What its
/// triangles take isn't counted, which no texture made smaller makes up for.
const TEXTURES_MOST: usize = 48 << 10;
const TEXTURE_CAPS: [Option<usize>; 5] = [None, Some(2048), Some(1024), Some(512), Some(256)];

/// The model, and its textures' bytes.
fn convert(name: &str, m: &dynos::Model, cap: Option<usize>, names: &HashSet<String>, issues: &mut Vec<String>) -> Result<(Model, usize), String> {
    let mut c = Converter::for_lua(format!("{name}.bin"), m.clone(), cap, names)?;
    let objects = c.write()?;
    issues.extend(c.issues.iter().flat_map(|(kind, what)| what.iter().map(move |w| format!("actors/{name}.bin: {kind}: {w}"))));
    let block = block::link(&objects)?;
    let geo = *block.symbols.get(name).ok_or_else(|| format!("no geo layout named {name}"))?;
    let bytes = |n: &str| objects.iter().find(|o| o.name == n).map_or(0, |o| o.bytes.len() as u32);
    let lists = c.kept.iter().filter_map(|n| Some((n.clone(), *block.symbols.get(n)?, bytes(n) / 8))).collect();
    Ok((Model { name: name.into(), block, geo, lists, nodes: 0 }, c.texture_bytes(&objects)))
}

/// A mod's model, its textures no smaller than they have to be, and what was left out of it.
fn made(name: &str, m: &dynos::Model, names: &HashSet<String>) -> Result<(Model, Vec<String>), String> {
    let mut last = Err(String::new());
    for cap in TEXTURE_CAPS {
        let mut issues = vec![];
        last = convert(name, m, cap, names, &mut issues).map(|(made, textures)| (made, issues, textures));
        if last.as_ref().map_or(true, |(.., textures)| *textures <= TEXTURES_MOST) {
            break;
        }
    }
    last.map(|(made, issues, _)| (made, issues))
}

/// A character's shape as a model, named `name`, its colors numbered on from its body's and the other shapes' (`sites`).
pub fn shape(name: String, m: &dynos::Model, sites: &mut ColorSites) -> Result<Model, String> {
    let mut last = Err(String::new());
    for cap in TEXTURE_CAPS {
        last = Converter::with_moves(vec![("shape.bin".into(), m.clone())], cap, false).and_then(|mut c| {
            c.color_sites = sites.clone();
            let mut objects = c.write()?;
            objects.retain(|o| o.name != "n64_color_sites"); // (its body's has them all)
            let textures = c.texture_bytes(&objects);
            Ok((block::link(&objects)?, c.color_sites, textures))
        });
        if last.as_ref().map_or(true, |(.., textures)| *textures <= TEXTURES_MOST) {
            break;
        }
    }
    let (block, colors, _) = last?;
    *sites = colors;
    let geo = block.symbols["shape"];
    let nodes = super::pack::graph_nodes(&block.data, &[geo])?;
    Ok(Model { name, block, geo, lists: vec![], nodes })
}

fn stems<'a>(paths: &'a [String], end: &'a str) -> impl Iterator<Item = (&'a str, &'a String)> {
    paths.iter().filter_map(move |p| Some((p.strip_prefix("actors/")?.strip_suffix(end)?, p)))
}

/// The mod's models but those in `others`, and its collisions, by their names (`names`: the strings its scripts have), and what
/// was left out.
pub fn models(source: &Source, names: &HashSet<String>, others: &HashSet<String>) -> (Vec<Model>, Vec<Collision>, Vec<String>) {
    let (mut models, mut collisions, mut issues) = (vec![], vec![], vec![]);
    let paths = source.paths();
    let read = |path: &str| source.read(path).unwrap_or_else(|| Err("it's gone".into()));
    for (name, path) in stems(&paths, ".bin").filter(|(name, _)| !others.contains(*name)) {
        match read(path).and_then(|raw| made(name, &dynos::Model::read(&raw)?, names)) {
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
        let (models, collisions, issues) = models(&test_mod(), &HashSet::new(), &HashSet::new());
        assert_eq!(models.iter().map(|m| m.name.as_str()).collect::<Vec<_>>(), ["test_flag_geo", "test_platform_geo", "test_sign_geo"]);
        assert!(models.iter().all(|m| m.lists.is_empty()));
        // (in its file the collision has another name)
        assert_eq!((collisions.len(), collisions[0].name.as_str()), (1, "test_platform_collision"));
        assert_eq!(collisions[0].words[..5], [0x40, 8, -200, 0, -200]);
        assert_eq!(collisions[0].words.last(), Some(&0x42));
        assert_eq!(issues, Vec::<String>::new());
    }

    /// The console has a player's colors ready for its character's model alone: an object's lists that called for them would run
    /// into what's there instead, and hang it. They're Mario's there.
    #[test]
    fn an_object_with_a_player_s_colors_has_mario_s() {
        let actor = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../n64/tools/lua_tests/moves2/actors/test_dropper_geo.bin");
        let mut issues = vec![];
        let m = convert("test_dropper_geo", &dynos::Model::read(&std::fs::read(actor).unwrap()).unwrap(), None, &HashSet::new(), &mut issues).unwrap().0;
        let words: Vec<u32> = m.block.data.chunks(4).map(|w| u32::from_be_bytes(w.try_into().unwrap())).collect();
        assert!(!words.windows(2).any(|w| w[0] == 0xDE00_0000 && w[1] >> 24 == 0x0E), "no list of a player's colors");
        // (gloves, its badge's; and in its body's list overalls, shirt and gloves)
        let set: Vec<u32> = words.windows(2).filter(|w| w[0] == 0xFA00_0000).map(|w| w[1]).collect();
        assert_eq!(set, [0xFFFF_FFFF, 0x0000_FFFF, 0xFF00_00FF, 0xFFFF_FFFF]);
        let said = |list| format!("actors/test_dropper_geo.bin: a player's colors, which an object hasn't on the console (Mario's): {list}");
        assert_eq!(issues, [said("dropper_badge"), said("dropper_body")]);
    }

    /// Triangles that alone take more than a model's textures may had every texture made as small as can be, to no use. Too many
    /// textures are made smaller still, by no more than that takes.
    #[test]
    fn textures_are_made_smaller_for_textures_alone() {
        let read = |name| dynos::Model::read(&std::fs::read(std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../..").join(name)).unwrap()).unwrap();
        let sign = read("n64/tools/lua_tests/textures/actors/test_sign_geo.bin");
        let mut big = sign.clone();
        let vertices = big.vertices.get_mut("sign_vtx").unwrap();
        let one = vertices[0];
        vertices.extend((0..4000).map(|i| dynos::Vertex { pos: [i, 0, 0], ..one }));
        let of_mod = |m| made("test_sign_geo", m, &HashSet::new()).map(|(m, issues)| (m.block.data.len(), issues)).unwrap();
        assert_eq!(of_mod(&big), (of_mod(&sign).0 + 4000 * 16, vec![]));
        let of_character = |m| shape("sign".into(), m, &mut ColorSites::default()).unwrap().block.data.len();
        assert_eq!(of_character(&big), of_character(&sign) + 4000 * 16);

        let (_, issues) = made("dnc_skybox_geo", &read("mods/day-night-cycle/actors/dnc_skybox_geo.bin"), &HashSet::new()).unwrap();
        let smaller: Vec<&str> = issues.iter().filter(|i| i.contains("made smaller")).map(|i| i.rsplit(" to ").next().unwrap()).collect();
        assert_eq!((smaller.len(), smaller.iter().copied().collect::<HashSet<_>>()), (29, HashSet::from(["16x32 16-bit"]))); // 29 KB; twice that is too much
    }

    #[test]
    fn a_model_s_block_is_put_as_the_console_links_it() {
        let block = Block { data: vec![7; 32], relocs: vec![4, 8], imports: vec![(12, "geo_f".into())], symbols: Default::default() };
        let (mut assets, mut imports) = (vec![0; 16], vec![]);
        assert_eq!(Model { name: "m".into(), block, geo: 0, lists: vec![], nodes: 0 }.put(&mut assets, &mut imports), 16);
        assert_eq!((word(&assets, 48), word(&assets, 52), word(&assets, 56), assets.len()), (4, 8, 12, 64));
        assert_eq!(imports, [(60, "geo_f".to_string())]); // (where the pack puts its number)
    }

    #[test]
    fn a_list_its_scripts_name_has_coopdx_s_commands_in_their_places() {
        let names = HashSet::from(["mat_test_sign".to_string()]);
        let (models, ..) = models(&test_mod(), &names, &HashSet::new());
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

    /// What each of a mod's models takes, and its textures of that, by how small they're made (MODELS_MOD: the mod's folder).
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
            let (mut line, m) = (format!("{name:18}"), dynos::Model::read(&raw).unwrap());
            for cap in TEXTURE_CAPS {
                let mut issues = vec![];
                match convert(&name, &m, cap, &HashSet::new(), &mut issues) {
                    Ok((m, textures)) => line += &format!(" {:7} ({textures:6})", m.block.data.len()),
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
