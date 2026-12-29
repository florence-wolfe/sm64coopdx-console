//! Character Select's mods made character packs (packs.rs) here, in the app, as this repository's build makes
//! them with n64/tools/characters.py, dynos_to_c.py and rdp_models.py and the C compiler and linker after them,
//! and the same byte for byte (the tests compare them with a build's).

mod block;
mod compiler;
mod draws;
mod dynos;
mod gbi;
mod code;
mod level;
mod literals;
mod lua;
mod luac;
mod lua_c;
mod model;
mod models;
mod pack;
mod sines;
mod sounds;
mod source;
mod textures;
mod typed;
mod voice;

use gbi::Pointer;
pub use lua::{Character, Found, Own};
pub use pack::{LEVEL_ROW, abi};
pub use source::Source;
use std::collections::BTreeMap;

/// What a pointer points to: an object of the block (and a byte offset into it), or one of the game's functions
/// (or a Lua function's stand-in, n64/src/characters.c) by its name.
#[derive(Clone, Debug, PartialEq, Eq, Hash)]
pub enum Target {
    Sym(String, u32),
    Import(String),
}

/// One of a block's objects, as the C compiler makes one of the source's arrays: its bytes, big-endian, each
/// pointer 0 until the block is linked (block.rs), and where they are.
pub struct Object {
    pub name: String,
    pub global: bool,
    pub align: usize,
    pub bytes: Vec<u8>,
    pub fixups: Vec<(usize, Target)>,
}

impl Object {
    fn word(&mut self, w: u32) {
        self.bytes.extend(w.to_be_bytes());
    }

    fn pointer(&mut self, p: &Pointer) {
        match p {
            Pointer::Word(w) => self.word(*w),
            Pointer::To(target) => {
                self.fixups.push((self.bytes.len(), target.clone()));
                self.word(0);
            }
            Pointer::Read(_) => unreachable!("{p:?} isn't resolved"),
        }
    }
}

/// Raised when the packs this makes of the same mod change: packs made with another revision, another version of
/// the app, for another game (pack.rs's abi) or with another compiler are made again.
const REVISION: u32 = 16;

/// Whether the console's game gives a block this name (its export table: characters.py's EXPORTS, then mods' code's).
pub fn exported(name: &str) -> bool {
    pack::exports().contains(&name) || code::exports().any(|e| e == name)
}

/// What made a pack: the app's version, the converter's revision, the game it's for and the compiler.
pub fn identity() -> String {
    format!("{} {REVISION} {:08x} {}", env!("CARGO_PKG_VERSION"), pack::abi(), compiler::identity())
}

/// A mod's characters, from its scripts.
pub fn characters(source: &Source) -> Result<Found, String> {
    lua::read(source.scripts()?)
}

/// A sound file's name without its extension: a voice clip's.
fn clip_name(file: &str) -> &str {
    file.rsplit_once('.').map_or(file, |(name, _)| name)
}

/// A clip (its mod's sound/FILE), decoded, at a rate up to `most`; None if there's none.
fn clip(source: &Source, file: &str, most: f64) -> Option<Result<voice::Clip, String>> {
    let data = match source.read(&format!("sound/{file}"))? {
        Ok(data) => data,
        Err(e) => return Some(Err(e)),
    };
    let lower = file.to_lowercase();
    let clip = if lower.ends_with(".ogg") {
        voice::read_ogg(&data, most)
    } else if lower.ends_with(".aiff") || lower.ends_with(".aif") {
        voice::read_aiff(&data)
    } else if lower.ends_with(".mp3") {
        voice::read_mp3(&data, most)
    } else {
        Err("a kind of sound file this doesn't read (it reads Ogg Vorbis, MP3 and AIFF)".into())
    };
    Some(clip.map_err(|e| format!("sound/{file}: {e}")))
}

/// The two sides of a mod's stereo sound, at a rate of `most` at most (voice.rs's sides).
fn clip_sides(source: &Source, file: &str, most: f64) -> Option<[voice::Clip; 2]> {
    let data = source.read(&format!("sound/{file}"))?.ok()?;
    let lower = file.to_lowercase();
    let channels = if lower.ends_with(".ogg") { voice::ogg(&data) } else if lower.ends_with(".mp3") { voice::mp3(&data) } else { return None };
    voice::sides(channels.ok()?, most)
}

/// A life icon: its mod's textures/NAME.png, or DynOS's NAME.tex (a PNG in it), as the game's (16x16 RGBA16).
fn icon(source: &Source, name: &str) -> Result<Option<Vec<u8>>, String> {
    let png = match (source.read(&format!("textures/{name}.png")), source.read(&format!("textures/{name}.tex"))) {
        (Some(png), _) => png?,
        (None, Some(tex)) => match dynos::Model::read(&tex?)?.textures.into_values().next() {
            Some(dynos::Texture::Png(png)) => png,
            _ => return Ok(None),
        },
        (None, None) => return Ok(None),
    };
    let (w, h, px) = dynos::png_decode(&png).map_err(|e| format!("its life icon: {e}"))?;
    if w != h || w % 16 != 0 || w == 0 {
        return Err(format!("its life icon is {w}x{h}, not 16x16: its base's instead"));
    }
    // a bigger one (Character Select draws it so big), each texel the mean of those it stands for
    let k = w / 16;
    let px: Vec<dynos::Rgba> = (0..256)
        .map(|i| {
            let (x, y) = (i % 16 * k, i / 16 * k);
            let mut sum = [0usize; 4];
            for p in (0..k * k).map(|j| px[(y + j / k) * w + x + j % k]) {
                for c in 0..4 {
                    sum[c] += usize::from(p[c]);
                }
            }
            sum.map(|s| (s / (k * k)) as u8)
        })
        .collect();
    Ok(Some(model::encode_texture(0, 2, &px, None)?))
}

