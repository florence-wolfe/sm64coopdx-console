//! A mod's files, as the player has it: a folder, or a zip of one (the mod in it, or in a folder in it). Read
//! as asked for, by their paths in the mod's folder (with /), with their letters' case as the files' or, as
//! coopdx on Windows and macOS finds them, not.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

/// The most a file may be uncompressed, and a mod's files may be in number.
const MOST_BYTES: usize = 64 << 20;
const MOST_FILES: usize = 20_000;

/// A zip entry: where its data is, how it's stored.
pub struct Entry {
    at: usize,
    method: u16,
    compressed: usize,
    size: usize,
    crc: u32,
}

pub enum Source {
    Folder(PathBuf),
    /// (its folder in the zip, if it's in one)
    Zip { bytes: Vec<u8>, entries: BTreeMap<String, Entry>, folder: Option<String> },
}

fn u16_at(b: &[u8], at: usize) -> Option<u16> {
    Some(u16::from_le_bytes(b.get(at..at + 2)?.try_into().unwrap()))
}

fn u32_at(b: &[u8], at: usize) -> Option<u32> {
    Some(u32::from_le_bytes(b.get(at..at + 4)?.try_into().unwrap()))
}

/// A zip's entries, by their paths (directories left out).
fn zip_entries(b: &[u8]) -> Option<BTreeMap<String, Entry>> {
    // the end of its central directory: the last of its signatures, its comment at most 64 KB after it
    let end = (b.len().saturating_sub(22 + 0xFFFF)..=b.len().checked_sub(22)?).rev().find(|&i| u32_at(b, i) == Some(0x0605_4B50))?;
    let (count, mut at) = (u16_at(b, end + 10)? as usize, u32_at(b, end + 16)? as usize);
    let mut entries = BTreeMap::new();
    for _ in 0..count {
        if u32_at(b, at)? != 0x0201_4B50 {
            return None;
        }
        let (flags, method, crc) = (u16_at(b, at + 8)?, u16_at(b, at + 10)?, u32_at(b, at + 16)?);
        let (compressed, size) = (u32_at(b, at + 20)? as usize, u32_at(b, at + 24)? as usize);
        let (name_len, extra, comment) = (u16_at(b, at + 28)? as usize, u16_at(b, at + 30)? as usize, u16_at(b, at + 32)? as usize);
        let local = u32_at(b, at + 42)? as usize;
        let name = String::from_utf8_lossy(b.get(at + 46..at + 46 + name_len)?).replace('\\', "/");
        at += 46 + name_len + extra + comment;
        // an encrypted one, or a zip64's (a mod is far smaller), can't be read
        if name.ends_with('/') || flags & 1 != 0 || compressed == 0xFFFF_FFFF || size > MOST_BYTES {
            continue;
        }
        if u32_at(b, local)? != 0x0403_4B50 {
            return None;
        }
        let data = local + 30 + u16_at(b, local + 26)? as usize + u16_at(b, local + 28)? as usize;
        entries.insert(name, Entry { at: data, method, compressed, size, crc });
        if entries.len() > MOST_FILES {
            return None;
        }
    }
    Some(entries)
}

/// An entry's file.
fn entry(zip: &[u8], path: &str, e: &Entry) -> Option<Result<Vec<u8>, String>> {
    let data = zip.get(e.at..e.at + e.compressed)?;
    let out = match e.method {
        0 => Ok(data.to_vec()),
        8 => miniz_oxide::inflate::decompress_to_vec_with_limit(data, e.size).map_err(|_| format!("{path} is damaged in its zip")),
        m => Err(format!("{path} is compressed in a way this doesn't read ({m})")),
    };
    Some(out.and_then(|d| if crate::packs::crc32(&[&d]) == e.crc { Ok(d) } else { Err(format!("{path} is damaged in its zip")) }))
}

/// The files of a zip of the app's own (compiler.rs's) in `dir`, to be run: those that aren't there already, of their sizes.
pub fn unpack(zip: &[u8], dir: &Path) -> Result<(), String> {
    for (path, e) in &zip_entries(zip).ok_or("it isn't a zip this can read")? {
        let to = dir.join(path);
        if std::fs::metadata(&to).is_ok_and(|m| m.is_file() && m.len() == e.size as u64) {
            continue;
        }
        let data = entry(zip, path, e).ok_or_else(|| format!("{path} is damaged in its zip"))??;
        // (whole or not at all, another of the app doing the same)
        let part = dir.join(format!("{path}.{}", std::process::id()));
        let written = std::fs::create_dir_all(to.parent().unwrap()).and_then(|()| std::fs::write(&part, data));
        #[cfg(unix)]
        let written = written.and_then(|()| {
            use std::os::unix::fs::PermissionsExt;
            std::fs::set_permissions(&part, std::fs::Permissions::from_mode(0o755))
        });
        written.and_then(|()| std::fs::rename(&part, &to)).map_err(|e| format!("{}: {e}", to.display()))?;
    }
    Ok(())
}

