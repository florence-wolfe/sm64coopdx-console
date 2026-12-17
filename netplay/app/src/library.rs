//! The player's character packs folder (gui.rs's Settings): the pack files in it, and Character Select's mods in
//! it (folders and zips, as coopdx's mods folder has them), each made packs here (convert/), a pack a character,
//! kept in the folder's converted/ under the mod's name with an index of them, and made again when the mod
//! changes or the app's converter does. A thread looks in the folder every few seconds and makes what's new.

use crate::convert::{self, Source};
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
}

#[derive(Clone)]
pub struct Mod {
    /// Its folder's or zip's name.
    pub file: String,
    /// Its name as coopdx shows it, or its file's.
    pub name: String,
    pub state: State,
    pub characters: Vec<Character>,
    /// Its scripts' that failed.
    pub errors: Vec<String>,
}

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
    /// Every pack, the folder's own and those made of its mods, by its path in the folder: the order they're listed
    /// and sent in.
    pub fn all_packs(&self) -> Vec<String> {
        let made = self.mods.iter().flat_map(|m| &m.characters).filter_map(|c| c.pack.clone().ok());
        self.packs.iter().cloned().chain(made).collect()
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
        Mod { name: source.name().unwrap_or_else(|| file.clone()), file, state: State::Done, characters: vec![], errors: found.errors };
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
            while written.contains(&name) {
                name += " 2";
            }
            std::fs::write(out.join(format!("{name}.pack")), pack).map_err(|e| format!("it can't be written ({e})"))?;
            written.push(name.clone());
            Ok(format!("{name}.pack"))
        });
        listing.characters.push(Character { name: c.name.clone(), costume_of: c.costume_of.clone(), pack, issues });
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
    Some(Mod { file: file.into(), name: index["name"].as_str()?.into(), state: State::Done, characters, errors: strings(&index["errors"]) })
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
    let index = serde_json::json!({
        "source": fingerprint, "converter": convert::identity(), "name": m.name, "errors": m.errors, "characters": characters,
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

/// The folder, looked in by a thread of its own until this goes.
pub struct Library {
    listing: Arc<Mutex<Listing>>,
    stop: Arc<AtomicBool>,
}

impl Library {
    /// `changed` is called when the listing is.
    pub fn watch(folder: PathBuf, changed: impl Fn() + Send + 'static) -> Library {
        let listing = Arc::new(Mutex::new(Listing::default()));
        let stop = Arc::new(AtomicBool::new(false));
        let (shared, stopped) = (listing.clone(), stop.clone());
        std::thread::spawn(move || {
            let publish = |l: &Listing| {
                *shared.lock().unwrap() = l.clone();
                changed();
            };
            let mut known: Vec<(String, String, Mod)> = vec![]; // each mod's file, fingerprint and listing
            while !stopped.load(Ordering::Relaxed) {
                let (packs, files) = look(&folder);
                let mut listing = Listing { packs, mods: vec![] };
                for file in &files {
                    let path = folder.join(file);
                    let print = fingerprint(&path);
                    let m = match known.iter().find(|k| k.0 == *file && k.1 == print).map(|k| k.2.clone()) {
                        Some(m) => m,
                        None => match indexed(&folder, file, &print) {
                            Some(m) => m,
                            None => {
                                let mut converting = Mod { file: file.clone(), name: file.clone(), state: State::Converting { done: 0, of: 0 }, characters: vec![], errors: vec![] };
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
                publish(&listing);
                let start = std::time::Instant::now();
                while start.elapsed() < LOOK_EVERY && !stopped.load(Ordering::Relaxed) {
                    std::thread::sleep(Duration::from_millis(100));
                }
            }
        });
        Library { listing, stop }
    }

    pub fn listing(&self) -> Listing {
        self.listing.lock().unwrap().clone()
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
