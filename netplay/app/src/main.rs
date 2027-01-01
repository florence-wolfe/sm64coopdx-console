//! sm64coopdx console online: online play for sm64coopdx on the N64 (this repository's port), on real
//! consoles with SummerCart64s or, for tests, in Ares. One player hosts: their app opens a room on the
//! room server (netplay/worker) and gets a short code; the others type it in, the host accepts each, and
//! each guest's app connects to the host's directly. Up to eight players, a lobby: guests can join a game
//! that's going on. The apps then relay the consoles' packets.
//!
//! With no arguments it opens its window, for a console on a SummerCart64. The command line links to
//! Ares by default: start the ROM in Ares with its debug server on first:
//!   --setting DebugServer/Enabled=true --setting DebugServer/Port=9123 --setting Input/Defocus=Allow
//!
//! usage: sm64coopdx-console-online host --server URL [--yes] [options]
//!        sm64coopdx-console-online join CODE --server URL [--yes] [--packs-folder DIR] [options]
//!        sm64coopdx-console-online convert MOD OUTDIR
//!        sm64coopdx-console-online convert-lua OUT.pack MOD
//! options: --server URL (the room server), --yes (host: accept every guest; guest: take the host's packs),
//! --name NAME, --ares-port N (9123), --ares-symbols PATH (the ROM's `mips-linux-gnu-nm -n`, for its mailbox),
//! --port N (UDP, 46500), --sc64 (a real console on a SummerCart64, the ROM booted from its SD card,
//! instead of Ares), --sc64-port PATH (the cartridge's serial port, if the one found is wrong; implies
//! --sc64), --isv-log PATH (with --sc64: where the console's log goes), --pack PATH (host: a character pack
//! for the console's game to have besides its ROM's, packs.rs; once for each), --packs-folder DIR (guest: where
//! the host's packs go, DIR/received); for tests: --sim-latency-ms N,
//! --sim-jitter-ms N, --sim-loss P, --seed N
//!
//! convert makes a mod (MOD: its folder or zip) packs, as the window does with those in its folder (library.rs):
//! Character Select's a pack a character, OUTDIR/NAME.pack, any other's its game, OUTDIR/_game.pack. convert-lua makes
//! one of a mod's scripts alone. Both compile scripts with the app's compiler (convert/compiler.rs).
//!
//! On Windows it is a window program, which a terminal doesn't wait for: `start /wait` it there (cmd), or
//! pipe what it prints (`| Out-Host` in PowerShell), so that the host's answers reach it.

// Opened from Explorer, a console program gets a console window of its own, which the app had to close
// again as it started. (The tests stay a console program, which a terminal shows the output of.)
#![cfg_attr(all(windows, not(test)), windows_subsystem = "windows")]

mod check;
mod console;
mod convert;
mod direct;
mod download;
#[cfg(target_os = "macos")]
mod ftdi;
mod gdb;
mod gui;
mod library;
mod link;
mod net;
mod packs;
mod passing;
mod play;
mod relay;
mod rooms;
mod sc64;
mod stun;
mod sync;
mod update;

use net::Simulation;
use play::{Event, Setup, Ui};
use sm64coopdx_online_proto::{Code, DEFAULT_APP_PORT, Offered};
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, mpsc};
use std::time::Duration;
use sync::Have;

fn usage(problem: &str) -> ! {
    eprintln!(
        "{problem}\nusage: sm64coopdx-console-online host --server URL [--yes] [options]\n       sm64coopdx-console-online join CODE --server URL [--yes] [--packs-folder DIR] [options]\n       sm64coopdx-console-online convert MOD OUTDIR"
    );
    std::process::exit(2);
}

pub fn default_name() -> String {
    play::player_name(&std::env::var("USER").or_else(|_| std::env::var("USERNAME")).unwrap_or_else(|_| "Player".into()))
}

