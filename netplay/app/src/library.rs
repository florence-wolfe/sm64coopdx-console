//! The player's character packs folder (gui.rs's Settings): the pack files in it, and Character Select's mods in
//! it (folders and zips, as coopdx's mods folder has them), each made packs here (convert/), a pack a character,
//! kept in the folder's converted/ under the mod's name with an index of them, made again when the mod
//! changes or the app's converter does, and gone with the mod; and the packs hosts have sent it as a guest
//! (packs.rs's received/), but those it has of its own. A thread looks in the folder every few seconds and makes
//! what's new.

use crate::convert::{self, Source};
use crate::packs::Weight;
use std::collections::{BTreeMap, HashMap};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

/// Where the packs made of the mods go, in the folder.
pub const CONVERTED: &str = "converted";
const LOOK_EVERY: Duration = Duration::from_secs(2);
/// A pack row's name's room (characters.py's PACK_ROW).
const NAME_MAX: usize = 31;

/// What's in the folder, as the window lists it.
#[derive(Clone, Default)]
pub struct Listing {
    /// Its pack files (made elsewhere), by name.
    pub packs: Vec<String>,
    pub mods: Vec<Mod>,
    pub received: Vec<Received>,
    /// Each pack's heaviest character's weight, by its path (packs.rs's weight).
    pub weights: BTreeMap<String, Weight>,
}

/// A pack a host sent.
#[derive(Clone)]
pub struct Received {
    /// Its path in the folder (with /).
    pub pack: String,
    /// Its characters' names.
    pub characters: Vec<String>,
}

#[derive(Clone)]
pub struct Mod {
    /// Its folder's or zip's name.
    pub file: String,
    /// Its name as coopdx shows it, or its file's.
    pub name: String,
    pub state: State,
    pub characters: Vec<Character>,
    /// Its levels (its levels/*.lvl), if it has any: one pack of them all.
    pub levels: Option<Levels>,
    /// Its scripts' that failed.
    pub errors: Vec<String>,
}

#[derive(Clone)]
pub struct Levels {
    /// Each one's name (its level script's).
    pub names: Vec<String>,
    /// Their pack's path in the folder (with /), or why it couldn't be made.
    pub pack: Result<String, String>,
    /// What of them the console leaves out.
    pub issues: Vec<String>,
}

/// A mod's levels' pack's name among its characters' packs (no character's file name starts with _).
const LEVELS_PACK: &str = "_levels";

#[derive(Clone, PartialEq)]
pub enum State {
    Converting { done: usize, of: usize },
    Done,
    Failed(String),
}

#[derive(Clone)]
pub struct Character {
    pub name: String,
    pub costume_of: Option<String>,
    /// Its pack's path in the folder (with /), or why it couldn't be made.
    pub pack: Result<String, String>,
    /// What of it the console leaves out.
    pub issues: Vec<String>,
}

impl Listing {
    /// Every pack, the folder's own, those made of its mods and those received, by its path in the folder: the
    /// order they're sent in.
    pub fn all_packs(&self) -> Vec<String> {
        let made = self.mods.iter().flat_map(|m| {
            m.characters.iter().filter_map(|c| c.pack.clone().ok()).chain(m.levels.as_ref().and_then(|l| l.pack.clone().ok()))
        });
        self.packs.iter().cloned().chain(made).chain(self.received.iter().map(|r| r.pack.clone())).collect()
    }
}

/// A name a file can have on every system: its letters, digits and a few others, the rest _.
fn file_name(name: &str) -> String {
    let name: String = name.chars().map(|c| if c.is_alphanumeric() || " -_.,!'()[]".contains(c) { c } else { '_' }).collect();
    let name = name.trim().trim_start_matches('.').to_string();
    if name.is_empty() { "character".into() } else { name }
}

