//! On Windows, the program's icon and version information are resources compiled into it; Defender
//! takes an unsigned program without them for malware more readily. And on every platform, coopdx's Lua as its
//! mods see it (src/pc/lua in this repository): the names of the functions it gives them, and its constants'
//! script, which the app runs a mod's scripts with to find its characters (src/convert/lua.rs); and where each of
//! coopdx's models (E_MODEL_*) is, for a mod's level's objects (src/convert/level.rs).
use std::path::Path;

fn main() {
    coopdx_lua();
    coopdx_model_places();
    println!("cargo:rerun-if-changed=../packaging/icon.ico");
    #[cfg(windows)]
    winresource::WindowsResource::new()
        .set_icon("../packaging/icon.ico")
        .set("ProductName", "sm64coopdx console online")
        .set("FileDescription", "sm64coopdx console online")
        .set("CompanyName", "Flo Wolfe")
        .set("LegalCopyright", "© 2026 Flo Wolfe")
        .set("OriginalFilename", "sm64coopdx-console-online.exe")
        .set("InternalName", "sm64coopdx-console-online")
        .compile()
        .expect("embedding the Windows icon and version information");
}

fn coopdx_lua() {
    let src = Path::new("../../src/pc/lua");
    let out = std::env::var("OUT_DIR").unwrap();
    let read = |file: &str| {
        let path = src.join(file);
        println!("cargo:rerun-if-changed={}", path.display());
        std::fs::read_to_string(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()))
    };
    let mut names = String::new();
    for file in ["smlua_functions_autogen.c", "smlua_functions.c", "smlua_hooks.c", "smlua_sync_table.c", "smlua_cobject.c"] {
        for part in read(file).split("smlua_bind_function(L, \"").skip(1) {
            names += &part[..part.find('"').unwrap()];
            names.push('\n');
        }
    }
    std::fs::write(Path::new(&out).join("coopdx_functions.txt"), names).unwrap();
    // gSmluaConstants: a C string, a line of the script each, whose only escape is \n
    let mut script = String::new();
    for line in read("smlua_constants_autogen.c").lines() {
        let Some(line) = line.strip_prefix('"').and_then(|l| l.strip_suffix('"')) else { continue };
        let line = line.replace("\\n", "\n");
        assert!(!line.contains('\\'), "gSmluaConstants has an escape this doesn't read: {line}");
        script += &line;
    }
    std::fs::write(Path::new(&out).join("coopdx_constants.lua"), script).unwrap();
}

/// Each E_MODEL_* coopdx has (src/pc/lua/utils/smlua_model_utils.c) and where its geo layout's data is, a line each:
/// the actors' segment of its geo layout's folder (actors/NAME_geo.c includes it: common0, common1, group0-17), or
/// `level NAME`, a level's own data (levels/NAME/...).
fn coopdx_model_places() {
    let repo = Path::new("../..");
    let read = |path: &Path| std::fs::read_to_string(path).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
    let models = repo.join("src/pc/lua/utils/smlua_model_utils.c");
    println!("cargo:rerun-if-changed={}", models.display());
    // each folder's segment, from the segments' files' includes of its geo layouts
    let mut segment_of = std::collections::HashMap::new();
    for entry in std::fs::read_dir(repo.join("actors")).unwrap() {
        let path = entry.unwrap().path();
        let name = path.file_name().unwrap().to_string_lossy().into_owned();
        // (most segments' files include their folders' geo layouts in NAME_geo.c, a few in NAME.c)
        let Some(segment) = name.strip_suffix("_geo.c").or_else(|| name.strip_suffix(".c")) else { continue };
        for part in read(&path).split("#include \"").skip(1) {
            let file = &part[..part.find('"').unwrap()];
            if let Some(folder) = file.strip_suffix("/geo.inc.c") {
                segment_of.insert(folder.to_string(), segment.to_string());
            }
        }
    }
    // each geo layout's place: an actor's folder's segment, or a level's
    let mut place_of = std::collections::HashMap::new();
    let mut files = vec![];
    for root in ["actors", "levels"] {
        let mut dirs = vec![repo.join(root)];
        while let Some(dir) = dirs.pop() {
            for entry in std::fs::read_dir(&dir).unwrap() {
                let path = entry.unwrap().path();
                if path.is_dir() {
                    dirs.push(path);
                } else if path.file_name().is_some_and(|n| n == "geo.inc.c") {
                    files.push(path);
                }
            }
        }
    }
    for path in files {
        let rel = path.strip_prefix(repo).unwrap().to_string_lossy().replace('\\', "/");
        let mut parts = rel.split('/');
        let place = match (parts.next(), parts.next()) {
            (Some("actors"), Some(folder)) => match segment_of.get(folder) {
                Some(segment) => segment.clone(),
                None => continue,
            },
            (Some("levels"), Some(level)) => format!("level {level}"),
            _ => continue,
        };
        for part in read(&path).split("const GeoLayout ").skip(1) {
            let name = &part[..part.find('[').unwrap()];
            place_of.insert(name.trim().to_string(), place.clone());
        }
    }
    let mut out = String::new();
    for part in read(&models).split("MODEL_UTIL_GEO").skip(1) {
        let args = &part[part.find('(').unwrap() + 1..part.find(')').unwrap()];
        let mut args = args.split(',').map(str::trim);
        let (Some(model), Some(geo)) = (args.next(), args.next()) else { continue };
        if let Some(place) = place_of.get(geo) {
            out += &format!("{model} {place}\n");
        }
    }
    std::fs::write(Path::new(&std::env::var("OUT_DIR").unwrap()).join("coopdx_model_places.txt"), out).unwrap();
}