/// A mod's voice clips, decoded and encoded, by their files' names: kept for its next characters, which often have
/// the same.
#[derive(Default)]
pub struct Clips(BTreeMap<String, Option<Result<voice::Encoded, String>>>);

/// A character's body's file, read, if it's there; split (model/shapes.rs) if its mod gives it moves, and its shapes (none if its
/// scripts go through its nodes, which stay as they are).
fn body(source: &Source, c: &Character) -> Result<(dynos::Model, Vec<Shape>), String> {
    let file = format!("actors/{}.bin", c.model.as_ref().ok_or("its model isn't one of its mod's")?);
    let data = source.read(&file).ok_or_else(|| format!("{file} isn't in its mod"))??;
    let mut m = dynos::Model::read(&data).map_err(|e| format!("{file}: {e}"))?;
    let shapes = if c.own.any() && !c.walked { model::shapes::split(&mut m)? } else { vec![] };
    Ok((m, shapes))
}

/// A geo layout: its name and its words.
type Shape = (String, Vec<(u32, Option<dynos::Ptr>)>);

/// The shapes of a character with moves, for its moves' pack: each by its body's geo layout's name and its own; and the player
/// colors that they and its body set.
fn shapes(source: &Source, c: &Character) -> Result<(Vec<models::Model>, model::ColorSites), String> {
    let (m, split) = body(source, c)?;
    let mut whole = model::Converter::with_moves(vec![("body.bin".into(), m.clone())], None, false)?;
    whole.write()?;
    let (mut made, mut sites) = (vec![], whole.color_sites);
    for (name, words) in split {
        let mut m = m.clone();
        m.geos.insert("shape".into(), words);
        made.push(models::shape(format!("{}{name}", c.model.as_deref().unwrap_or_default()), &m, &mut sites).map_err(|e| format!("{name}: {e}"))?);
    }
    if sites.len() > model::MOST_SITES {
        return Err(format!("{} player colors, more than the game makes", sites.len()));
    }
    Ok((made, sites))
}

/// A character as a pack of its own (pack.rs's); what of it the console leaves out (dynos_to_c.py's report's issues, voices it
/// can't read); and its shapes, which go in its moves' pack.
pub fn convert(source: &Source, c: &Character, cache: &mut Clips) -> Result<(Vec<u8>, Vec<String>, Vec<models::Model>), String> {
    let mut issues = vec![];
    let mut clips = BTreeMap::new();
    for file in c.voices.iter().flat_map(|(_, files)| files) {
        let made = cache.0.entry(file.clone()).or_insert_with(|| clip(source, file, voice::RATE_MOST).map(|clip| clip.map(|clip| voice::encode(&clip))));
        match made {
            Some(Ok(encoded)) => {
                clips.entry(clip_name(file).to_string()).or_insert_with(|| encoded.clone());
            }
            Some(Err(e)) if !issues.contains(e) => issues.push(e.clone()),
            _ => {} // (as the build: a voice whose clip isn't there isn't one)
        }
    }
    let (shapes, sites) = match c.own.any().then(|| shapes(source, c)) {
        Some(Ok(made)) => made,
        Some(Err(e)) => {
            issues.push(format!("its shapes, but the first of each: {e}"));
            Default::default()
        }
        None => Default::default(),
    };
    // too big for the console's character memory: again with its textures smaller, each at most so many bytes
    let (mut made, mut cap) = (vec![], None);
    let mut converted = converted(source, c, &clips, &mut made, None, false, &sites)?;
    for k in TEXTURE_CAPS {
        if fits(&converted).is_ok() {
            break;
        }
        made = vec![format!("textures made smaller to fit the console's character memory: each {k} bytes at most")];
        cap = Some(k);
        converted = self::converted(source, c, &clips, &mut made, cap, false, &sites)?;
    }
    fits(&converted)?;
    // and with its far model, where that fits with its textures as they are (made smaller for it, Spongebob's face
    // was a blur up close)
    let mut far_made = made.clone();
    let far = if c.walked { Err("its mod's scripts go through its nodes".into()) } else { self::converted(source, c, &clips, &mut far_made, cap, true, &sites) };
    match far {
        Ok(far) if fits(&far).is_ok() => (converted, made) = (far, far_made),
        Ok(_) => made.push("no far model (its simpler body, drawn from 600 units away): no room for one in the console's character memory".into()),
        Err(e) => made.push(format!("no far model (its simpler body, drawn from 600 units away): {e}")),
    }
    issues.extend(made);
    Ok((pack::pack(&[converted], &[], &[], &[])?, issues, shapes))
}

/// The most bytes a texture of a character too big for the console's character memory is given, each tried in turn.
const TEXTURE_CAPS: [usize; 5] = [4096, 2048, 1024, 512, 256];