/// What a mod's files were when its packs were made: their paths, sizes and times, as one number.
fn fingerprint(path: &Path) -> String {
    let stamp = |p: &Path| {
        std::fs::symlink_metadata(p).map_or(String::new(), |m| {
            let time = m.modified().ok().and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok()).unwrap_or_default();
            format!("{} {}", m.len(), time.as_nanos())
        })
    };
    let mut lines = vec![];
    match Source::open(path) {
        Ok(Source::Folder(dir)) => {
            for p in Source::Folder(dir.clone()).paths() {
                lines.push(format!("{p} {}", stamp(&dir.join(&p))));
            }
        }
        _ => lines.push(stamp(path)),
    }
    format!("{:08x}", crate::packs::crc32(&[lines.join("\n").as_bytes()]))
}

/// Makes a mod's characters packs in `out` (a pack each, those of another conversion there removed), telling
/// `progress` how far it is; its listing.
pub fn convert_to(path: &Path, out: &Path, mut progress: impl FnMut(usize, usize) -> bool) -> Result<Mod, String> {
    let file = path.file_name().map_or(String::new(), |f| f.to_string_lossy().into_owned());
    let source = Source::open(path)?;
    let found = convert::characters(&source)?;
    let mut listing =
        Mod { name: source.name().unwrap_or_else(|| file.clone()), file, state: State::Done, characters: vec![], levels: None, errors: found.errors };
    std::fs::create_dir_all(out).map_err(|e| format!("{}: {e}", out.display()))?;
    let (mut written, mut clips) = (vec![], convert::Clips::default());
    for (i, c) in found.characters.iter().enumerate() {
        if !progress(i, found.characters.len()) {
            return Err("stopped".into());
        }
        let mut c = c.clone();
        let mut issues = vec![];
        if c.name.len() > NAME_MAX {
            let mut end = NAME_MAX;
            while !c.name.is_char_boundary(end) {
                end -= 1;
            }
            issues.push(format!("its name cut to {NAME_MAX} bytes, from {}", c.name));
            c.name.truncate(end);
        }
        let pack = convert::convert(&source, &c, &mut clips).and_then(|(pack, more)| {
            issues.extend(more);
            let mut name = file_name(&c.name);
            while written.contains(&name) || name == LEVELS_PACK {
                name += " 2";
            }
            std::fs::write(out.join(format!("{name}.pack")), pack).map_err(|e| format!("it can't be written ({e})"))?;
            written.push(name.clone());
            Ok(format!("{name}.pack"))
        });
        listing.characters.push(Character { name: c.name.clone(), costume_of: c.costume_of.clone(), pack, issues });
    }
    // its levels, one pack of them all, in their files' order (the console numbers them so)
    let mut levels: Vec<(String, Vec<u8>)> = vec![];
    let mut paths: Vec<String> = source.paths().into_iter().filter(|p| p.starts_with("levels/") && p.to_lowercase().ends_with(".lvl")).collect();
    paths.sort();
    for p in paths {
        if let Some(Ok(raw)) = source.read(&p) {
            levels.push((p, raw));
        }
    }
    if !levels.is_empty() {
        let pack = format!("{LEVELS_PACK}.pack");
        listing.levels = Some(match convert::level_pack(&levels) {
            Ok((bytes, names, issues)) => match std::fs::write(out.join(&pack), bytes) {
                Ok(()) => {
                    written.push(LEVELS_PACK.to_string());
                    Levels { names, pack: Ok(pack), issues }
                }
                Err(e) => Levels { names, pack: Err(format!("it can't be written ({e})")), issues },
            },
            Err(why) => Levels { names: vec![], pack: Err(why), issues: vec![] },
        });
    }
    // another conversion's packs
    for entry in std::fs::read_dir(out).into_iter().flatten().flatten() {
        let name = entry.file_name().to_string_lossy().into_owned();
        if let Some(stem) = name.strip_suffix(".pack")
            && !written.iter().any(|w| w == stem)
        {
            let _ = std::fs::remove_file(entry.path());
        }
    }
    Ok(listing)
}

