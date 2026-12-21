//! Mods from their pages' addresses: the player gives one (a mod's page on mods.sm64coopdx.com, or a zip's own
//! address), and its file is downloaded into the packs folder, where the library makes it packs as it does a mod put
//! there (library.rs). A page's mod is the version its history lists first, by that version's own download address, so
//! that it's that version's file whenever it's got again; each file's named by where it's from (no two mods alike, no
//! name the player picks, no spaces), and the folder's downloaded.json keeps each one's addresses and SHA-256, which tell another
//! player's app the same file. What's downloaded is only read (source.rs reads a zip where it is), never run but as
//! the converter runs a mod's scripts.

use std::io::Read;
use std::path::Path;
use std::time::Duration;

/// The folder's record of the mods downloaded into it.
pub const INDEX: &str = "downloaded.json";
const SITE: &str = "https://mods.sm64coopdx.com/mods/";
/// The most a mod's file may be (source.rs's MOST_BYTES).
const MOST_BYTES: u64 = 64 << 20;
const TIMEOUT: Duration = Duration::from_secs(120);

#[derive(Clone, Debug, PartialEq)]
pub struct Downloaded {
    /// The address the player gave.
    pub page: String,
    /// Its file's: a version's own on mods.sm64coopdx.com.
    pub from: String,
    /// Its file's name in the folder.
    pub file: String,
    pub sha256: String,
}

/// A mods.sm64coopdx.com mod's name and number in its addresses ("flood-expanded.23"), if `url` is one of its pages.
fn site_mod(url: &str) -> Option<&str> {
    let rest = url.strip_prefix(SITE)?;
    let name = rest.split(['/', '?', '#']).next()?;
    (!name.is_empty() && name.contains('.')).then_some(name)
}

/// A version's own download address in a page's text: the first there of the mod's (its history's newest).
fn first_version(html: &str, name: &str) -> Option<u32> {
    let link = format!("/mods/{name}/version/");
    let at = html.find(&link)? + link.len();
    let rest = &html[at..];
    let id = &rest[..rest.find(|c: char| !c.is_ascii_digit())?];
    rest[id.len()..].starts_with("/download").then(|| id.parse().ok()).flatten()
}

/// Where `page`'s file is and what it's called in the folder: a mods.sm64coopdx.com mod's version (the one the address
/// names, else its history's newest), else the address itself, an https one.
fn resolve(page: &str, get: &dyn Fn(&str) -> Result<String, String>) -> Result<(String, String), String> {
    let page = page.trim();
    if let Some(name) = site_mod(page) {
        let id = match page.split_once("/version/") {
            Some((_, rest)) => rest.split('/').next().and_then(|id| id.parse::<u32>().ok()),
            None => first_version(&get(&format!("{SITE}{name}/history"))?, name),
        };
        let id = id.ok_or_else(|| format!("{page}: no version of it to download on its page"))?;
        return Ok((format!("{SITE}{name}/version/{id}/download"), format!("{name}-v{id}.zip")));
    }
    let Some(rest) = page.strip_prefix("https://") else {
        return Err(format!("{page}: not an https address"));
    };
    let last = rest.split(['?', '#']).next().unwrap_or_default().rsplit('/').next().unwrap_or_default();
    let name: String = format!("{}_{last}", rest.split('/').next().unwrap_or_default())
        .chars()
        .map(|c| if c.is_alphanumeric() || "-_.".contains(c) { c } else { '_' })
        .collect();
    let name = if name.to_lowercase().ends_with(".zip") { name } else { format!("{name}.zip") };
    Ok((page.to_string(), name))
}

fn agent() -> ureq::Agent {
    ureq::Agent::config_builder().timeout_global(Some(TIMEOUT)).build().into()
}

fn get_text(url: &str) -> Result<String, String> {
    let mut response = agent()
        .get(url)
        .header("User-Agent", concat!("sm64coopdx-console-online/", env!("CARGO_PKG_VERSION")))
        .call()
        .map_err(|e| format!("{url}: {e}"))?;
    response.body_mut().with_config().limit(4 << 20).read_to_string().map_err(|e| format!("{url}: {e}"))
}