/// A mod's levels (its levels/NAME.lvl files, each its name and bytes) converted (level.rs), in their order, and what was
/// left out of each.
fn levels(files: &[(String, Vec<u8>)]) -> Result<(Vec<level::Level>, Vec<String>), String> {
    let (mut levels, mut issues) = (vec![], vec![]);
    for (file, raw) in files {
        let l = level::convert(file, raw)?;
        for (kind, what) in &l.issues {
            issues.push(format!("{}: {kind}: {}", l.name, what.iter().cloned().collect::<Vec<_>>().join(", ")));
        }
        levels.push(l);
    }
    Ok((levels, issues))
}

/// Those made a pack, and what was left out.
pub fn level_pack(files: &[(String, Vec<u8>)]) -> Result<(Vec<u8>, Vec<String>), String> {
    let (levels, issues) = levels(files)?;
    Ok((pack::pack(&[], &levels, &[], &[])?, issues))
}

/// A mod's own game (the mod at `path`): its scripts, made the console's code by the app's compiler, and its levels (its
/// levels/*.lvl, in their files' order), one pack; its levels' names, and what was left out of it.
pub fn game_pack(path: &std::path::Path, source: &Source) -> Result<(Vec<u8>, Vec<String>, Vec<String>), String> {
    let mut paths: Vec<String> = source.paths().into_iter().filter(|p| p.starts_with("levels/") && p.to_lowercase().ends_with(".lvl")).collect();
    paths.sort();
    let files = paths.into_iter().filter_map(|p| Some(source.read(&p)?.map(|raw| (p, raw)))).collect::<Result<Vec<_>, _>>()?;
    let (mut levels, more) = levels(&files)?;
    let paths = levels.iter_mut().flat_map(|l| std::mem::take(&mut l.trajectories)).collect();
    let (block, mut issues) = lua_c::mod_block(&source.folder(path), source, &compiler::gcc()?, Default::default(), paths)?;
    issues.extend(more);
    let names = levels.iter().map(|l| l.name.clone()).collect();
    Ok((pack::pack(&[], &levels, &[], &[block])?, names, issues))
}

/// Whether a mod's scripts add characters to Character Select, which are all the console has of such a mod.
pub fn adds_characters(source: &Source) -> bool {
    let add = b"character_add";
    source.scripts().is_ok_and(|all| all.values().any(|s| s.windows(add.len()).any(|w| w == add)))
}

/// Mods' code (MIPS objects: the console's built-in mods made packs', n64/Makefile's pack_mods), each a block in a
/// pack, named by its file's stem.
pub fn mod_pack(files: &[(String, Vec<u8>)]) -> Result<Vec<u8>, String> {
    let mut mods = vec![];
    for (file, raw) in files {
        let stem = std::path::Path::new(file).file_stem().and_then(|s| s.to_str()).unwrap_or(file);
        mods.push(code::convert(stem, raw)?);
    }
    pack::pack(&[], &[], &mods, &[])
}

/// A mod's Lua alone (the mod at `path`), compiled, in a pack; and what was left out of it.
pub fn lua_pack(path: &std::path::Path) -> Result<(Vec<u8>, Vec<String>), String> {
    let source = Source::open(path)?;
    let (block, issues) = lua_c::mod_block(&source.folder(path), &source, &compiler::gcc()?, Default::default(), vec![])?;
    Ok((pack::pack(&[], &[], &[], &[block])?, issues))
}

/// Whether a Character Select mod's scripts give characters moves or animations of their own: then it has a pack of those too
/// (moves_pack).
pub fn has_moves(found: &Found) -> bool {
    !found.own_moves.is_empty() || found.characters.iter().any(|c| c.own.any())
}

/// A Character Select mod's characters' moves (the mod at `path`): its scripts, which run while a player is one of them
/// (n64/src/moves.c), with the textures, models and sounds they use, and which characters are whose: `packs`, the checksum of
/// each one's pack, in their order (None: it couldn't be made); their shapes; and what was left out.
pub fn moves_pack(path: &std::path::Path, source: &Source, found: &Found, packs: &[Option<u32>], shapes: Vec<models::Model>) -> Result<(Vec<u8>, Vec<String>), String> {
    let own = |own: &u8| lua_c::Listed { pack: 0, name: String::new(), own: *own, moves: Own::Moves, geos: Default::default() };
    let geos = |c: &Character| {
        let [normal, metal, wing, metal_wing] = c.caps.clone();
        [c.model.clone(), normal, metal, wing, metal_wing]
    };
    let listed = |(c, pack): (&Character, &Option<u32>)| {
        lua_c::Listed { pack: pack.unwrap_or(u32::MAX), name: c.name.clone(), own: 0, moves: c.own, geos: geos(c) }
    };
    let select = lua_c::Select {
        characters: found.own_moves.iter().map(own).chain(found.characters.iter().zip(packs).map(listed)).collect(),
        models: found.characters.iter().flat_map(geos).flatten().collect(),
        shapes,
        sounds: found.characters.iter().flat_map(|c| c.voices.iter().flat_map(|(_, files)| files.clone())).filter(|f| !found.sounds.contains(f)).collect(),
        unheard: found.menu.clone(),
    };
    let (block, issues) = lua_c::mod_block(&source.folder(path), source, &compiler::gcc()?, select, vec![])?;
    Ok((pack::pack(&[], &[], &[], &[block])?, issues))
}