/// A mod of the folder (`file`) made packs in its converted/, and indexed as the folder's thread does, which then takes
/// them as they are: for a guest's app making its own of a host's mod.
pub fn make(folder: &Path, file: &str) -> Result<Mod, String> {
    let print = fingerprint(&folder.join(file));
    let m = convert_to(&folder.join(file), &folder.join(CONVERTED).join(file), |_, _| true)?;
    write_index(folder, &m, &print);
    indexed(folder, file, &print).ok_or_else(|| format!("{file}: its packs made, but not indexed"))
}

fn index_path(folder: &Path, file: &str) -> PathBuf {
    folder.join(CONVERTED).join(file).join("index.json")
}

/// A mod's listing from its index, if that's of the mod as it is and of this converter.
fn indexed(folder: &Path, file: &str, fingerprint: &str) -> Option<Mod> {
    let index: serde_json::Value = serde_json::from_slice(&std::fs::read(index_path(folder, file)).ok()?).ok()?;
    if index["source"] != fingerprint || index["converter"] != convert::identity() {
        return None;
    }
    let strings = |v: &serde_json::Value| v.as_array().map_or(vec![], |a| a.iter().filter_map(|s| s.as_str().map(String::from)).collect());
    let characters = index["characters"]
        .as_array()?
        .iter()
        .map(|c| Character {
            name: c["name"].as_str().unwrap_or_default().into(),
            costume_of: c["costume_of"].as_str().map(String::from),
            pack: match c["pack"].as_str() {
                Some(pack) => Ok(format!("{CONVERTED}/{file}/{pack}")),
                None => Err(c["problem"].as_str().unwrap_or_default().into()),
            },
            issues: strings(&c["issues"]),
        })
        .collect();
    let l = &index["levels"];
    let levels = l.is_object().then(|| Levels {
        names: strings(&l["names"]),
        pack: match l["pack"].as_str() {
            Some(pack) => Ok(format!("{CONVERTED}/{file}/{pack}")),
            None => Err(l["problem"].as_str().unwrap_or_default().into()),
        },
        issues: strings(&l["issues"]),
    });
    Some(Mod { file: file.into(), name: index["name"].as_str()?.into(), state: State::Done, characters, levels, errors: strings(&index["errors"]) })
}

fn write_index(folder: &Path, m: &Mod, fingerprint: &str) {
    let characters: Vec<serde_json::Value> = m
        .characters
        .iter()
        .map(|c| {
            let (pack, problem) = match &c.pack {
                Ok(path) => (path.rsplit('/').next(), None),
                Err(why) => (None, Some(why)),
            };
            serde_json::json!({ "name": c.name, "costume_of": c.costume_of, "pack": pack, "problem": problem, "issues": c.issues })
        })
        .collect();
    let levels = m.levels.as_ref().map(|l| {
        let (pack, problem) = match &l.pack {
            Ok(path) => (path.rsplit('/').next(), None),
            Err(why) => (None, Some(why)),
        };
        serde_json::json!({ "names": l.names, "pack": pack, "problem": problem, "issues": l.issues })
    });
    let index = serde_json::json!({
        "source": fingerprint, "converter": convert::identity(), "name": m.name, "errors": m.errors, "characters": characters,
        "levels": levels,
    });
    let _ = std::fs::write(index_path(folder, &m.file), serde_json::to_vec_pretty(&index).unwrap());
}

/// The folder's packs and mods (a mod: a folder with scripts at its top, or a zip), by name.
fn look(folder: &Path) -> (Vec<String>, Vec<String>) {
    let (mut packs, mut mods) = (vec![], vec![]);
    for entry in std::fs::read_dir(folder).into_iter().flatten().flatten() {
        let name = entry.file_name().to_string_lossy().into_owned();
        // a Mac leaves ._luigi.pack beside luigi.pack on a disk that isn't its own kind
        if name.starts_with('.') || name == CONVERTED {
            continue;
        }
        let Ok(kind) = entry.file_type() else { continue };
        let scripts = || std::fs::read_dir(entry.path()).into_iter().flatten().flatten().any(|e| e.file_name().to_string_lossy().ends_with(".lua"));
        if kind.is_file() && name.ends_with(".pack") {
            packs.push(name);
        } else if (kind.is_file() && name.to_lowercase().ends_with(".zip")) || (kind.is_dir() && scripts()) {
            mods.push(name);
        }
    }
    packs.sort();
    mods.sort_by_key(|m| m.to_lowercase());
    (packs, mods)
}

