//! On Windows, the program's icon and version information are resources compiled into it; Defender
//! takes an unsigned program without them for malware more readily. And on every platform, coopdx's Lua as its
//! mods see it (src/pc/lua in this repository): the names of the functions it gives them, and its constants'
//! script, which the app runs a mod's scripts with to find its characters (src/convert/lua.rs); and where each of
//! coopdx's models (E_MODEL_*) is, for a mod's level's objects (src/convert/level.rs). And the C compiler the app
//! compiles mods' scripts with (src/convert/compiler.rs).
use std::path::Path;

fn main() {
    coopdx_lua();
    coopdx_model_places();
    compiler();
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
    let (mut names, mut autogen) = (String::new(), 0);
    for file in ["smlua_functions_autogen.c", "smlua_functions.c", "smlua_hooks.c", "smlua_sync_table.c", "smlua_cobject.c"] {
        if file == "smlua_hooks.c" {
            autogen = names.lines().count();
        }
        for part in read(file).split("smlua_bind_function(L, \"").skip(1) {
            names += &part[..part.find('"').unwrap()];
            names.push('\n');
        }
    }
    // and of those in the first two files, what the console hasn't (the others' it always has)
    let listed = Path::new("../../n64/tools/lua_functions.txt");
    println!("cargo:rerun-if-changed={}", listed.display());
    let console = std::fs::read_to_string(listed).unwrap_or_else(|e| panic!("{}: {e}", listed.display()));
    let console: std::collections::HashSet<&str> = console.lines().map(str::trim).collect();
    let missing: Vec<&str> = names.lines().take(autogen).filter(|n| !console.contains(n)).collect();
    std::fs::write(Path::new(&out).join("coopdx_functions_missing.txt"), missing.join("\n")).unwrap();
    std::fs::write(Path::new(&out).join("coopdx_functions.txt"), &names).unwrap();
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

/// MIPS_GCC_ZIP: this system's compiler, zipped as .github/workflows/compiler.yml makes it, put in the app, and a number of
/// its bytes that tells it from another. None: an app without one, as cargo builds it by itself.
fn compiler() {
    println!("cargo:rerun-if-env-changed=MIPS_GCC_ZIP");
    let zip = match std::env::var("MIPS_GCC_ZIP") {
        Ok(path) if !path.is_empty() => {
            println!("cargo:rerun-if-changed={path}");
            std::fs::read(&path).unwrap_or_else(|e| panic!("MIPS_GCC_ZIP: {path}: {e}"))
        }
        _ => vec![],
    };
    let id = zip.iter().fold(0xCBF2_9CE4_8422_2325u64, |h, &b| (h ^ u64::from(b)).wrapping_mul(0x100_0000_01B3)); // (FNV-1a)
    println!("cargo:rustc-env=COMPILER_ID={id:016x}");
    std::fs::write(Path::new(&std::env::var("OUT_DIR").unwrap()).join("compiler.zip"), zip).unwrap();
}

/// Each E_MODEL_* coopdx has (src/pc/lua/utils/smlua_model_utils.c) and where its geo layout's data is, a line each:
/// the actors' segment of its geo layout's folder (actors/NAME_geo.c includes it: common0, common1, group0-17), or
/// `level NAME`, a level's own data (levels/NAME/...); then each geo layout, collision and list of macro objects, by its name,
/// as a level's script has it. And what each level's script loads for its own (levels/NAME/script.c): a segment's number and name.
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
                } else if path.file_name().is_some_and(|n| n == "geo.inc.c" || n == "collision.inc.c" || n == "macro.inc.c") {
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
        let text = read(&path);
        for kind in ["const GeoLayout ", "const Collision ", "const MacroObject ", "ROM_ASSET_LOAD_COLLISION("] {
            for part in text.split(kind).skip(1) {
                let name = &part[..part.find(['[', ',']).unwrap()];
                place_of.insert(name.trim().to_string(), place.clone());
            }
        }
    }
    let mut names: Vec<_> = place_of.iter().map(|(name, place)| format!("{name} {place}\n")).collect();
    names.sort();
    let mut out = names.concat();
    for part in read(&models).split("MODEL_UTIL_GEO").skip(1) {
        let args = &part[part.find('(').unwrap() + 1..part.find(')').unwrap()];
        let mut args = args.split(',').map(str::trim);
        let (Some(model), Some(geo)) = (args.next(), args.next()) else { continue };
        if let Some(place) = place_of.get(geo) {
            out += &format!("{model} {place}\n");
        }
    }
    let written = std::env::var("OUT_DIR").unwrap();
    std::fs::write(Path::new(&written).join("coopdx_model_places.txt"), out).unwrap();
    // (its own data, 7; its textures, 9; its skybox, A; its effects, B)
    let mut levels: Vec<_> = std::fs::read_dir(repo.join("levels")).unwrap().map(|e| e.unwrap().path().join("script.c")).filter(|p| p.exists()).collect();
    levels.sort();
    let mut loads = String::new();
    for path in levels {
        println!("cargo:rerun-if-changed={}", path.display());
        let level = path.parent().unwrap().file_name().unwrap().to_string_lossy().into_owned();
        for line in read(&path).lines().filter(|l| l.trim_start().starts_with("LOAD_MIO0")) {
            let (Some(segment), Some(name)) = (line.split("0x").nth(1).map(|s| &s[..2]), line.split(", _").nth(1).and_then(|s| s.split("SegmentRomStart").next())) else { continue };
            if matches!(segment, "07" | "09" | "0A" | "0B") {
                loads += &format!("{level} {segment} {name}\n");
            }
        }
    }
    std::fs::write(Path::new(&written).join("coopdx_level_loads.txt"), loads).unwrap();
}