/// One of the console's memory regions' address (n64/regions.h).
pub(super) fn region(name: &str) -> usize {
    let regions = include_str!("../../../../n64/regions.h");
    let define = format!("#define {name} 0x");
    let at = regions.find(&define).unwrap() + define.len();
    u32::from_str_radix(&regions[at..at + 8], 16).unwrap() as usize
}

/// The console's character pool's bytes, from REGION_1B to REGIONS_END (n64/regions.h).
pub fn character_memory() -> usize {
    region("REGIONS_END") - region("REGION_1B")
}

/// The console's level region's bytes (REGION_07's), where a level's block goes with its tables.
pub fn level_memory() -> usize {
    region("REGION_08") - region("REGION_07")
}

/// Whether a character fits the console's character pool as n64/src/characters.c's load wants it: its data and
/// tables, or its data and graph nodes (pack.rs's graph_nodes), which go where its tables were.
fn fits(c: &pack::Converted) -> Result<(), String> {
    let (b, pool) = (&c.block, character_memory());
    let tables = (b.data.len() + b.relocs.len() * 4 + b.imports.len() * 8).next_multiple_of(16);
    let need = tables.max(b.data.len().next_multiple_of(16) + c.graph_nodes()? as usize);
    if need > pool {
        return Err(format!(
            "too big for the console: {} KB, its character memory {} KB, even with its textures made smaller",
            need / 1024,
            pool / 1024
        ));
    }
    Ok(())
}

/// A character converted, its voices' clips (by their names) given; with its far model (model/far.rs), or as the build
/// makes it; its player colors numbered on from `sites`.
#[allow(clippy::too_many_arguments)]
fn converted(
    source: &Source,
    c: &Character,
    clips: &BTreeMap<String, voice::Encoded>,
    issues: &mut Vec<String>,
    cap: Option<usize>,
    far: bool,
    sites: &model::ColorSites,
) -> Result<pack::Converted, String> {
    let model = c.model.as_ref().ok_or("its model isn't one of its mod's")?;
    let [normal, metal, wing, metal_wing] = c.caps.clone();
    let mut geos = [Some(model.clone()), normal, metal, wing, metal_wing];
    let mut files: Vec<(String, dynos::Model)> = vec![];
    for (i, geo) in geos.iter_mut().enumerate() {
        let Some(file) = geo.as_ref().map(|g| format!("{g}.bin")) else { continue };
        if files.iter().any(|(f, _)| *f == file) {
            continue;
        }
        if i == 0 {
            files.push((file, body(source, c)?.0));
            continue;
        }
        match source.read(&format!("actors/{file}")) {
            Some(data) => files.push((file.clone(), dynos::Model::read(&data?).map_err(|e| format!("actors/{file}: {e}"))?)),
            None => {
                issues.push(format!("actors/{file} isn't in its mod: Mario's cap instead"));
                *geo = None;
            }
        }
    }
    let mut conv = if c.own.any() { model::Converter::with_moves(files, cap, c.walked)? } else { model::Converter::new(files, cap)? };
    conv.color_sites = sites.clone();
    if far {
        conv.far_body()?;
    }
    let mut objects = conv.write()?;
    for (kind, what) in &conv.issues {
        issues.extend(what.iter().map(|w| format!("{kind}: {w}")));
    }
    let voices: Vec<(String, Vec<String>)> =
        c.voices.iter().map(|(kind, files)| (kind.clone(), files.iter().map(|f| clip_name(f).to_string()).collect())).collect();
    let (bank, adpcm, kinds) = voice::bank(&voices, clips);
    objects.extend(bank);
    let (ids, _) = voice::voice_ids();
    let bits = kinds.iter().filter_map(|k| ids.iter().position(|(name, _)| name == k)).fold(0u64, |bits, i| bits | 1 << i);
    let icon = c.icon.as_ref().and_then(|name| {
        icon(source, name).unwrap_or_else(|e| {
            issues.push(e);
            None
        })
    });
    Ok(pack::Converted {
        name: c.name.clone(),
        base: c.base,
        block: block::link(&objects)?,
        lua: conv.lua_usage.keys().cloned().collect(),
        geos,
        palette: c.palette,
        icon,
        voices: (adpcm, bits),
    })
}

#[cfg(test)]
mod tests {
    use super::{Target, block, dynos, lua, model, pack, voice};
    use std::collections::{BTreeMap, HashMap};
    use std::path::{Path, PathBuf};

    #[test]
    fn a_character_too_big_for_the_console_s_character_memory_with_its_graph_nodes_is_refused() {
        // n bytes, then its body's geo layout: a node's start and a display list's node, 28 and 32 bytes
        let character = |n: usize| {
            let mut data = vec![0; n];
            for w in [0x0B00_0000u32, 0x0400_0000, 0x1500_0000, 0, 0x0500_0000, 0x0100_0000] {
                data.extend(w.to_be_bytes());
            }
            let block = block::Block { data, relocs: vec![], imports: vec![], symbols: HashMap::from([("body".into(), n as u32)]) };
            let geos = [Some("body".into()), None, None, None, None];
            pack::Converted { name: "c".into(), base: 0, block, lua: vec![], geos, palette: None, icon: None, voices: (vec![], 0) }
        };
        assert_eq!(character(0).graph_nodes(), Ok(64));
        // (more than three quarters of the memory: the quarter of its data it was given before wouldn't fit)
        assert!(super::fits(&character(320 << 10)).is_ok());
        assert!(super::fits(&character(380 << 10)).unwrap_err().contains("too big"));
    }