/// The packs hosts have sent, by their characters' names, but those of the same checksum as one of `own` (paths in
/// the folder).
fn received(folder: &Path, own: &[String]) -> Vec<Received> {
    let own: Vec<u32> = own.iter().filter_map(|p| crate::packs::summary(&folder.join(p))).map(|(checksum, _)| checksum).collect();
    let mut received: Vec<Received> = std::fs::read_dir(folder.join(crate::packs::RECEIVED))
        .into_iter()
        .flatten()
        .flatten()
        .filter_map(|entry| {
            let name = entry.file_name().to_string_lossy().into_owned();
            if name.starts_with('.') || !name.ends_with(".pack") {
                return None;
            }
            let (checksum, characters) = crate::packs::summary(&entry.path())?;
            (!own.contains(&checksum)).then(|| Received { pack: format!("{}/{name}", crate::packs::RECEIVED), characters })
        })
        .collect();
    received.sort_by_key(|r| (r.characters.join(", ").to_lowercase(), r.pack.clone()));
    received
}

/// The packs weighed so far, by path: their files' sizes and times then, and their weights.
type Weighed = HashMap<String, (u64, Option<std::time::SystemTime>, Option<Weight>)>;

/// Each of `packs`' weight (paths in the folder), a file read again only when it's changed since it was weighed.
fn weigh(folder: &Path, packs: &[String], weighed: &mut Weighed) -> BTreeMap<String, Weight> {
    let mut now = Weighed::new();
    for pack in packs {
        let Ok(file) = std::fs::metadata(folder.join(pack)) else { continue };
        let stamp = (file.len(), file.modified().ok());
        let weight = match weighed.get(pack) {
            Some(&(len, time, weight)) if (len, time) == stamp => weight,
            _ => std::fs::read(folder.join(pack)).ok().and_then(|file| crate::packs::weight(&file)),
        };
        now.insert(pack.clone(), (stamp.0, stamp.1, weight));
    }
    *weighed = now;
    weighed.iter().filter_map(|(pack, &(_, _, weight))| Some((pack.clone(), weight?))).collect()
}

/// Removes the packs made of mods no longer in the folder (`mods`: those that are; a name the same but for its
/// letters' case is the same mod, as on a Mac's disk).
fn forget(folder: &Path, mods: &[String]) {
    let mods: Vec<String> = mods.iter().map(|m| m.to_lowercase()).collect();
    for entry in std::fs::read_dir(folder.join(CONVERTED)).into_iter().flatten().flatten() {
        let name = entry.file_name().to_string_lossy().to_lowercase();
        if entry.file_type().is_ok_and(|t| t.is_dir()) && !mods.contains(&name) {
            let _ = std::fs::remove_dir_all(entry.path());
        }
    }
}

/// The folder, looked in by a thread of its own until this goes.
pub struct Library {
    folder: PathBuf,
    listing: Arc<Mutex<Listing>>,
    stop: Arc<AtomicBool>,
}