fn parse_args(args: impl Iterator<Item = String>, host: bool) -> Setup {
    let mut args = args.peekable();
    let code = match args.peek() {
        Some(text) if !host && !text.starts_with("--") => {
            let text = args.next().unwrap();
            Some(Code::parse(&text).unwrap_or_else(|| usage(&format!("{text} isn't a room code (8 letters and digits)"))))
        }
        _ => None,
    };
    let mut setup = Setup {
        host,
        server: String::new(),
        code,
        name: default_name(),
        accept_all: false,
        ares_port: 9123,
        ares_symbols: None,
        port: DEFAULT_APP_PORT,
        sim: Simulation::default(),
        sc64: false,
        sc64_port: None,
        isv_log: None,
        packs: vec![],
        packs_folder: None,
    };
    while let Some(flag) = args.next() {
        match flag.as_str() {
            "--sc64" => setup.sc64 = true,
            "--yes" => setup.accept_all = true,
            _ => {}
        }
        if flag == "--sc64" || flag == "--yes" {
            continue;
        }
        let value = args.next().unwrap_or_else(|| usage(&format!("{flag} needs a value")));
        let number = || value.parse::<f64>().unwrap_or_else(|_| usage(&format!("{flag} {value}: not a number")));
        match flag.as_str() {
            "--server" => setup.server = value.clone(),
            "--name" => setup.name = play::player_name(&value),
            "--ares-port" => setup.ares_port = number() as u16,
            "--ares-symbols" => setup.ares_symbols = Some(value.clone()),
            "--port" => setup.port = number() as u16,
            "--sim-latency-ms" => setup.sim.latency = Duration::from_secs_f64(number() / 1000.0),
            "--sim-jitter-ms" => setup.sim.jitter = Duration::from_secs_f64(number() / 1000.0),
            "--sim-loss" => setup.sim.loss = number(),
            "--seed" => setup.sim.seed = number() as u64,
            "--isv-log" => setup.isv_log = Some(value.clone().into()),
            "--pack" => setup.packs.push(value.clone().into()),
            "--packs-folder" => setup.packs_folder = Some(value.clone().into()),
            "--sc64-port" => {
                setup.sc64 = true;
                setup.sc64_port = Some(value.clone());
            }
            _ => usage(&format!("unknown option {flag}")),
        }
    }
    if setup.server.is_empty() {
        usage("which room server? --server URL");
    }
    if !setup.host && setup.code.is_none() {
        usage("join which room? sm64coopdx-console-online join CODE --server URL");
    }
    setup
}

/// The command line: prints, and reads the host's answers from the terminal, and what's typed for the console's
/// chat. Ctrl+C or a SIGTERM (a test script ending its run) stops the game, so the console's port is closed
/// properly (sc64.rs).
#[derive(Default)]
struct Terminal {
    lines: Option<mpsc::Receiver<String>>,
    /// The next line is an answer, until there is one.
    asked: bool,
    stop: Arc<AtomicBool>,
}

impl Terminal {
    /// The next line typed, if there is one yet.
    fn line(&mut self) -> Option<String> {
        let lines = self.lines.get_or_insert_with(|| {
            let (send, lines) = mpsc::channel();
            std::thread::spawn(move || {
                for line in std::io::stdin().lines().map_while(Result::ok) {
                    if send.send(line).is_err() {
                        break;
                    }
                }
            });
            lines
        });
        lines.try_recv().ok()
    }
}

impl Ui for Terminal {
    fn report(&mut self, event: Event) {
        match event {
            Event::Log(line) | Event::Status(line) => println!("{line}"),
            Event::Chat(line) => println!("Chat: {line}"),
            Event::Room(code) => println!("Room code: {code}  (send it to the other players)"),
            Event::Mods(mods) => println!("{}", play::switch_on(&mods)),
            Event::Playing(name) => println!("Playing in {name}'s game."),
            Event::Players(players) => {
                let list: Vec<String> = players
                    .iter()
                    .map(|p| match (p.connected, p.lost, p.ping_ms, p.fetch) {
                        (false, ..) => format!("{} (connecting)", p.name),
                        (true, true, ..) => format!("{} (lost)", p.name),
                        (true, false, _, Some(fetch)) => format!("{} ({})", p.name, sync::fetch_text(fetch)),
                        (true, false, Some(ms), None) => format!("{} ({ms:.0} ms)", p.name),
                        (true, false, None, None) => p.name.clone(),
                    })
                    .collect();
                println!("Players: you{}{}", if list.is_empty() { "" } else { ", " }, list.join(", "));
            }
        }
    }

    fn ask(&mut self, guest: &str) {
        println!("{guest} wants to join. Accept? [y/n]");
        self.asked = true;
    }