    /// An ELF file's object symbols (this repository's build's, 32-bit big-endian): their values and sizes (but
    /// the absolute ones: the game's, which a block's link is given).
    fn elf_symbols(elf: &[u8]) -> HashMap<String, (u32, u32)> {
        let u16_at = |o: usize| u16::from_be_bytes(elf[o..o + 2].try_into().unwrap()) as usize;
        let u32_at = |o: usize| u32::from_be_bytes(elf[o..o + 4].try_into().unwrap());
        let section = |i: usize| u32_at(0x20) as usize + i * u16_at(0x2E);
        let symtab = (0..u16_at(0x30)).find(|&i| u32_at(section(i) + 4) == 2).unwrap();
        let (off, size, link) = (u32_at(section(symtab) + 16) as usize, u32_at(section(symtab) + 20) as usize, u32_at(section(symtab) + 24) as usize);
        let strings = u32_at(section(link) + 16) as usize;
        let mut out = HashMap::new();
        for s in (off..off + size).step_by(16) {
            if elf[s + 12] & 0xF != 1 || u16_at(s + 14) == 0xFFF1 {
                continue;
            }
            let name = &elf[strings + u32_at(s) as usize..];
            let name = String::from_utf8_lossy(&name[..name.iter().position(|&b| b == 0).unwrap()]).into_owned();
            out.insert(name, (u32_at(s + 4), u32_at(s + 8)));
        }
        out
    }

    fn path(var: &str, default: &str) -> PathBuf {
        let repo = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
        repo.join(std::env::var(var).unwrap_or_else(|_| default.into()))
    }

