//! Updates from GitHub releases, as sm64-splitscreen-online's app: find a newer release, download this
//! platform's build, check it against the release's SHA256SUMS, and put it in this one's place. On macOS
//! (where that is the app bundle) and Linux a small script does it once the app has quit. On Windows the
//! app does it itself, rather than with a hidden PowerShell script, which an antivirus has reason to
//! mind: it moves its own program aside, which Windows allows of one that's running, puts the new one
//! there and starts it. Each release has the program alone in its archive, and for Windows bare as well
//! (.github/workflows/app.yml).

use std::io::{Read, Write};
use std::path::{Path, PathBuf};
use std::process::Command;
#[cfg(unix)]
use std::process::Stdio;
use std::time::Duration;

pub const VERSION: &str = env!("CARGO_PKG_VERSION");
const REPO: &str = "florence-wolfe/sm64coopdx-console";
const CHECKSUMS: &str = "SHA256SUMS";
/// A download that stalls ends as an update that failed, not as one that never ends.
const TIMEOUT: Duration = Duration::from_secs(600);

#[derive(Clone, Debug, PartialEq)]
pub struct Release {
    pub version: String,
    /// The release's page, which has its ROM patch.
    pub page: String,
    asset_name: String,
    asset_url: String,
    checksums_url: String,
}

/// This platform's release build (.github/workflows/app.yml). The releases have none for other kinds of
/// computer, where a build of one's own never updates.
fn asset_name() -> Option<&'static str> {
    match (std::env::consts::OS, std::env::consts::ARCH) {
        ("macos", "aarch64") => Some("sm64coopdx-console-online-macos-arm64.zip"),
        ("windows", "x86_64") => Some("sm64coopdx-console-online-windows-x64.exe"),
        ("linux", "x86_64") => Some("sm64coopdx-console-online-linux-x64.tar.gz"),
        _ => None,
    }
}

/// `1.2.3` or `v1.2.3`. Versions with a suffix (`1.2.3-rc.1`) are pre-releases and never offered.
fn parse_version(version: &str) -> Option<(u64, u64, u64)> {
    let mut parts = version.strip_prefix('v').unwrap_or(version).split('.');
    let mut next = || parts.next()?.parse().ok();
    let parsed = (next()?, next()?, next()?);
    parts.next().is_none().then_some(parsed)
}

fn is_newer(candidate: &str, current: &str) -> bool {
    matches!((parse_version(candidate), parse_version(current)), (Some(c), Some(v)) if c > v)
}

/// Reads GitHub's latest-release JSON; Some if it's newer than `current` and has a build for this
/// platform plus checksums. n64/tools/release.sh makes the release with the ROM patch before GitHub
/// Actions adds the builds and checksums, so until then there's nothing to offer.
fn parse_release(json: &serde_json::Value, current: &str) -> Option<Release> {
    let tag = json["tag_name"].as_str()?;
    if !is_newer(tag, current) || json["prerelease"].as_bool() == Some(true) {
        return None;
    }
    let assets = json["assets"].as_array()?;
    let url = |name: &str| assets.iter().find(|a| a["name"].as_str() == Some(name))?["browser_download_url"].as_str().map(str::to_string);
    Some(Release {
        asset_url: url(asset_name()?)?,
        checksums_url: url(CHECKSUMS)?,
        asset_name: asset_name()?.to_string(),
        page: format!("https://github.com/{REPO}/releases/tag/{tag}"),
        version: tag.trim_start_matches('v').to_string(),
    })
}

fn get(url: &str) -> Result<ureq::http::Response<ureq::Body>, String> {
    let agent: ureq::Agent = ureq::Agent::config_builder().timeout_global(Some(TIMEOUT)).build().into();
    agent
        .get(url)
        .header("User-Agent", concat!("sm64coopdx-console-online/", env!("CARGO_PKG_VERSION")))
        .header("Accept", "application/vnd.github+json")
        .call()
        .map_err(|e| format!("{url}: {e}"))
}