impl Library {
    /// `changed` is called when the listing is.
    pub fn watch(folder: PathBuf, changed: impl Fn() + Send + 'static) -> Library {
        let listing = Arc::new(Mutex::new(Listing::default()));
        let stop = Arc::new(AtomicBool::new(false));
        let (shared, stopped, looked_in) = (listing.clone(), stop.clone(), folder.clone());
        std::thread::spawn(move || {
            let folder = looked_in;
            let publish = |l: &Listing| {
                *shared.lock().unwrap() = l.clone();
                changed();
            };
            let mut known: Vec<(String, String, Mod)> = vec![]; // each mod's file, fingerprint and listing
            let mut weighed = Weighed::new();
            while !stopped.load(Ordering::Relaxed) {
                let (packs, files) = look(&folder);
                forget(&folder, &files);
                // the weights as they were, until they're weighed again (a mod's packs being made meanwhile)
                let mut listing = Listing { packs, weights: shared.lock().unwrap().weights.clone(), ..Listing::default() };
                for file in &files {
                    let path = folder.join(file);
                    let print = fingerprint(&path);
                    let m = match known.iter().find(|k| k.0 == *file && k.1 == print).map(|k| k.2.clone()) {
                        Some(m) => m,
                        None => match indexed(&folder, file, &print) {
                            Some(m) => m,
                            None => {
                                let mut converting =
                                    Mod { file: file.clone(), name: file.clone(), state: State::Converting { done: 0, of: 0 }, characters: vec![], levels: None, errors: vec![] };
                                let out = folder.join(CONVERTED).join(file);
                                let made = convert_to(&path, &out, |done, of| {
                                    converting.state = State::Converting { done, of };
                                    let mut now = listing.clone();
                                    now.mods.push(converting.clone());
                                    publish(&now);
                                    !stopped.load(Ordering::Relaxed)
                                });
                                if stopped.load(Ordering::Relaxed) {
                                    return;
                                }
                                match made {
                                    Ok(m) => {
                                        write_index(&folder, &m, &print);
                                        indexed(&folder, file, &print).unwrap_or(m)
                                    }
                                    Err(why) => Mod { state: State::Failed(why), ..converting },
                                }
                            }
                        },
                    };
                    known.retain(|k| k.0 != *file);
                    known.push((file.clone(), print, m.clone()));
                    listing.mods.push(m);
                }
                listing.received = received(&folder, &listing.all_packs());
                listing.weights = weigh(&folder, &listing.all_packs(), &mut weighed);
                publish(&listing);
                let start = std::time::Instant::now();
                while start.elapsed() < LOOK_EVERY && !stopped.load(Ordering::Relaxed) {
                    std::thread::sleep(Duration::from_millis(100));
                }
            }
        });
        Library { folder, listing, stop }
    }

    pub fn listing(&self) -> Listing {
        self.listing.lock().unwrap().clone()
    }

    /// Deletes a received pack (one listed), and lists it no more.
    pub fn delete(&self, pack: &str) -> Result<(), String> {
        let mut listing = self.listing.lock().unwrap();
        if !listing.received.iter().any(|r| r.pack == pack) {
            return Ok(());
        }
        let path = self.folder.join(pack);
        std::fs::remove_file(&path).map_err(|e| format!("Can't delete {}: {e}", path.display()))?;
        listing.received.retain(|r| r.pack != pack);
        Ok(())
    }
}