    /// Each character's models converted here against those this repository's build made of them (n64/Makefile's
    /// character blocks), their voices from the clips it decoded: each whole block, its voices' ADPCM, and every
    /// object's bytes, pointers and place.
    /// It needs a build with the pack's characters and the pack; CONVERT_MANIFEST, CONVERT_PACK and CONVERT_BUILD
    /// name others than Extra Characters PLUS's.
    #[test]
    #[ignore]
    fn blocks_are_the_builds() {
        let manifest = path("CONVERT_MANIFEST", "n64/characters/extra-characters-plus.json");
        let pack = path("CONVERT_PACK", "build/packs/extra-characters-plus");
        let build = path("CONVERT_BUILD", "build/n64-autoplay-f3dex3/characters");
        let manifest: serde_json::Value = serde_json::from_slice(&std::fs::read(&manifest).unwrap()).unwrap();
        let mut wrong = vec![];
        for c in manifest["characters"].as_array().unwrap().iter().filter(|c| c.get("omit").is_none()) {
            let model = c["model"].as_str().unwrap();
            let id = model.strip_suffix("_geo").unwrap_or(model);
            let mut names = vec![model];
            for cap in ["normal", "metal", "wing", "metalWing"] {
                if let Some(n) = c.get("caps").and_then(|caps| caps[cap].as_str())
                    && !names.contains(&n)
                {
                    names.push(n);
                }
            }
            let files = names
                .iter()
                .map(|n| (format!("{n}.bin"), dynos::Model::read(&std::fs::read(pack.join("actors").join(format!("{n}.bin"))).unwrap()).unwrap()))
                .collect();
            let mut conv = model::Converter::new(files, None).unwrap_or_else(|e| panic!("{id}: {e}"));
            let mut objects = conv.write().unwrap_or_else(|e| panic!("{id}: {e}"));
            // its voices from the clips the build decoded (PACK/voices/NAME.aiff, ffmpeg's)
            let mut voices = vec![];
            let mut clips = BTreeMap::new();
            for (kind, files) in c.get("voices").and_then(|v| v.as_object()).into_iter().flatten() {
                let files: Vec<String> = match files {
                    serde_json::Value::Array(list) => list.iter().map(|f| f.as_str().unwrap().into()).collect(),
                    f => vec![f.as_str().unwrap().into()],
                };
                let names: Vec<String> = files.iter().map(|f| f.rsplit_once('.').map_or(f.as_str(), |(n, _)| n).into()).collect();
                for n in &names {
                    if let Ok(aiff) = std::fs::read(pack.join("voices").join(format!("{n}.aiff"))) {
                        clips.entry(n.clone()).or_insert_with(|| voice::encode(&voice::read_aiff(&aiff).unwrap()));
                    }
                }
                voices.push((kind.clone(), names));
            }
            let (bank, adpcm, kinds) = voice::bank(&voices, &clips);
            objects.extend(bank);
            let dir = build.join(id);
            if adpcm != std::fs::read(dir.join("voice.bin")).unwrap() {
                wrong.push(format!("{id}: its voices' ADPCM isn't the build's voice.bin"));
            }
            let built_kinds: serde_json::Value = serde_json::from_slice(&std::fs::read(dir.join("voice.json")).unwrap()).unwrap();
            let mut built_kinds: Vec<&str> = built_kinds["kinds"].as_array().unwrap().iter().map(|k| k.as_str().unwrap()).collect();
            let mut kinds: Vec<&str> = kinds.iter().map(|k| k.as_str()).collect();
            built_kinds.sort();
            kinds.sort();
            if kinds != built_kinds {
                wrong.push(format!("{id}: voices for {kinds:?}, the build's for {built_kinds:?}"));
            }
            let report: serde_json::Value = serde_json::from_slice(&std::fs::read(dir.join("report.json")).unwrap()).unwrap();
            let lua: BTreeMap<_, _> = conv.lua_usage.iter().collect();
            if serde_json::json!({ "lua": lua, "issues": conv.issues }) != report {
                wrong.push(format!("{id}: Lua {:?}, issues {:?}; the build's report {report}", conv.lua_usage, conv.issues));
            }
            let symbols = elf_symbols(&std::fs::read(dir.join("a.elf")).unwrap());
            let blk = std::fs::read(dir.join("character.blk")).unwrap();
            let json: serde_json::Value = serde_json::from_slice(&std::fs::read(dir.join("character.json")).unwrap()).unwrap();
            let mut targets: BTreeMap<u32, Target> = BTreeMap::new();
            let mut by_address: Vec<(u32, u32, &str)> = symbols.iter().map(|(n, &(at, size))| (at, size, n.as_str())).collect();
            by_address.sort();
            for r in json["relocs"].as_array().unwrap() {
                let r = r.as_u64().unwrap() as u32;
                let value = u32::from_be_bytes(blk[r as usize..r as usize + 4].try_into().unwrap());
                let &(at, _, name) = by_address.iter().rev().find(|s| s.0 <= value).unwrap();
                targets.insert(r, Target::Sym(name.into(), value - at));
            }
            for i in json["imports"].as_array().unwrap() {
                targets.insert(i[0].as_u64().unwrap() as u32, Target::Import(i[1].as_str().unwrap().into()));
            }
            let linked = block::link(&objects).unwrap_or_else(|e| panic!("{id}: {e}"));
            let relocs: Vec<u32> = json["relocs"].as_array().unwrap().iter().map(|r| r.as_u64().unwrap() as u32).collect();
            let imports: Vec<(u32, String)> =
                json["imports"].as_array().unwrap().iter().map(|i| (i[0].as_u64().unwrap() as u32, i[1].as_str().unwrap().into())).collect();
            if linked.data != blk || linked.relocs != relocs || linked.imports != imports {
                let k = linked.data.iter().zip(&blk).position(|(a, b)| a != b);
                wrong.push(format!(
                    "{id}: its block isn't the build's ({} bytes, the build's {}; first difference at {k:x?}; relocs {}, imports {})",
                    linked.data.len(),
                    blk.len(),
                    if linked.relocs == relocs { "the same" } else { "other" },
                    if linked.imports == imports { "the same" } else { "other" },
                ));
            }
            let placed = block::layout(&objects, 0).unwrap();
            println!("{id}: {} objects, {} kept, {} voice clips", objects.len(), placed.len(), clips.len());
            for (i, at) in placed {
                let o = &objects[i];
                let Some(&(built, size)) = symbols.get(&o.name) else {
                    wrong.push(format!("{id}: {}, which the build hasn't", o.name));
                    continue;
                };
                let mut problems = vec![];
                if built != at {
                    problems.push(format!("at {at:#x}, the build's at {built:#x}"));
                }
                if size as usize != o.bytes.len() {
                    problems.push(format!("{} bytes, the build's {size}", o.bytes.len()));
                }
                let mut theirs = blk[built as usize..(built + size) as usize].to_vec();
                let mut their_fixups = vec![];
                for (&off, t) in targets.range(built..built + size) {
                    theirs[(off - built) as usize..(off - built) as usize + 4].fill(0);
                    their_fixups.push(((off - built) as usize, t.clone()));
                }
                if let Some(k) = (0..o.bytes.len().min(theirs.len())).find(|&k| o.bytes[k] != theirs[k]) {
                    let w = k / 4 * 4;
                    let word = |b: &[u8]| b.get(w..w + 4).map_or(0, |b| u32::from_be_bytes(b.try_into().unwrap()));
                    problems.push(format!("byte {k:#x}: word {:08x}, the build's {:08x}", word(&o.bytes), word(&theirs)));
                }
                if o.fixups != their_fixups {
                    let k = o.fixups.iter().zip(&their_fixups).position(|(a, b)| a != b).unwrap_or(o.fixups.len().min(their_fixups.len()));
                    problems.push(format!("pointer {k}: {:?}, the build's {:?}", o.fixups.get(k), their_fixups.get(k)));
                }
                if !problems.is_empty() {
                    wrong.push(format!("{id}: {}: {}", o.name, problems.join("; ")));
                }
            }
        }
        for w in wrong.iter().take(40) {
            println!("{w}");
        }
        assert!(wrong.is_empty(), "{} objects aren't the build's", wrong.len());
    }

