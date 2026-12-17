//! On Windows, the program's icon and version information are resources compiled into it; Defender
//! takes an unsigned program without them for malware more readily. And on every platform, coopdx's Lua as its
//! mods see it (src/pc/lua in this repository): the names of the functions it gives them, and its constants'
//! script, which the app runs a mod's scripts with to find its characters (src/convert/lua.rs).
use std::path::Path;

fn main() {
    coopdx_lua();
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
