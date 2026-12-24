//! The C compiler a mod's scripts are compiled with for the console (lua_c.rs): GCC for the console's MIPS, the same version
//! in every player's app, so that each makes the same code of a mod (.github/workflows/compiler.yml builds it for each
//! system). It's in the app, zipped (build.rs), and put in the app's own folder as it's first wanted: not the temporary one,
//! where programs that come and go are what an antivirus looks for. An app built without it (cargo's own) runs the one that
//! MIPS_GCC names.

use super::source;
use std::path::{Path, PathBuf};
use std::sync::Mutex;

static ZIP: &[u8] = include_bytes!(concat!(env!("OUT_DIR"), "/compiler.zip"));
const GCC: &str = if cfg!(windows) { "bin/mips-elf-gcc.exe" } else { "bin/mips-elf-gcc" };

/// Which it is: what another made is made again (mod.rs's identity).
pub fn identity() -> String {
    match std::env::var("MIPS_GCC") {
        Ok(gcc) if ZIP.is_empty() => gcc,
        _ => env!("COMPILER_ID").into(),
    }
}

/// Its program (mips-elf-gcc), there to run.
pub fn gcc() -> Result<PathBuf, String> {
    if ZIP.is_empty() {
        let gcc = std::env::var_os("MIPS_GCC").ok_or("this app was built without its compiler (netplay/README.md)")?;
        return std::path::absolute(&gcc).map_err(|e| format!("{}: {e}", Path::new(&gcc).display()));
    }
    // (the tests' has a space and an accent in it, as a user's name may)
    let home = if cfg!(test) { Some(std::env::temp_dir().join("sm64coopdx online compilér")) } else { eframe::storage_dir(crate::gui::TITLE) };
    put(&home.ok_or("no place for its compiler: this system has no folder for apps' files")?)
}

/// The app's compiler in the folder `home`, what isn't there of it.
fn put(home: &Path) -> Result<PathBuf, String> {
    static ONE: Mutex<()> = Mutex::new(());
    let name = format!("compiler-{}", env!("COMPILER_ID"));
    let _one = ONE.lock().unwrap();
    source::unpack(ZIP, &home.join(&name)).map_err(|why| format!("its compiler couldn't be put in {}: {why}", home.display()))?;
    // an earlier version's
    for entry in std::fs::read_dir(home).into_iter().flatten().flatten() {
        let other = entry.file_name().to_string_lossy().into_owned();
        if other.starts_with("compiler-") && other != name {
            let _ = std::fs::remove_dir_all(entry.path());
        }
    }
    Ok(home.join(name).join(GCC))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The app's compiler, if it was built with one, is put in a folder and runs; what's lost of it is put back, and an
    /// earlier one goes.
    #[test]
    fn the_app_s_compiler_runs() {
        if ZIP.is_empty() {
            return;
        }
        let version = |gcc: &Path| String::from_utf8(std::process::Command::new(gcc).arg("-dumpfullversion").output().unwrap().stdout).unwrap();
        let home = std::env::temp_dir().join(format!("sm64coopdx-online-put-{}", std::process::id()));
        std::fs::create_dir_all(home.join("compiler-0123/bin")).unwrap();
        let program = put(&home).unwrap();
        assert_eq!(version(&program).trim(), "16.2.0");
        assert!(!home.join("compiler-0123").exists());
        std::fs::write(&program, b"cut short").unwrap();
        assert_eq!(version(&put(&home).unwrap()).trim(), "16.2.0");
        std::fs::remove_dir_all(home).unwrap();
    }
}