/// The newest release, if it's newer than this build.
pub fn check() -> Result<Option<Release>, String> {
    newer_than(VERSION)
}

fn newer_than(current: &str) -> Result<Option<Release>, String> {
    let url = format!("https://api.github.com/repos/{REPO}/releases/latest");
    let body = get(&url)?.body_mut().read_to_string().map_err(|e| format!("checking for updates: {e}"))?;
    let json: serde_json::Value = serde_json::from_str(&body).map_err(|e| format!("checking for updates: {e}"))?;
    Ok(parse_release(&json, current))
}

/// The expected SHA-256 (hex) of `name` in a SHA256SUMS file.
fn expected_hash<'a>(checksums: &'a str, name: &str) -> Option<&'a str> {
    checksums.lines().find_map(|line| {
        let (hash, file) = line.split_once(char::is_whitespace)?;
        (file.trim().trim_start_matches('*') == name).then_some(hash)
    })
}

/// Where the scripts work, and what they install is downloaded to.
fn work() -> PathBuf {
    std::env::temp_dir().join("sm64coopdx-console-online-update")
}

/// `path` with `.suffix` after its name.
fn beside(path: &Path, suffix: &str) -> PathBuf {
    let mut name = path.as_os_str().to_owned();
    name.push(".");
    name.push(suffix);
    name.into()
}

/// Downloads the release's build, refusing it unless it matches SHA256SUMS. On Windows it goes beside
/// the program it is for (`install`, as its .new: the two then change places in their folder, and no
/// program is written to the temporary folder, where malware keeps its own); elsewhere to that folder.
pub fn download(release: &Release, install: &Path) -> Result<PathBuf, String> {
    use sha2::{Digest, Sha256};
    let io = |e: std::io::Error| format!("downloading the update: {e}");
    let checksums = get(&release.checksums_url)?.body_mut().read_to_string().map_err(|e| format!("downloading {CHECKSUMS}: {e}"))?;
    let expected = expected_hash(&checksums, &release.asset_name).ok_or(format!("{} isn't in {CHECKSUMS}", release.asset_name))?.to_lowercase();

    let path = if cfg!(windows) { beside(install, "new") } else { work().join(&release.asset_name) };
    if !cfg!(windows) {
        std::fs::create_dir_all(work()).map_err(io)?;
    }
    let mut file = std::fs::File::create(&path).map_err(io)?;
    let mut reader = get(&release.asset_url)?.into_body().into_reader();
    let mut hasher = Sha256::new();
    let mut buf = vec![0; 1 << 16];
    loop {
        let n = reader.read(&mut buf).map_err(io)?;
        if n == 0 {
            break;
        }
        hasher.update(&buf[..n]);
        file.write_all(&buf[..n]).map_err(io)?;
    }
    let actual: String = hasher.finalize().iter().map(|b| format!("{b:02x}")).collect();
    if actual != expected {
        drop(file); // Windows doesn't remove a file that's open
        let _ = std::fs::remove_file(&path);
        return Err("the download doesn't match its checksum".into());
    }
    Ok(path)
}

/// What an update replaces: the app bundle on macOS, the program elsewhere. None for development builds
/// (run from cargo's target folder) and a Mac program outside its bundle, which never update.
pub fn install_path() -> Option<PathBuf> {
    let exe = std::env::current_exe().ok()?;
    if exe.components().any(|c| c.as_os_str() == "target") {
        return None;
    }
    if cfg!(target_os = "macos") {
        // sm64coopdx console online.app/Contents/MacOS/sm64coopdx-console-online
        let app = exe.parent()?.parent()?.parent()?;
        (app.extension()? == "app").then(|| app.to_path_buf())
    } else {
        Some(exe)
    }
}

/// Why the last update failed, left by the install script for the next launch.
fn failure_notice() -> PathBuf {
    std::env::temp_dir().join("sm64coopdx-console-online-update-failed.txt")
}

pub fn take_failure_notice() -> Option<String> {
    let path = failure_notice();
    let text = std::fs::read_to_string(&path).ok()?;
    let _ = std::fs::remove_file(path);
    Some(text.trim().to_string()).filter(|t| !t.is_empty())
}