    fn answer(&mut self) -> Option<bool> {
        let answer = match self.line()?.trim().to_lowercase().as_str() {
            "y" | "yes" => true,
            "n" | "no" => false,
            _ => {
                println!("Accept? [y/n]");
                return None;
            }
        };
        self.asked = false;
        Some(answer)
    }

    fn retry_code(&mut self, _why: &str) -> Option<Code> {
        None
    }

    fn confirm_packs(&mut self, host: &str, packs: &[Offered], have: &[Have]) {
        println!("{host}'s game has {} pack{}:", packs.len(), if packs.len() == 1 { "" } else { "s" });
        for (p, have) in packs.iter().zip(have) {
            let size = match have {
                Have::Yes => "you have it".to_string(),
                Have::Without => "you play without them".to_string(),
                Have::No => sync::size_text(p.size as usize),
            };
            println!("  {} ({size})", p.description);
        }
        println!("Download them and join? [y/n]");
        self.asked = true;
    }

    fn typed(&mut self) -> Option<String> {
        if self.asked {
            return None;
        }
        self.line().filter(|line| !line.trim().is_empty())
    }

    fn stopped(&self) -> bool {
        self.stop.load(Ordering::Relaxed)
    }
}

/// Windows ends timed waits (a socket read timeout) on its timer tick, 15.6 ms apart by default,
/// which would turn the game loop's 1 ms wait into up to 15.6 ms. Ask for a 1 ms tick.
#[cfg(windows)]
fn fine_timers() {
    #[link(name = "winmm")]
    unsafe extern "system" {
        fn timeBeginPeriod(period: u32) -> u32;
    }
    unsafe {
        timeBeginPeriod(1);
    }
}

#[cfg(not(windows))]
fn fine_timers() {}

/// A window program has no console: what it prints goes to the terminal it was started from, if there
/// is one, and the host's answers come from there (where they're redirected, they stay so).
#[cfg(windows)]
fn attach_console() {
    #[link(name = "kernel32")]
    unsafe extern "system" {
        fn AttachConsole(process_id: u32) -> i32;
    }
    const ATTACH_PARENT_PROCESS: u32 = u32::MAX;
    unsafe {
        AttachConsole(ATTACH_PARENT_PROCESS);
    }
}

#[cfg(not(windows))]
fn attach_console() {}

/// A mod's levels (its levels/NAME.lvl files) made a pack (convert/level.rs): for trying them on the console, where
/// they're numbered from 50 in this order.
fn convert_level(mut args: impl Iterator<Item = String>) -> ! {
    let Some(out) = args.next() else { usage("convert-level OUT.pack LEVEL.lvl...?") };
    let files: Vec<String> = args.collect();
    if files.is_empty() {
        usage("convert-level OUT.pack LEVEL.lvl...?");
    }
    let mut read = vec![];
    for file in &files {
        match std::fs::read(file) {
            Ok(raw) => read.push((file.clone(), raw)),
            Err(e) => {
                eprintln!("{file}: {e}");
                std::process::exit(1);
            }
        }
    }
    let (pack, issues) = convert::level_pack(&read).unwrap_or_else(|why| {
        eprintln!("{why}");
        std::process::exit(1)
    });
    if let Err(e) = std::fs::write(&out, &pack) {
        eprintln!("{out}: {e}");
        std::process::exit(1);
    }
    println!("{out}: {} levels, {} KB", files.len(), pack.len() / 1024);
    for issue in &issues {
        println!("  {issue}");
    }
    std::process::exit(0)
}

/// Mods' code (the console's built-in mods made packs', build/.../pack_mods/NAME.o) made a pack, for trying it on the
/// console (a ROM made with N64_PACK_MODS leaves those out).
fn convert_mod(mut args: impl Iterator<Item = String>) -> ! {
    let Some(out) = args.next() else { usage("convert-mod OUT.pack MOD.o...?") };
    let mut read = vec![];
    for file in args {
        match std::fs::read(&file) {
            Ok(raw) => read.push((file, raw)),
            Err(e) => {
                eprintln!("{file}: {e}");
                std::process::exit(1);
            }
        }
    }
    if read.is_empty() {
        usage("convert-mod OUT.pack MOD.o...?");
    }
    let pack = convert::mod_pack(&read).unwrap_or_else(|why| {
        eprintln!("{why}");
        std::process::exit(1)
    });
    if let Err(e) = std::fs::write(&out, &pack) {
        eprintln!("{out}: {e}");
        std::process::exit(1);
    }
    println!("{out}: {} mods, {} KB", read.len(), pack.len().div_ceil(1024));
    std::process::exit(0)
}