impl Source {
    /// A mod's folder, or its zip: the mod is where its first scripts are (the shallowest folder with a .lua).
    pub fn open(path: &Path) -> Result<Source, String> {
        if path.is_dir() {
            return Ok(Source::Folder(path.to_path_buf()));
        }
        let bytes = std::fs::read(path).map_err(|e| format!("it can't be read ({e})"))?;
        let entries = zip_entries(&bytes).ok_or("it isn't a zip this can read")?;
        let root = entries
            .keys()
            .filter(|p| p.ends_with(".lua"))
            .map(|p| p.rfind('/').map_or("", |i| &p[..=i]))
            .min_by_key(|dir| (dir.matches('/').count(), *dir))
            .unwrap_or("")
            .to_string();
        let entries = entries.into_iter().filter_map(|(p, e)| Some((p.strip_prefix(&root)?.to_string(), e))).collect();
        let folder = root.trim_end_matches('/').rsplit('/').next().filter(|f| !f.is_empty()).map(String::from);
        Ok(Source::Zip { bytes, entries, folder })
    }

    /// Its folder's name, by which coopdx knows it: the one in its zip, or if it's in none there the zip's (`path`'s).
    pub fn folder(&self, path: &Path) -> String {
        match self {
            Source::Zip { folder: Some(folder), .. } => folder.clone(),
            Source::Zip { .. } => path.file_stem().unwrap_or_default().to_string_lossy().into_owned(),
            Source::Folder(dir) => dir.file_name().unwrap_or_default().to_string_lossy().into_owned(),
        }
    }

    /// Every file's path.
    pub fn paths(&self) -> Vec<String> {
        match self {
            Source::Zip { entries, .. } => entries.keys().cloned().collect(),
            Source::Folder(dir) => {
                let (mut out, mut todo) = (vec![], vec![PathBuf::new()]);
                while let Some(rel) = todo.pop() {
                    let Ok(read) = std::fs::read_dir(dir.join(&rel)) else { continue };
                    for e in read.flatten() {
                        let Ok(kind) = e.file_type() else { continue };
                        let rel = rel.join(e.file_name());
                        if kind.is_dir() && rel.components().count() < 8 {
                            todo.push(rel);
                        } else if kind.is_file() {
                            out.push(rel.to_string_lossy().replace('\\', "/"));
                        }
                        if out.len() > MOST_FILES {
                            return out;
                        }
                    }
                }
                out.sort();
                out
            }
        }
    }

    fn read_exact(&self, path: &str) -> Option<Result<Vec<u8>, String>> {
        match self {
            Source::Folder(dir) => {
                // within the mod's folder: no .. nor a path from the root
                if path.split('/').any(|p| p == ".." || p.is_empty()) || path.contains(':') {
                    return None;
                }
                let file = dir.join(path);
                let size = std::fs::symlink_metadata(&file).ok().filter(|m| m.is_file())?.len() as usize;
                Some(if size > MOST_BYTES { Err(format!("{path} is too big")) } else { std::fs::read(&file).map_err(|e| format!("{path}: {e}")) })
            }
            Source::Zip { bytes, entries, .. } => entry(bytes, path, entries.get(path)?),
        }
    }

    /// A file, by its path, its letters' case as given or not; None if there's none.
    pub fn read(&self, path: &str) -> Option<Result<Vec<u8>, String>> {
        if let Some(r) = self.read_exact(path) {
            return Some(r);
        }
        let lower = path.to_lowercase();
        let other = self.paths().into_iter().find(|p| p.to_lowercase() == lower)?;
        self.read_exact(&other)
    }

    /// Its scripts (.lua and .luac), by path.
    pub fn scripts(&self) -> Result<BTreeMap<String, Vec<u8>>, String> {
        let mut out = BTreeMap::new();
        for p in self.paths().into_iter().filter(|p| p.ends_with(".lua") || p.ends_with(".luac")) {
            if let Some(data) = self.read_exact(&p) {
                out.insert(p, data?);
            }
        }
        Ok(out)
    }

    /// Its name as coopdx shows it (main.lua's "-- name:", its colors left out), if it gives one.
    pub fn name(&self) -> Option<String> {
        let main = self.read("main.lua")?.ok()?;
        let text = String::from_utf8_lossy(&main);
        let line = text.lines().find_map(|l| l.trim().strip_prefix("-- name:"))?;
        Some(shown(line)).filter(|n| !n.is_empty())
    }
}

/// A mod's name as coopdx shows it: its colors (\#rrggbb\, as headers write them \\#rrggbb\\ too) left out.
fn shown(line: &str) -> String {
    let line = line.trim().replace("\\\\", "\\");
    let mut name = String::new();
    let mut rest = line.as_str();
    while let Some(at) = rest.find("\\#") {
        name += &rest[..at];
        rest = rest[at + 2..].find('\\').map_or("", |end| &rest[at + 2 + end + 1..]);
    }
    name += rest;
    name.trim().to_string()
}

#[cfg(test)]
mod tests {
    use super::shown;

    /// A name's colors left out, written either way, and the rest as it is.
    #[test]
    fn a_name_without_its_colors() {
        assert_eq!(shown(r" Flood \\#39c5ff\\Expanded"), "Flood Expanded");
        assert_eq!(shown(r"\#ff0000\Red \#00ff00\Green"), "Red Green");
        assert_eq!(shown(r"[CS] Kris"), "[CS] Kris");
        assert_eq!(shown(r"Broken \#ff0000"), "Broken");
    }
}