#[cfg(unix)]
const MACOS_INSTALL: &str = r#"
fail() { echo "$1" > "$NOTICE"; [ "$RELAUNCH" = 1 ] && open "$APP"; exit 1; }
while kill -0 "$APP_PID" 2>/dev/null; do sleep 0.2; done
staging=$(mktemp -d) || fail "Couldn't make a folder to unpack the update."
ditto -x -k "$ARCHIVE" "$staging" || fail "Couldn't unpack the update."
new=$(find "$staging" -maxdepth 1 -name '*.app' | head -n 1)
[ -n "$new" ] || fail "The update has no app in it."
rm -rf "$APP.old"
mv "$APP" "$APP.old" || fail "Couldn't move $APP aside."
if mv "$new" "$APP"; then
    rm -rf "$APP.old" "$staging" "$ARCHIVE"
else
    mv "$APP.old" "$APP"
    fail "Couldn't put the update in place."
fi
[ "$RELAUNCH" = 1 ] && open "$APP"
"#;

#[cfg(unix)]
const LINUX_INSTALL: &str = r#"
fail() { echo "$1" > "$NOTICE"; [ "$RELAUNCH" = 1 ] && nohup "$APP" >/dev/null 2>&1 & exit 1; }
while kill -0 "$APP_PID" 2>/dev/null; do sleep 0.2; done
staging=$(mktemp -d) || fail "Couldn't make a folder to unpack the update."
tar -xzf "$ARCHIVE" -C "$staging" || fail "Couldn't unpack the update."
new="$staging/sm64coopdx-console-online"
[ -x "$new" ] || fail "The update has no sm64coopdx-console-online in it."
rm -f "$APP.old"
mv "$APP" "$APP.old" || fail "Couldn't move $APP aside."
if mv "$new" "$APP"; then
    rm -rf "$APP.old" "$staging" "$ARCHIVE"
else
    mv "$APP.old" "$APP"
    fail "Couldn't put the update in place."
fi
[ "$RELAUNCH" = 1 ] && nohup "$APP" >/dev/null 2>&1 &
"#;

/// Puts the downloaded build in `install`'s place and opens it; the app is to quit right after. Here a
/// detached script does it, which waits for the app to have quit.
#[cfg(unix)]
pub fn install(downloaded: &Path, install: &Path) -> Result<(), String> {
    install_after(std::process::id(), downloaded, install, true).map_err(|e| format!("starting the update installer: {e}"))
}

#[cfg(unix)]
fn install_after(pid: u32, archive: &Path, install: &Path, relaunch: bool) -> std::io::Result<()> {
    use std::os::unix::process::CommandExt;
    std::fs::create_dir_all(work())?;
    // Nobody sees the script run; keep its output for diagnosing failures.
    let log = std::fs::File::create(work().join("install.log"))?;
    let script = work().join("install.sh");
    std::fs::write(&script, if cfg!(target_os = "macos") { MACOS_INSTALL } else { LINUX_INSTALL })?;
    let mut command = Command::new("/bin/sh");
    command.arg(script).env("APP_PID", pid.to_string()).env("ARCHIVE", archive);
    command.env("APP", install).env("NOTICE", failure_notice()).env("RELAUNCH", if relaunch { "1" } else { "0" });
    command.stdin(Stdio::null()).stdout(log.try_clone()?).stderr(log);
    // Its own process group, so quitting the app (or its terminal) doesn't stop it.
    command.process_group(0);
    command.spawn()?;
    Ok(())
}

/// Puts the downloaded build in `install`'s place and opens it; the app is to quit right after.
#[cfg(windows)]
pub fn install(downloaded: &Path, install: &Path) -> Result<(), String> {
    swap(downloaded, install)?;
    if let Err(e) = Command::new(install).spawn() {
        // Back as they were: an antivirus can have taken the new one.
        let _ = std::fs::rename(install, downloaded);
        let _ = std::fs::rename(beside(install, "old"), install);
        return Err(format!("the new version didn't start: {e}"));
    }
    Ok(())
}

