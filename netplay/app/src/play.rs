//! One game from start to end, the same from the command line and the window: link to the console, open
//! a room (host) or join one (guest) on the room server, then relay the consoles' packets (relay.rs).

use crate::console::{Console, mailbox_from_symbols};
use crate::direct::{Addresses, Public, lan_address};
use crate::link::{LINK_PROTOCOL, Link, PEER_COMPUTER, hello_protocol, role_message, room_message};
use crate::net::{Net, Simulation};
use crate::packs;
use crate::relay::{self, Side};
use crate::rooms::{self, lobby};
use crate::sc64::Sc64;
use crate::sync::Have;
use sm64coopdx_online_proto::{Code, Fetch, Offered};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, mpsc};
use std::time::Duration;

/// Characters in a player's name.
pub const NAME_MAX: usize = 16;

/// A name as coopdx takes it (network_player_name_valid: no spaces or backslashes): letters, digits, -
/// and _, at most `NAME_MAX` of them.
pub fn player_name(text: &str) -> String {
    text.chars().filter(|c| c.is_ascii_alphanumeric() || *c == '-' || *c == '_').take(NAME_MAX).collect()
}

/// A player in the host's game, for its window.
#[derive(Clone, Debug)]
pub struct Player {
    pub name: String,
    pub connected: bool,
    /// Gone quiet for a while.
    pub lost: bool,
    pub ping_ms: Option<f64>,
    /// A guest's way with the host's packs, until its console joins.
    pub fetch: Option<Fetch>,
}

/// What the netcode tells the person playing.
pub enum Event {
    /// A line for the log.
    Log(String),
    /// The host's room, under this code.
    Room(Code),
    /// Host: the mods its packs have, which the console has off until its player switches them on there.
    Mods(Vec<String>),
    /// Host: the guests in the game, after any change and every few seconds.
    Players(Vec<Player>),
    /// Guest: reached the host (their name).
    Playing(String),
    /// Guest: the connection's latest numbers, every few seconds.
    Status(String),
    /// A line the console's chat has: a mod's, or a player's.
    Chat(String),
}

/// The command line or the window.
pub trait Ui {
    fn report(&mut self, event: Event);
    /// Host: someone asks to join.
    fn ask(&mut self, guest: &str);
    /// Host: the answer to the last `ask`, once there is one.
    fn answer(&mut self) -> Option<bool>;
    /// Guest: no such room (`why`); another code to try, or None to give up.
    fn retry_code(&mut self, why: &str) -> Option<Code>;
    /// Guest: the host's game has these character packs, which its console must have to join (`have`: those it
    /// has already, or plays without); the player's yes or no, to get them and join, through `answer`.
    fn confirm_packs(&mut self, host: &str, packs: &[Offered], have: &[Have]);
    /// What the person has typed for their console's chat, once there's something: a mod's command, or something to say to everyone.
    fn typed(&mut self) -> Option<String>;
    /// The person left: end the game.
    fn stopped(&self) -> bool;
}

pub fn log(ui: &mut dyn Ui, line: impl Into<String>) {
    ui.report(Event::Log(line.into()));
}

/// Event::Mods, said to the host.
pub fn switch_on(mods: &[String]) -> String {
    let one = if mods.len() == 1 { "it" } else { "one" };
    format!("On your console, switched off: {}. To play {one}, pause, press R, choose Mods and switch it on.", mods.join(", "))
}

pub struct Setup {
    pub host: bool,
    /// The room server.
    pub server: String,
    /// Guest: the room to join.
    pub code: Option<Code>,
    pub name: String,
    /// Host: accept every guest without asking (tests).
    pub accept_all: bool,
    pub ares_port: u16,
    /// Ares: the ROM's symbols (`mips-linux-gnu-nm -n`), for the console's mailbox.
    pub ares_symbols: Option<String>,
    pub port: u16,
    pub sim: Simulation,
    /// A real console on a SummerCart64 instead of Ares; its log (IS-Viewer) goes to `isv_log`.
    pub sc64: bool,
    /// The cartridge's serial port; None finds it.
    pub sc64_port: Option<String>,
    pub isv_log: Option<std::path::PathBuf>,
    /// Host: the character packs the console's game is to have besides its ROM's (packs.rs), in the list's order.
    pub packs: Vec<std::path::PathBuf>,
    /// Guest: the folder it keeps character packs in, where the host's go (its received/).
    pub packs_folder: Option<std::path::PathBuf>,
}

