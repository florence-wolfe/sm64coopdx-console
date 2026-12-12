//! On Windows, the program's icon and version information are resources compiled into it; Defender
//! takes an unsigned program without them for malware more readily.
fn main() {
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