/// Puts the program `new` in `install`'s place, which becomes its .old: Windows lets a program that's
/// running be renamed, though not written over or removed.
#[cfg(any(windows, test))]
fn swap(new: &Path, install: &Path) -> Result<(), String> {
    let old = beside(install, "old");
    let _ = std::fs::remove_file(&old);
    std::fs::rename(install, &old).map_err(|e| format!("couldn't move {} aside: {e}", install.display()))?;
    if let Err(e) = std::fs::rename(new, install) {
        let _ = std::fs::rename(&old, install);
        return Err(format!("couldn't put the update in place: {e}"));
    }
    Ok(())
}

/// Removes what an update on Windows left beside the program: a download that wasn't installed, and the
/// version before this one, which started this one and then quit. It can't be removed while it runs, so
/// this returns once it has ended (or after five seconds).
#[cfg(windows)]
pub fn clean_up(install: &Path) {
    let _ = std::fs::remove_file(beside(install, "new"));
    let old = beside(install, "old");
    for _ in 0..100 {
        if std::fs::remove_file(&old).is_ok() || !old.exists() {
            return;
        }
        std::thread::sleep(Duration::from_millis(50));
    }
}

#[cfg(not(windows))]
pub fn clean_up(_install: &Path) {}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn versions_compare_numerically_and_skip_prereleases() {
        assert!(is_newer("v0.10.0", "0.9.9"));
        assert!(is_newer("1.0.0", "0.99.99"));
        assert!(!is_newer("v0.1.0", "0.1.0"));
        assert!(!is_newer("v0.0.9", "0.1.0"));
        assert!(!is_newer("v0.2.0-rc.1", "0.1.0"), "pre-releases are never offered");
        assert!(!is_newer("garbage", "0.1.0"));
    }

    fn release_json(tag: &str, assets: &[&str]) -> serde_json::Value {
        let assets: Vec<_> = assets.iter().map(|n| serde_json::json!({"name": n, "browser_download_url": format!("https://x/{n}")})).collect();
        serde_json::json!({"tag_name": tag, "prerelease": false, "assets": assets})
    }

    #[test]
    fn a_release_needs_this_platform_s_build_and_checksums() {
        let Some(mine) = asset_name() else { return };
        let json = release_json("v0.4.0", &[mine, "SHA256SUMS", "sm64coopdx-console.bps"]);
        let release = parse_release(&json, "0.3.0").unwrap();
        assert_eq!(release.version, "0.4.0");
        assert_eq!(release.asset_url, format!("https://x/{mine}"));
        assert_eq!(release.page, "https://github.com/florence-wolfe/sm64coopdx-console/releases/tag/v0.4.0");

        // n64/tools/release.sh's release with only the ROM patch, before the builds are added.
        assert_eq!(parse_release(&release_json("v0.4.0", &["sm64coopdx-console.bps"]), "0.3.0"), None, "no build yet");
        assert_eq!(parse_release(&release_json("v0.4.0", &[mine]), "0.3.0"), None, "no checksums");
        assert_eq!(parse_release(&json, "0.4.0"), None, "not newer");
    }

    #[test]
    fn checksums_are_looked_up_by_file_name() {
        let sums = "aaa  sm64coopdx-console-online-windows-x64.exe\nbbb *sm64coopdx-console-online-macos-arm64.zip\n";
        assert_eq!(expected_hash(sums, "sm64coopdx-console-online-macos-arm64.zip"), Some("bbb"));
        assert_eq!(expected_hash(sums, "sm64coopdx-console-online-windows-x64.exe"), Some("aaa"));
        assert_eq!(expected_hash(sums, "sm64coopdx-console-online-windows-x64.zip"), None);
    }

    fn test_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("sm64coopdx-console-online-{name}-test-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn a_swap_puts_the_new_program_in_place_or_leaves_the_old() {
        let dir = test_dir("swap");
        let (program, new, old) = (dir.join("app.exe"), dir.join("app.exe.new"), dir.join("app.exe.old"));
        std::fs::write(&program, "old").unwrap();
        std::fs::write(&new, "new").unwrap();
        swap(&new, &program).unwrap();
        assert_eq!(std::fs::read_to_string(&program).unwrap(), "new");
        assert_eq!(std::fs::read_to_string(&old).unwrap(), "old");
        assert!(!new.exists());

        // The download gone (an antivirus's doing): the program stays.
        assert!(swap(&new, &program).is_err());
        assert_eq!(std::fs::read_to_string(&program).unwrap(), "new");
        std::fs::remove_dir_all(&dir).ok();
    }

    /// The app that's running, in the test below: this program's copy, running this.
    #[cfg(windows)]
    #[test]
    #[ignore = "the stand-in of a_program_that_s_running_is_swapped_then_cleaned_up"]
    fn runs_a_moment() {
        std::thread::sleep(Duration::from_secs(3));
    }

    /// What an update on Windows counts on: a program that's running can be moved aside, and removed only
    /// once it has ended.
    #[cfg(windows)]
    #[test]
    fn a_program_that_s_running_is_swapped_then_cleaned_up() {
        let dir = test_dir("running");
        let (program, new, old) = (dir.join("app.exe"), dir.join("app.exe.new"), dir.join("app.exe.old"));
        std::fs::copy(std::env::current_exe().unwrap(), &program).unwrap();
        let mut running = Command::new(&program).args(["--exact", "update::tests::runs_a_moment", "--ignored"]).stdout(std::process::Stdio::null()).spawn().unwrap();
        std::fs::write(&new, "new").unwrap();
        swap(&new, &program).unwrap();
        assert_eq!(std::fs::read_to_string(&program).unwrap(), "new");
        assert!(std::fs::remove_file(&old).is_err() && old.exists(), "not removed while it runs");
        assert!(running.try_wait().unwrap().is_none(), "still running");

        std::fs::write(&new, "a download left behind").unwrap();
        clean_up(&program);
        assert!(!old.exists() && !new.exists());
        assert!(running.wait().unwrap().success());
        std::fs::remove_dir_all(&dir).ok();
    }

    /// Runs `install_after` against a stand-in for the app that exits after a moment, and waits for
    /// `installed` to read "new" with `old` gone.
    #[cfg(target_os = "macos")]
    fn install_and_wait(archive: &Path, install: &Path, installed: &Path, old: &Path) {
        let mut running = Command::new("sleep").arg("1").spawn().unwrap();
        install_after(running.id(), archive, install, false).unwrap();
        assert_eq!(std::fs::read_to_string(installed).unwrap(), "old", "waits for exit");
        running.wait().unwrap();
        let deadline = std::time::Instant::now() + Duration::from_secs(10);
        while std::fs::read_to_string(installed).unwrap_or_default() != "new" || old.exists() {
            assert!(std::time::Instant::now() < deadline, "update wasn't installed");
            std::thread::sleep(Duration::from_millis(100));
        }
    }

    #[cfg(target_os = "macos")]
    #[test]
    #[ignore = "runs the real install script; -- --ignored"]
    fn install_script_swaps_the_app_after_the_process_exits() {
        let dir = test_dir("install");
        let app = dir.join("sm64coopdx console online.app");
        std::fs::create_dir_all(&app).unwrap();
        std::fs::write(app.join("version"), "old").unwrap();
        // The update: the zipped app with a new version file.
        let new = dir.join("new/sm64coopdx console online.app");
        std::fs::create_dir_all(&new).unwrap();
        std::fs::write(new.join("version"), "new").unwrap();
        let archive = dir.join("update.zip");
        let zipped = Command::new("ditto").args(["-c", "-k", "--keepParent"]).arg(&new).arg(&archive).status().unwrap();
        assert!(zipped.success());
        install_and_wait(&archive, &app, &app.join("version"), &dir.join("sm64coopdx console online.app.old"));
        std::fs::remove_dir_all(&dir).ok();
    }

    /// The Linux script, which runs anywhere with sh and tar.
    #[cfg(unix)]
    #[test]
    #[ignore = "runs the real install script; -- --ignored"]
    fn linux_install_script_swaps_the_program_after_the_process_exits() {
        use std::os::unix::fs::PermissionsExt;
        let dir = test_dir("install-linux");
        std::fs::create_dir_all(dir.join("new")).unwrap();
        // The program, beside a file of the player's that the update leaves alone.
        let program = dir.join("sm64coopdx-console-online");
        std::fs::write(&program, "old").unwrap();
        std::fs::write(dir.join("notes.txt"), "mine").unwrap();
        // The update: the program alone in a tarball, as GitHub Actions makes it.
        let new = dir.join("new/sm64coopdx-console-online");
        std::fs::write(&new, "new").unwrap();
        std::fs::set_permissions(&new, std::fs::Permissions::from_mode(0o755)).unwrap();
        let archive = dir.join("update.tar.gz");
        let packed = Command::new("tar").arg("-czf").arg(&archive).arg("-C").arg(dir.join("new")).arg("sm64coopdx-console-online").status().unwrap();
        assert!(packed.success());

        // Its own copy of the script: install_after's folder is shared with the macOS test.
        let mut running = Command::new("sleep").arg("1").spawn().unwrap();
        std::fs::write(dir.join("install.sh"), LINUX_INSTALL).unwrap();
        let started = Command::new("/bin/sh")
            .arg(dir.join("install.sh"))
            .env("APP_PID", running.id().to_string())
            .env("ARCHIVE", &archive)
            .env("APP", &program)
            .env("NOTICE", dir.join("notice.txt"))
            .env("RELAUNCH", "0")
            .spawn()
            .unwrap();
        assert_eq!(std::fs::read_to_string(&program).unwrap(), "old", "waits for exit");
        running.wait().unwrap();
        let output = started.wait_with_output().unwrap();
        assert!(output.status.success(), "{output:?}");
        assert_eq!(std::fs::read_to_string(&program).unwrap(), "new");
        assert_eq!(std::fs::read_to_string(dir.join("notes.txt")).unwrap(), "mine");
        assert!(!dir.join("sm64coopdx-console-online.old").exists());
        assert!(std::fs::metadata(&program).unwrap().permissions().mode() & 0o111 != 0, "still a program");
        std::fs::remove_dir_all(&dir).ok();
    }

    /// An update but for its window, with GitHub's latest release: found, downloaded, checked, and
    /// installed over a stand-in for an older app, where it then runs.
    #[cfg(unix)]
    #[test]
    #[ignore = "downloads the latest release; -- --ignored"]
    fn the_latest_release_installs() {
        let dir = test_dir("latest");
        let release = newer_than("0.0.0").unwrap().expect("a release with this platform's build");
        let install = dir.join(if cfg!(target_os = "macos") { "sm64coopdx console online.app" } else { "sm64coopdx-console-online" });
        let program = if cfg!(target_os = "macos") { install.join("Contents/MacOS/sm64coopdx-console-online") } else { install.clone() };
        std::fs::create_dir_all(program.parent().unwrap()).unwrap();
        std::fs::write(&program, "old").unwrap();

        let archive = download(&release, &install).unwrap();
        let mut running = Command::new("sleep").arg("1").spawn().unwrap();
        install_after(running.id(), &archive, &install, false).unwrap();
        running.wait().unwrap();
        let deadline = std::time::Instant::now() + Duration::from_secs(20);
        while !std::fs::read(&program).is_ok_and(|p| p != b"old") || beside(&install, "old").exists() {
            assert!(std::time::Instant::now() < deadline, "update wasn't installed");
            std::thread::sleep(Duration::from_millis(100));
        }
        let output = Command::new(&program).arg("neither").output().unwrap();
        assert!(String::from_utf8_lossy(&output.stderr).starts_with("host or join?"), "{output:?}");
        std::fs::remove_dir_all(&dir).ok();
    }
}