/// A mod's Lua (a folder or zip) compiled into a pack, for trying it on the console.
fn convert_lua(mut args: impl Iterator<Item = String>) -> ! {
    let (Some(out), Some(source), None) = (args.next(), args.next(), args.next()) else { usage("convert-lua OUT.pack MOD?") };
    let (pack, issues) = convert::lua_pack(Path::new(&source)).unwrap_or_else(|why| {
        eprintln!("{source}: {why}");
        std::process::exit(1)
    });
    if let Err(e) = std::fs::write(&out, &pack) {
        eprintln!("{out}: {e}");
        std::process::exit(1);
    }
    println!("{out}: {} KB", pack.len().div_ceil(1024));
    for issue in &issues {
        println!("  {issue}");
    }
    std::process::exit(0)
}

/// The convert command: a mod's characters made packs, or its game, each with what it leaves out.
fn convert(mut args: impl Iterator<Item = String>) -> ! {
    let (Some(source), Some(out), None) = (args.next(), args.next(), args.next()) else { usage("convert MOD OUTDIR?") };
    let made = library::convert_to(Path::new(&source), Path::new(&out), |done, of| {
        eprintln!("{} of {of}...", done + 1);
        true
    });
    let m = made.unwrap_or_else(|why| {
        eprintln!("{source}: {why}");
        std::process::exit(1)
    });
    println!("{}: {} characters", m.name, m.characters.len());
    for e in &m.errors {
        println!("  a script failed: {e}");
    }
    for c in &m.characters {
        match &c.pack {
            Ok(pack) => println!("{}: {}", c.name, Path::new(&out).join(pack).display()),
            Err(why) => println!("{}: not made: {why}", c.name),
        }
        for issue in &c.issues {
            println!("  {issue}");
        }
    }
    if let Some(g) = &m.game {
        match &g.pack {
            Ok(pack) => println!("its game, {} levels: {}", g.levels.len(), Path::new(&out).join(pack).display()),
            Err(why) => println!("its game not made: {why}"),
        }
        for issue in &g.issues {
            println!("  {issue}");
        }
    }
    if let Some(g) = &m.moves {
        match &g.pack {
            Ok(pack) => println!("its characters' moves: {}", Path::new(&out).join(pack).display()),
            Err(why) => println!("its characters' moves not made: {why}"),
        }
        for issue in &g.issues {
            println!("  {issue}");
        }
    }
    let game = m.game.iter().map(|g| g.pack.is_ok());
    std::process::exit(if m.characters.iter().map(|c| c.pack.is_ok()).chain(game).any(|made| made) { 0 } else { 1 })
}

fn main() {
    fine_timers();
    attach_console();
    // Old macOS versions tell an app opened from the Finder its process serial number (-psn_...).
    let mut args = std::env::args().skip(1).filter(|arg| !arg.starts_with("-psn_"));
    let host = match args.next().as_deref() {
        None => {
            if let Err(e) = gui::run() {
                eprintln!("{e}");
                std::process::exit(1);
            }
            return;
        }
        Some("host") => true,
        Some("join") => false,
        Some("convert") => convert(args),
        Some("convert-level") => convert_level(args),
        Some("convert-mod") => convert_mod(args),
        Some("convert-lua") => convert_lua(args),
        _ => usage("host, join, convert, convert-level, convert-mod or convert-lua?"),
    };
    let setup = parse_args(args, host);
    let mut terminal = Terminal::default();
    let stop = terminal.stop.clone();
    if let Err(e) = ctrlc::set_handler(move || stop.store(true, Ordering::Relaxed)) {
        eprintln!("Can't catch Ctrl+C: {e}");
    }
    match play::play(&setup, &mut terminal) {
        Ok(why) => println!("{why}"),
        Err(why) => {
            println!("{why}");
            std::process::exit(1);
        }
    }
}