    /// What takes the room in a character of a mod's (CONVERT_PACK, CONVERT_NAME): its block's biggest objects, and its shapes.
    #[test]
    #[ignore]
    fn what_a_character_is_made_of() {
        let source = super::Source::Folder(path("CONVERT_PACK", "build/packs/extra-characters-plus"));
        let name = std::env::var("CONVERT_NAME").expect("CONVERT_NAME: a character's");
        let found = lua::read(scripts(&path("CONVERT_PACK", "build/packs/extra-characters-plus"))).unwrap();
        let c = found.characters.iter().find(|c| c.name == name).expect("a character of the name");
        let (m, _) = super::body(&source, c).unwrap();
        let files = vec![("body.bin".into(), m)];
        let objects = if c.own.any() { model::Converter::with_moves(files, None, c.walked) } else { model::Converter::new(files, None) }.unwrap().write().unwrap();
        let placed = block::layout(&objects, 0).unwrap();
        let mut sizes: Vec<(usize, &str)> = placed.iter().map(|&(i, _)| (objects[i].bytes.len(), objects[i].name.as_str())).collect();
        sizes.sort();
        println!("{name}: {} objects, {} bytes", sizes.len(), sizes.iter().map(|s| s.0).sum::<usize>());
        for (size, object) in sizes.iter().rev().take(20) {
            println!("  {size:6} {object}");
        }
        for s in if c.own.any() { super::shapes(&source, c).unwrap().0 } else { vec![] } {
            println!("  shape {}: {} bytes, and {} of graph nodes", s.name, s.block.data.len(), s.nodes);
        }
    }

    /// A mod's scripts (its .lua files, by their paths in its folder).
    fn scripts(dir: &Path) -> BTreeMap<String, Vec<u8>> {
        let (mut out, mut todo) = (BTreeMap::new(), vec![dir.to_path_buf()]);
        while let Some(d) = todo.pop() {
            for e in std::fs::read_dir(&d).unwrap() {
                let p = e.unwrap().path();
                if p.is_dir() {
                    todo.push(p);
                } else if p.extension().is_some_and(|x| x == "lua" || x == "luac") {
                    out.insert(p.strip_prefix(dir).unwrap().to_string_lossy().replace('\\', "/"), std::fs::read(&p).unwrap());
                }
            }
        }
        out
    }

    /// A mod's scripts run here against the manifest written of them (n64/characters/*.json): each character's name,
    /// base, model, caps, voices, first palette and life icon. It needs the mod (CONVERT_PACK, Extra Characters
    /// PLUS's in build/packs unless named) and its manifest (CONVERT_MANIFEST); with none, it lists what it finds.
    #[test]
    #[ignore]
    fn scripts_give_the_manifests_characters() {
        let manifest = path("CONVERT_MANIFEST", "n64/characters/extra-characters-plus.json");
        let pack = path("CONVERT_PACK", "build/packs/extra-characters-plus");
        let found = lua::read(scripts(&pack)).unwrap();
        for e in &found.errors {
            println!("a script failed: {e}");
        }
        for f in &found.characters {
            let caps = f.caps.iter().filter(|c| c.is_some()).count();
            println!("{} ({:?}, a costume of {:?}): base {}, {} caps, {} voices, palette {}, icon {:?}, its own {:?}",
                f.name, f.model, f.costume_of, f.base, caps, f.voices.len(), f.palette.is_some(), f.icon, f.own);
        }
        println!("moves for coopdx's own: {:?}", found.own_moves);
        let Ok(manifest) = std::fs::read(&manifest) else { return };
        let manifest: serde_json::Value = serde_json::from_slice(&manifest).unwrap();
        let types = ["CT_MARIO", "CT_LUIGI", "CT_TOAD", "CT_WALUIGI", "CT_WARIO"];
        let parts = ["PANTS", "SHIRT", "GLOVES", "SHOES", "HAIR", "SKIN", "CAP", "EMBLEM"];
        let mut wrong = vec![];
        let mut matched = vec![];
        for c in manifest["characters"].as_array().unwrap().iter().filter(|c| c.get("omit").is_none()) {
            let model = c["model"].as_str().unwrap();
            let Some(f) = found.characters.iter().find(|f| f.model.as_deref() == Some(model)) else {
                wrong.push(format!("{model}: no character of it"));
                continue;
            };
            matched.push(model);
            let s = |v: &serde_json::Value| v.as_str().map(String::from);
            let caps = ["normal", "metal", "wing", "metalWing"].map(|k| c.get("caps").and_then(|caps| s(&caps[k])));
            let mut voices: BTreeMap<String, Vec<String>> = c["voices"]
                .as_object()
                .unwrap()
                .iter()
                .map(|(k, v)| (k.clone(), v.as_array().map_or_else(|| vec![s(v).unwrap()], |l| l.iter().map(|f| s(f).unwrap()).collect())))
                .collect();
            // the manifest gives these the HELLO their main.lua has commented out
            if ["ec_wapeach_geo", "ec_donkeykong_geo", "ec_segasonic_geo"].contains(&model) {
                voices.remove("HELLO");
            }
            let palette = c.get("palette").map(|p| parts.map(|part| u32::from_str_radix(p[part].as_str().unwrap(), 16).unwrap()));
            let theirs = (s(&c["name"]), s(&c["base"]), caps, voices, palette, s(&c["icon"]));
            let mine = (Some(f.name.clone()), types.get(f.base as usize).map(|t| t.to_string()), f.caps.clone(),
                f.voices.iter().cloned().collect::<BTreeMap<_, _>>(), f.palette, f.icon.clone());
            if mine != theirs {
                wrong.push(format!("{model}: {mine:?}\n  the manifest's {theirs:?}"));
            }
        }
        println!("{} characters, {} of the manifest's", found.characters.len(), matched.len());
        for w in &wrong {
            println!("{w}");
        }
        assert!(wrong.is_empty());
    }