/// `url`'s file, as `file` in `folder` (a zip, at most MOST_BYTES), and its SHA-256.
fn fetch(url: &str, folder: &Path, file: &str) -> Result<String, String> {
    use sha2::{Digest, Sha256};
    use std::io::Write;
    let response = agent()
        .get(url)
        .header("User-Agent", concat!("sm64coopdx-console-online/", env!("CARGO_PKG_VERSION")))
        .call()
        .map_err(|e| format!("{url}: {e}"))?;
    let mut reader = response.into_body().into_reader().take(MOST_BYTES + 1);
    let (mut bytes, mut hasher) = (vec![], Sha256::new());
    reader.read_to_end(&mut bytes).map_err(|e| format!("{url}: {e}"))?;
    if bytes.len() as u64 > MOST_BYTES {
        return Err(format!("{url}: more than {} MB", MOST_BYTES >> 20));
    }
    if !bytes.starts_with(b"PK\x03\x04") {
        return Err(format!("{url}: not a zip"));
    }
    hasher.update(&bytes);
    let partial = folder.join(format!("{file}.part"));
    let io = |e: std::io::Error| format!("{}: {e}", folder.join(file).display());
    std::fs::File::create(&partial).and_then(|mut f| f.write_all(&bytes)).map_err(io)?;
    std::fs::rename(&partial, folder.join(file)).map_err(io)?;
    Ok(hasher.finalize().iter().map(|b| format!("{b:02x}")).collect())
}

/// The mods downloaded into `folder`, as its index has them.
pub fn index(folder: &Path) -> Vec<Downloaded> {
    let Ok(bytes) = std::fs::read(folder.join(INDEX)) else { return vec![] };
    let json: serde_json::Value = serde_json::from_slice(&bytes).unwrap_or_default();
    let text = |v: &serde_json::Value, key: &str| v[key].as_str().map(String::from);
    json.as_array()
        .into_iter()
        .flatten()
        .filter_map(|d| Some(Downloaded { page: text(d, "page")?, from: text(d, "from")?, file: text(d, "file")?, sha256: text(d, "sha256")? }))
        .collect()
}

fn write_index(folder: &Path, all: &[Downloaded]) -> Result<(), String> {
    let json: Vec<serde_json::Value> =
        all.iter().map(|d| serde_json::json!({ "page": d.page, "from": d.from, "file": d.file, "sha256": d.sha256 })).collect();
    std::fs::write(folder.join(INDEX), serde_json::to_vec_pretty(&json).unwrap()).map_err(|e| format!("{}: {e}", folder.join(INDEX).display()))
}

fn add_with(page: &str, folder: &Path, get: &dyn Fn(&str) -> Result<String, String>) -> Result<Downloaded, String> {
    let (from, file) = resolve(page, get)?;
    let mut all = index(folder);
    if let Some(d) = all.iter().find(|d| d.from == from && folder.join(&d.file).is_file()) {
        return Ok(d.clone());
    }
    std::fs::create_dir_all(folder).map_err(|e| format!("{}: {e}", folder.display()))?; // the one the player named
    let sha256 = fetch(&from, folder, &file)?;
    let d = Downloaded { page: page.trim().to_string(), from, file, sha256 };
    all.retain(|o| o.file != d.file);
    all.push(d.clone());
    write_index(folder, &all)?;
    Ok(d)
}

/// Downloads `page`'s mod into `folder` (once: a version already there is that), and keeps it in the index.
pub fn add(page: &str, folder: &Path) -> Result<Downloaded, String> {
    add_with(page, folder, &get_text)
}

/// The mod a pack of the folder's was made of, if it was downloaded: the pack a mod's of converted/FILE/, FILE in the
/// folder's index; its file's download address and SHA-256.
pub fn source_of(pack: &Path) -> Option<sm64coopdx_online_proto::Source> {
    let made = pack.parent()?;
    let converted = made.parent()?;
    if converted.file_name()? != crate::library::CONVERTED {
        return None;
    }
    let file = made.file_name()?.to_str()?;
    let d = index(converted.parent()?).into_iter().find(|d| d.file == file)?;
    Some(sm64coopdx_online_proto::Source { url: d.from, sha256: sha256_bytes(&d.sha256)? })
}