impl Drop for Library {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Relaxed);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_folder_has_its_pack_files_and_its_mods_zips_and_folders_with_scripts() {
        let dir = std::env::temp_dir().join(format!("sm64coopdx-online-library-{}", std::process::id()));
        for d in ["folder.pack", "Mod Folder", "Not a mod", "converted/Mod Folder"] {
            std::fs::create_dir_all(dir.join(d)).unwrap();
        }
        for f in ["wario.pack", "luigi.pack", "._luigi.pack", "notes.txt", "a mod.zip", "Mod Folder/main.lua", "Not a mod/readme.txt"] {
            std::fs::write(dir.join(f), b"").unwrap();
        }
        // mods by name, its letters' case left aside
        assert_eq!(look(&dir), (vec!["luigi.pack".to_string(), "wario.pack".into()], vec!["a mod.zip".to_string(), "Mod Folder".into()]));
        assert_eq!(look(&dir.join("missing")), (vec![], vec![]));
    }

    fn folder(test: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("sm64coopdx-online-library-{test}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    /// A mod's levels: a level file that isn't one listed with why its levels have no pack, through its index too; a
    /// character's that would be named as their pack isn't.
    #[test]
    fn a_mod_s_levels_are_listed_with_their_pack_or_why_not() {
        let dir = folder("levels");
        let m = dir.join("Game Mod");
        std::fs::create_dir_all(m.join("levels")).unwrap();
        std::fs::write(m.join("main.lua"), b"-- name: Game Mod\n").unwrap();
        std::fs::write(m.join("levels/level_a_entry.lvl"), b"not a level").unwrap();
        let listing = convert_to(&m, &dir.join(CONVERTED).join("Game Mod"), |_, _| true).unwrap();
        let levels = listing.levels.as_ref().unwrap();
        assert!(levels.pack.is_err() && listing.characters.is_empty(), "{:?}", levels.pack);
        write_index(&dir, &listing, "print");
        let again = indexed(&dir, "Game Mod", "print").unwrap();
        assert_eq!(again.levels.unwrap().pack, levels.pack);
        // no levels: none
        std::fs::remove_dir_all(m.join("levels")).unwrap();
        assert!(convert_to(&m, &dir.join(CONVERTED).join("Game Mod"), |_, _| true).unwrap().levels.is_none());
    }

    /// Flood Expanded's zip (FLOOD_ZIP): its 11 levels one pack, as convert-level makes it of the same files, which the
    /// app's check takes.
    #[test]
    #[ignore]
    fn flood_s_levels_are_its_pack() {
        let zip = PathBuf::from(std::env::var("FLOOD_ZIP").unwrap());
        let dir = folder("flood");
        let out = dir.join(CONVERTED).join("flood.zip");
        let listing = convert_to(&zip, &out, |_, _| true).unwrap();
        let levels = listing.levels.unwrap();
        println!("{}: {} levels {:?}, {} issues", listing.name, levels.names.len(), levels.names, levels.issues.len());
        assert_eq!(levels.names.len(), 11);
        let pack = std::fs::read(out.join(levels.pack.unwrap())).unwrap();
        let source = Source::open(&zip).unwrap();
        let mut files: Vec<String> = source.paths().into_iter().filter(|p| p.starts_with("levels/") && p.ends_with(".lvl")).collect();
        files.sort();
        let files: Vec<(String, Vec<u8>)> = files.into_iter().map(|p| (p.clone(), source.read(&p).unwrap().unwrap())).collect();
        assert!(pack == convert::level_pack(&files).unwrap().0, "the same pack as convert-level's");
        crate::check::pack(&pack).unwrap();
    }

    #[test]
    fn the_packs_of_a_mod_gone_from_the_folder_go_too() {
        let dir = folder("forget");
        for d in ["converted/Kept Mod", "converted/Gone Mod", "converted/renamed mod"] {
            std::fs::create_dir_all(dir.join(d)).unwrap();
            std::fs::write(dir.join(d).join("Toad.pack"), b"").unwrap();
        }
        std::fs::write(dir.join("converted/notes.txt"), b"").unwrap();
        forget(&dir, &["Kept Mod".into(), "Renamed Mod".into()]);
        let mut left: Vec<String> = std::fs::read_dir(dir.join(CONVERTED)).unwrap().map(|e| e.unwrap().file_name().to_string_lossy().into_owned()).collect();
        left.sort();
        // its letters' case aside, the same mod; and nothing but mods' folders goes
        assert_eq!(left, ["Kept Mod", "notes.txt", "renamed mod"]);
        assert!(dir.join("converted/Kept Mod/Toad.pack").exists());
    }

    #[test]
    fn received_packs_are_listed_by_their_characters_but_those_one_has() {
        let dir = folder("received");
        std::fs::create_dir_all(dir.join("received")).unwrap();
        let (toad, wario, sonic) = (crate::packs::named_pack(7, &["Toad"], 100), crate::packs::named_pack(7, &["Wario"], 50), crate::packs::named_pack(7, &["Sonic", "Tails"], 10));
        std::fs::write(dir.join("received/0000aaaa.pack"), &wario).unwrap();
        std::fs::write(dir.join("received/0000bbbb.pack"), &sonic).unwrap();
        std::fs::write(dir.join("received/0000cccc.pack"), &toad).unwrap();
        std::fs::write(dir.join("received/notes.txt"), b"").unwrap();
        std::fs::write(dir.join("toad.pack"), &toad).unwrap();
        let listed = received(&dir, &["toad.pack".into()]);
        let listed: Vec<(&str, Vec<String>)> = listed.iter().map(|r| (r.pack.as_str(), r.characters.clone())).collect();
        assert_eq!(listed, [("received/0000bbbb.pack", vec!["Sonic".to_string(), "Tails".into()]), ("received/0000aaaa.pack", vec!["Wario".into()])]);
        let listing = Listing { packs: vec!["toad.pack".into()], received: received(&dir, &[]), ..Listing::default() };
        assert_eq!(listing.all_packs(), ["toad.pack", "received/0000bbbb.pack", "received/0000cccc.pack", "received/0000aaaa.pack"]);
    }

    #[test]
    fn a_received_pack_deleted_is_listed_no_more() {
        let dir = folder("delete");
        std::fs::create_dir_all(dir.join("received")).unwrap();
        std::fs::write(dir.join("received/0000aaaa.pack"), crate::packs::named_pack(7, &["Wario"], 50)).unwrap();
        let library = Library::watch(dir.clone(), || {});
        let start = std::time::Instant::now();
        while library.listing().received.is_empty() {
            assert!(start.elapsed() < Duration::from_secs(5), "never listed");
            std::thread::sleep(Duration::from_millis(20));
        }
        // only what's listed
        library.delete("toad.pack").unwrap();
        library.delete("received/0000aaaa.pack").unwrap();
        assert!(library.listing().received.is_empty());
        assert!(!dir.join("received/0000aaaa.pack").exists());
    }

    #[test]
    fn a_character_s_pack_is_named_as_it_is_where_every_system_takes_it() {
        assert_eq!(file_name("Donkey Kong"), "Donkey Kong");
        assert_eq!(file_name("THE HALL MONITOR!"), "THE HALL MONITOR!");
        assert_eq!(file_name("a/b:c*?"), "a_b_c__");
        assert_eq!(file_name("..."), "character");
    }

    /// A mod made packs as the window's thread makes them, and listed again from its index: CONVERT_PACK, Extra
    /// Characters PLUS's in build/packs unless named.
    #[test]
    #[ignore]
    fn a_mod_s_packs_are_made_and_listed_from_its_index() {
        let repo = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
        let source = repo.join(std::env::var("CONVERT_PACK").unwrap_or("build/packs/extra-characters-plus".into()));
        let folder = std::env::temp_dir().join(format!("sm64coopdx-online-made-{}", std::process::id()));
        let file = source.file_name().unwrap().to_string_lossy().into_owned();
        let out = folder.join(CONVERTED).join(&file);
        let made = convert_to(&source, &out, |_, _| true).unwrap();
        let print = fingerprint(&source);
        write_index(&folder, &made, &print);
        let listed = indexed(&folder, &file, &print).unwrap();
        assert_eq!(listed.name, made.name);
        for (a, b) in listed.characters.iter().zip(&made.characters) {
            println!("{}: {:?}", a.name, a.pack);
            assert_eq!((&a.name, a.pack.as_ref().ok().map(|p| p.rsplit('/').next().unwrap())), (&b.name, b.pack.as_deref().ok()));
        }
        let packs: Vec<PathBuf> = listed.characters.iter().filter_map(|c| c.pack.as_ref().ok()).map(|p| folder.join(p)).collect();
        assert!(!packs.is_empty());
        crate::packs::load(&packs).unwrap();
        // another fingerprint, or another converter's index, isn't the mod's packs
        assert!(indexed(&folder, &file, "other").is_none());
    }
}