    /// Each manifest's characters converted here, with the clips the build decoded, as one pack, against the build's
    /// (BUILD/../NAME.pack, NAME the manifest's): byte for byte.
    #[test]
    #[ignore]
    fn packs_are_the_builds() {
        let manifest_path = path("CONVERT_MANIFEST", "n64/characters/extra-characters-plus.json");
        let dir = path("CONVERT_PACK", "build/packs/extra-characters-plus");
        let build = path("CONVERT_BUILD", "build/n64-autoplay-f3dex3/characters");
        let built = build.join("..").join(format!("{}.pack", manifest_path.file_stem().unwrap().to_string_lossy()));
        let manifest: serde_json::Value = serde_json::from_slice(&std::fs::read(&manifest_path).unwrap()).unwrap();
        let source = super::Source::Folder(dir.clone());
        let types = ["CT_MARIO", "CT_LUIGI", "CT_TOAD", "CT_WALUIGI", "CT_WARIO"];
        let parts = ["PANTS", "SHIRT", "GLOVES", "SHOES", "HAIR", "SKIN", "CAP", "EMBLEM"];
        let mut converted = vec![];
        for c in manifest["characters"].as_array().unwrap().iter().filter(|c| c.get("omit").is_none()) {
            let s = |v: &serde_json::Value| v.as_str().map(String::from);
            let voices: Vec<(String, Vec<String>)> = c["voices"]
                .as_object()
                .unwrap()
                .iter()
                .map(|(k, v)| (k.clone(), v.as_array().map_or_else(|| vec![s(v).unwrap()], |l| l.iter().map(|f| s(f).unwrap()).collect())))
                .collect();
            let character = super::Character {
                name: s(&c["name"]).unwrap(),
                costume_of: None,
                base: types.iter().position(|t| Some(*t) == c["base"].as_str()).unwrap() as u8,
                model: s(&c["model"]),
                caps: ["normal", "metal", "wing", "metalWing"].map(|k| c.get("caps").and_then(|caps| s(&caps[k]))),
                palette: c.get("palette").map(|p| parts.map(|part| u32::from_str_radix(p[part].as_str().unwrap(), 16).unwrap())),
                icon: s(&c["icon"]),
                voices,
                own: Default::default(),
                walked: false,
            };
            let mut clips = BTreeMap::new();
            for file in character.voices.iter().flat_map(|(_, files)| files) {
                let name = super::clip_name(file);
                if let Ok(aiff) = std::fs::read(dir.join("voices").join(format!("{name}.aiff"))) {
                    clips.entry(name.to_string()).or_insert_with(|| voice::encode(&voice::read_aiff(&aiff).unwrap()));
                }
            }
            converted.push(super::converted(&source, &character, &clips, &mut vec![], None, false, &Default::default()).unwrap_or_else(|e| panic!("{}: {e}", character.name)));
        }
        let mine = super::pack::pack(&converted, &[], &[], &[]).unwrap();
        let theirs = std::fs::read(&built).unwrap();
        let first = mine.iter().zip(&theirs).position(|(a, b)| a != b);
        println!("{}: {} characters, {} bytes, the build's {}; first difference at {first:x?}", built.display(), converted.len(), mine.len(), theirs.len());
        assert!(mine == theirs);
    }

    /// Each Ogg clip of the pack decoded here against ffmpeg's decoding of it for the build (PACK/voices/NAME.aiff,
    /// characters.py's voices): as long, but for the last page's samples, which ffmpeg's demuxer cuts other than
    /// the stream says, and the same samples, but for the decoders' rounding, or, resampled, close.
    #[test]
    #[ignore]
    fn ogg_clips_are_ffmpegs() {
        let pack = path("CONVERT_PACK", "build/packs/extra-characters-plus");
        let mut names: Vec<String> = std::fs::read_dir(pack.join("voices")).unwrap().map(|e| e.unwrap().file_name().into_string().unwrap()).collect();
        names.sort();
        let mut wrong = vec![];
        for name in &names {
            let name = name.strip_suffix(".aiff").unwrap();
            let mine = voice::read_ogg(&std::fs::read(pack.join("sound").join(format!("{name}.ogg"))).unwrap(), voice::RATE_MOST).unwrap();
            let theirs = voice::read_aiff(&std::fs::read(pack.join("voices").join(format!("{name}.aiff"))).unwrap()).unwrap();
            let k = mine.samples.len().min(theirs.samples.len());
            let signal: f64 = theirs.samples[..k].iter().map(|&s| f64::from(s).powi(2)).sum();
            let noise: f64 = (0..k).map(|i| (f64::from(mine.samples[i]) - f64::from(theirs.samples[i])).powi(2)).sum();
            let most = (0..k).map(|i| (i32::from(mine.samples[i]) - i32::from(theirs.samples[i])).abs()).max().unwrap_or(0);
            let snr = 10.0 * (signal / noise).log10();
            if mine.rate != theirs.rate || mine.samples.len().abs_diff(theirs.samples.len()) > 512 || (most > 1 && snr < 50.0) {
                wrong.push(format!("{name}: {} Hz, {} samples, the build's {} Hz, {}; {most} apart at most, {snr:.1} dB",
                    mine.rate, mine.samples.len(), theirs.rate, theirs.samples.len()));
            }
        }
        println!("{} clips", names.len());
        for w in &wrong {
            println!("{w}");
        }
        assert!(wrong.is_empty());
    }
}