/// A SHA-256 written in hex, as bytes.
pub fn sha256_bytes(hex: &str) -> Option<[u8; 32]> {
    let bytes: Vec<u8> = (0..hex.len()).step_by(2).map(|i| u8::from_str_radix(hex.get(i..i + 2)?, 16).ok()).collect::<Option<_>>()?;
    bytes.try_into().ok()
}

/// Whether `url` is a mods.sm64coopdx.com mod's version's own download address, the only kind a guest's app gets of a
/// host's word (not an address of the host's choosing).
pub fn site_version(url: &str) -> bool {
    let Some(name) = site_mod(url) else { return false };
    let rest = &url[SITE.len() + name.len()..];
    rest.strip_prefix("/version/").and_then(|r| r.strip_suffix("/download")).is_some_and(|id| !id.is_empty() && id.bytes().all(|b| b.is_ascii_digit()))
        && name.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'.' || b == b'_')
}

/// Deletes a downloaded mod's file and its place in the index (the library then forgets its packs).
pub fn remove(folder: &Path, file: &str) -> Result<(), String> {
    let mut all = index(folder);
    if !all.iter().any(|d| d.file == file) {
        return Ok(());
    }
    match std::fs::remove_file(folder.join(file)) {
        Err(e) if e.kind() != std::io::ErrorKind::NotFound => return Err(format!("{}: {e}", folder.join(file).display())),
        _ => {}
    }
    all.retain(|d| d.file != file);
    write_index(folder, &all)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write;
    use std::net::TcpListener;

    fn dir(test: &str) -> std::path::PathBuf {
        let dir = std::env::temp_dir().join(format!("sm64coopdx-online-download-{test}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    /// An address serving `body` once (a GET's answer), on this computer.
    fn serve(body: Vec<u8>) -> String {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            let mut request = [0; 4096];
            let _ = stream.read(&mut request);
            let head = format!("HTTP/1.1 200 OK\r\nContent-Length: {}\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n\r\n", body.len());
            let _ = stream.write_all(head.as_bytes());
            let _ = stream.write_all(&body);
        });
        format!("http://{address}/mod.zip")
    }

    /// A mod's page on the site itself (MOD_PAGE), downloaded into FOLDER: its newest version, once.
    #[test]
    #[ignore]
    fn a_page_on_the_site() {
        let (page, folder) = (std::env::var("MOD_PAGE").unwrap(), std::path::PathBuf::from(std::env::var("FOLDER").unwrap()));
        std::fs::create_dir_all(&folder).unwrap();
        let d = add(&page, &folder).unwrap();
        println!("{d:?}, {} bytes", std::fs::metadata(folder.join(&d.file)).unwrap().len());
        assert_eq!(add(&page, &folder).unwrap(), d, "a version there already isn't downloaded again");
        assert_eq!(index(&folder), [d]);
    }

    /// A mod's page, its history page, a version's address, another site's zip: what's downloaded, and its name.
    #[test]
    fn a_page_s_address_is_its_newest_version_s() {
        let history = r#"<a href="/mods/flood-expanded.23/updates">Updates</a>
            <td><a href="/mods/flood-expanded.23/version/2212/download" class="button">Download</a></td>
            <td><a href="/mods/flood-expanded.23/version/2205/download" class="button">Download</a></td>"#;
        let asked = std::cell::RefCell::new(vec![]);
        let get = |url: &str| {
            asked.borrow_mut().push(url.to_string());
            Ok(history.to_string())
        };
        let newest = ("https://mods.sm64coopdx.com/mods/flood-expanded.23/version/2212/download".to_string(), "flood-expanded.23-v2212.zip".to_string());
        for page in ["https://mods.sm64coopdx.com/mods/flood-expanded.23/", " https://mods.sm64coopdx.com/mods/flood-expanded.23 ", "https://mods.sm64coopdx.com/mods/flood-expanded.23/history"] {
            assert_eq!(resolve(page, &get), Ok(newest.clone()), "{page}");
        }
        assert_eq!(asked.borrow()[0], "https://mods.sm64coopdx.com/mods/flood-expanded.23/history");
        let older = resolve("https://mods.sm64coopdx.com/mods/flood-expanded.23/version/2205/download", &get).unwrap();
        assert_eq!(older.1, "flood-expanded.23-v2205.zip");
        assert_eq!(asked.borrow().len(), 3, "a version's own address isn't looked up");
        assert!(resolve("https://mods.sm64coopdx.com/mods/flood-expanded.23/", &|_| Ok("no versions".into())).is_err());
        let other = resolve("https://example.com/files/My Mod.zip?dl=1", &get).unwrap();
        assert_eq!(other, ("https://example.com/files/My Mod.zip?dl=1".into(), "example.com_My_Mod.zip".into()));
        assert!(resolve("http://example.com/mod.zip", &get).is_err());
        assert!(resolve("file:///etc/passwd", &get).is_err());
    }

    /// Only a site mod's version's own address is one a host may name.
    #[test]
    fn a_host_names_only_a_site_version() {
        assert!(site_version("https://mods.sm64coopdx.com/mods/flood-expanded.23/version/2212/download"));
        for url in [
            "https://mods.sm64coopdx.com/mods/flood-expanded.23/",
            "https://mods.sm64coopdx.com/mods/flood-expanded.23/download",
            "https://mods.sm64coopdx.com/mods/flood-expanded.23/version/22x/download",
            "https://mods.sm64coopdx.com/mods/flood-expanded.23/version/2212/download?x=1",
            "https://mods.sm64coopdx.com/mods/../admin.1/version/1/download",
            "https://mods.sm64coopdx.com.evil.example/mods/a.1/version/1/download",
            "https://example.com/mods/a.1/version/1/download",
        ] {
            assert!(!site_version(url), "{url}");
        }
        assert_eq!(sha256_bytes(&"ab".repeat(32)), Some([0xAB; 32]));
        assert_eq!(sha256_bytes("abc"), None);
    }

    /// A zip downloaded is in the folder with its SHA-256 in the index, once; a file that isn't a zip, or is more than
    /// a mod may be, isn't; and a mod removed is gone from both.
    #[test]
    fn a_download_is_kept_with_its_hash() {
        let folder = dir("kept");
        let zip = [b"PK\x03\x04".as_slice(), &[7; 1000]].concat();
        let url = serve(zip.clone());
        let d = add_with(&url, &folder, &|_| unreachable!()).unwrap_err();
        assert!(d.contains("not an https address"), "{d}");
        let file = "test.zip";
        let sha = fetch(&url, &folder, file).unwrap();
        use sha2::{Digest, Sha256};
        assert_eq!(sha, Sha256::digest(&zip).iter().map(|b| format!("{b:02x}")).collect::<String>());
        assert_eq!(std::fs::read(folder.join(file)).unwrap(), zip);
        assert!(!folder.join("test.zip.part").exists());
        assert!(fetch(&serve(b"<html>log in</html>".to_vec()), &folder, "page.zip").unwrap_err().contains("not a zip"));
        assert!(!folder.join("page.zip").exists());
        let big = [b"PK\x03\x04".as_slice(), &vec![0; (MOST_BYTES + 1) as usize]].concat();
        assert!(fetch(&serve(big), &folder, "big.zip").unwrap_err().contains("more than"));
        // the index: kept, read back, removed
        let d = Downloaded { page: "page".into(), from: url, file: file.into(), sha256: sha };
        write_index(&folder, std::slice::from_ref(&d)).unwrap();
        assert_eq!(index(&folder), [d.clone()]);
        remove(&folder, file).unwrap();
        assert!(index(&folder).is_empty() && !folder.join(file).exists());
    }
}