/// Plays one game. Ok says how it ended normally, Err why it couldn't go on.
pub fn play(setup: &Setup, ui: &mut dyn Ui) -> Result<String, String> {
    if !setup.host && !setup.packs.is_empty() {
        return Err("A guest's game has the host's packs, not its own: packs are for hosting.".into());
    }
    let packs = packs::load(&setup.packs)?;
    let mut console: Box<dyn Link> = if setup.sc64 {
        log(ui, "Connecting to the SummerCart64...");
        let isv: Option<Box<dyn std::io::Write + Send>> = match &setup.isv_log {
            Some(path) => Some(Box::new(std::fs::File::create(path).map_err(|e| format!("Can't write {}: {e}", path.display()))?)),
            None => None,
        };
        let sc64 = Sc64::open(setup.sc64_port.as_deref(), isv)?;
        log(ui, "SummerCart64 found. Waiting for the game: start it from the SD card.");
        Box::new(sc64)
    } else {
        let symbols = setup.ares_symbols.as_deref().ok_or("Ares needs the ROM's symbols: --ares-symbols PATH")?;
        let mailbox = mailbox_from_symbols(symbols)?;
        log(ui, format!("Connecting to Ares's debug server on port {}...", setup.ares_port));
        Box::new(Console::connect(setup.ares_port, mailbox, Duration::from_secs(60), &|| ui.stopped()).map_err(|e| format!("Can't reach Ares: {e}"))?)
    };

    // The console's hello (every second), with the link's protocol.
    loop {
        if ui.stopped() {
            return Ok("Left.".into());
        }
        let hello = console.exchange().map_err(|e| e.to_string())?.into_iter().find_map(|(peer, d)| (peer == PEER_COMPUTER).then(|| hello_protocol(&d)).flatten());
        for line in console.console_lines() {
            log(ui, line);
        }
        match hello {
            Some(LINK_PROTOCOL) => break,
            Some(protocol) if protocol < LINK_PROTOCOL => {
                return Err(format!("The ROM is older than this app (link protocol {protocol}, the app's {LINK_PROTOCOL}): update the ROM."));
            }
            Some(protocol) => {
                return Err(format!("The ROM is newer than this app (link protocol {protocol}, the app's {LINK_PROTOCOL}): update the app."));
            }
            None => std::thread::sleep(Duration::from_millis(10)),
        }
    }
    log(ui, "Console ready.");
    if !packs::deliver(console.as_mut(), &packs, ui)? {
        return Ok("Left.".into());
    }

    let mut net = Net::bind(setup.port, setup.sim).map_err(|e| format!("Can't use UDP port {}: {e}", setup.port))?;
    let Some(mut public) = Public::find(&mut net, ui) else { return Ok("Left.".into()) };
    let addresses = Addresses { public: public.address(), lan: lan_address(setup.port) };
    if setup.host {
        let (server, code, owner) = rooms::open(&setup.server, &setup.name, addresses)?;
        ui.report(Event::Room(code));
        let mods = packs.mods();
        if !mods.is_empty() {
            ui.report(Event::Mods(mods));
        }
        log(ui, format!("Room {code} is open: the others join with its code."));
        console.send(PEER_COMPUTER, role_message(true, &setup.name));
        console.send(PEER_COMPUTER, room_message(Some(code)));
        let (to_relay, from_lobby) = mpsc::channel();
        let (to_lobby, answers) = mpsc::channel();
        let stop = Arc::new(AtomicBool::new(false));
        let lobby_stop = stop.clone();
        let lobby_thread = std::thread::spawn(move || lobby(server, code, owner, to_relay, answers, lobby_stop));
        let side = Side::Host { from_lobby, to_lobby, accept_all: setup.accept_all, packs };
        let end = relay::run(console.as_mut(), &mut net, &mut public, side, &setup.name, ui);
        stop.store(true, Ordering::Relaxed);
        let _ = lobby_thread.join();
        // the room is closed: the console, which plays on, no longer shows its code
        console.send(PEER_COMPUTER, room_message(None));
        let _ = console.exchange();
        end
    } else {
        let code = setup.code.ok_or("Join which room?")?;
        let Some((host, code)) = rooms::join(&setup.server, &mut net, &mut public, addresses, &setup.name, code, ui)? else {
            return Ok("Left.".into());
        };
        let side = Side::Guest { host, code, folder: setup.packs_folder.clone(), accept: setup.accept_all };
        relay::run(console.as_mut(), &mut net, &mut public, side, &setup.name, ui)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names_are_what_coopdx_takes() {
        assert_eq!(player_name("Flo Wolfe"), "FloWolfe");
        assert_eq!(player_name("Zoë-Q (laptop)"), "Zo-Qlaptop");
        assert_eq!(player_name("a\\b_c"), "ab_c");
        assert_eq!(player_name(&"x".repeat(40)).len(), NAME_MAX);
    }
}
