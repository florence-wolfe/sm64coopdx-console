//! The link between this app and its console: Ares's debug server (console.rs) or a SummerCart64's
//! USB (sc64.rs). Either way, the console's datagrams (n64/src/link.h in this repository), each with its
//! peer: on a host's console, the guest it's from or for (a number this app gives each); on a guest's,
//! the host, 0; and PEER_COMPUTER for the control messages between the console and this app.

use crate::gdb::GdbError;
use sm64coopdx_online_proto::Code;
use std::fmt;
use std::time::Duration;

pub const PEER_COMPUTER: u8 = 0xFE;
/// A host's console's datagram for several of its guests at once: its first byte how many, then each one's
/// peer number, then the datagram, which this app sends each of them (n64/src/net.c's n64_net_send_many).
pub const PEER_MANY: u8 = 0xFD;
/// The control messages' and the datagrams' version: the console's must be the same (its hello). 2: PEER_MANY.
/// 3: PACKS. 4: packs' levels and mods' code, which the console runs as they come, so an app that gives it only the
/// player's own (sync.rs's own_code) and checks the rest (check.rs). 5: CHAT.
pub const LINK_PROTOCOL: u32 = 5;
/// Control messages, by their first byte (n64/src/link.h's enum LinkControl).
pub const HELLO: u8 = 1;
pub const HOST: u8 = 2;
pub const JOIN: u8 = 3;
pub const PEER_GONE: u8 = 4;
pub const ROOM: u8 = 6;
pub const PACKS: u8 = 7;
pub const CHAT: u8 = 8;
/// The longest name the console takes in a role message.
pub const ROLE_NAME_MAX: usize = 31;
/// The longest line its chat does.
pub const CHAT_MAX: usize = 499;

/// A datagram and its peer.
pub type Datagram = (u8, Vec<u8>);

pub enum LinkError {
    /// The console was reset or powered off: the game can't go on.
    Reset(String),
    Lost(String),
}

impl fmt::Display for LinkError {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        match self {
            LinkError::Reset(e) | LinkError::Lost(e) => write!(f, "{e}"),
        }
    }
}

impl From<GdbError> for LinkError {
    fn from(e: GdbError) -> LinkError {
        match e {
            GdbError::Stopped(_) => LinkError::Reset(e.to_string()),
            e => LinkError::Lost(e.to_string()),
        }
    }
}

pub trait Link {
    /// Queues a datagram for the console; it goes out in a later exchange.
    fn send(&mut self, peer: u8, datagram: Vec<u8>);
    /// One round with the console: sends what's queued, returns the console's new datagrams.
    fn exchange(&mut self) -> Result<Vec<Datagram>, LinkError>;
    fn average_round_trip(&self) -> Duration;
    /// The console's network log lines ("coopdx:") since the last call, where the app sees its log
    /// (SummerCart64).
    fn console_lines(&mut self) -> Vec<String> {
        vec![]
    }
    /// Puts character packs (packs.rs: one after another, then an end mark) in the cartridge's memory, where
    /// the game reads them once told to, and checks they're there. Ares has no cartridge to write: a test's
    /// ROM has them there already (n64/tools/characters.py deliver).
    fn put_packs(&mut self, _packs: &[u8]) -> Result<(), String> {
        Ok(())
    }
}

/// The control message that has the console host a game, or join this app's, as the player named.
pub fn role_message(host: bool, name: &str) -> Vec<u8> {
    let mut end = name.len().min(ROLE_NAME_MAX);
    while !name.is_char_boundary(end) {
        end -= 1;
    }
    let mut m = vec![if host { HOST } else { JOIN }];
    m.extend_from_slice(&name.as_bytes()[..end]);
    m
}

/// The control message that tells the console its game's room code, which its player list shows; None: no
/// room.
pub fn room_message(code: Option<Code>) -> Vec<u8> {
    let mut m = vec![ROOM];
    if let Some(code) = code {
        m.extend_from_slice(code.to_string().as_bytes());
    }
    m
}

/// The control message that has the console read the packs this app put in its cartridge's memory,
/// or (false) only its ROM's again.
pub fn packs_message(have: bool) -> Vec<u8> {
    vec![PACKS, u8::from(have)]
}

/// The console's answer to it, once it has done so: which of the two, the packs its game reads (a pack's
/// `abi`), and the checksum of each pack it has from there.
pub fn packs_report(datagram: &[u8]) -> Option<(bool, u32, Vec<u32>)> {
    if datagram.len() < 6 || datagram[0] != PACKS || !(datagram.len() - 6).is_multiple_of(4) {
        return None;
    }
    let word = |bytes: &[u8]| u32::from_be_bytes(bytes.try_into().unwrap());
    Some((datagram[1] != 0, word(&datagram[2..6]), datagram[6..].chunks(4).map(word).collect()))
}

/// The control message that has the console's chat take a line its player typed: a command, or something to say. The game's
/// text is ASCII: what isn't is left out.
pub fn chat_message(line: &str) -> Vec<u8> {
    let mut m = vec![CHAT];
    m.extend(line.trim().bytes().filter(|b| (b' '..=b'~').contains(b)).take(CHAT_MAX));
    m
}

/// A line the console's chat has, from it.
pub fn chat_line(datagram: &[u8]) -> Option<String> {
    let (&kind, line) = datagram.split_first()?;
    (kind == CHAT).then(|| String::from_utf8_lossy(line).into_owned())
}

/// The protocol in the console's hello.
pub fn hello_protocol(datagram: &[u8]) -> Option<u32> {
    (datagram.len() == 5 && datagram[0] == HELLO).then(|| u32::from_be_bytes(datagram[1..5].try_into().unwrap()))
}

/// Packs datagrams as the console's link frames them: each its length (2 bytes), its peer, its bytes.
pub fn frame(datagrams: impl IntoIterator<Item = Datagram>) -> Vec<u8> {
    let mut out = vec![];
    for (peer, d) in datagrams {
        out.extend_from_slice(&(d.len() as u16).to_be_bytes());
        out.push(peer);
        out.extend_from_slice(&d);
    }
    out
}

/// Takes the complete framed datagrams off the front of `bytes`, leaving a partial one.
pub fn unframe(bytes: &mut Vec<u8>) -> Vec<Datagram> {
    let mut out = vec![];
    let mut at = 0;
    while bytes.len() - at >= 3 {
        let len = usize::from(u16::from_be_bytes([bytes[at], bytes[at + 1]]));
        if bytes.len() - at < 3 + len {
            break;
        }
        out.push((bytes[at + 2], bytes[at + 3..at + 3 + len].to_vec()));
        at += 3 + len;
    }
    bytes.drain(..at);
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frames_split_anywhere() {
        let datagrams = vec![(1, vec![9; 300]), (PEER_COMPUTER, vec![HELLO, 0, 0, 0, 1]), (0, vec![])];
        let bytes = frame(datagrams.clone());
        // Fed a byte at a time, the same datagrams come out, each once complete.
        let mut buffer = vec![];
        let mut got = vec![];
        for &b in &bytes {
            buffer.push(b);
            got.extend(unframe(&mut buffer));
        }
        assert_eq!(got, datagrams);
        assert!(buffer.is_empty());
    }

    #[test]
    fn role_names_fit_the_console() {
        assert_eq!(role_message(true, "Flo"), b"\x02Flo");
        let long = role_message(false, &"é".repeat(20)); // 40 bytes: cut to 30, at a character boundary
        assert_eq!((long[0], long.len()), (JOIN, 1 + 30));
    }

    #[test]
    fn room_codes_as_the_console_shows_them() {
        let code = Code::parse("k7qx 2m4p").unwrap();
        assert_eq!(room_message(Some(code)), b"\x06K7QX-2M4P");
        assert_eq!(room_message(None), vec![ROOM]);
    }

    #[test]
    fn packs_reports() {
        assert_eq!(packs_message(true), [PACKS, 1]);
        assert_eq!(packs_report(&[PACKS, 0, 0xF6, 0xC1, 0x9D, 0x13]), Some((false, 0xF6C1_9D13, vec![])));
        let two = [PACKS, 1, 0, 0, 0, 9, 0xC9, 0xAE, 0x08, 0x70, 0, 0, 0, 5];
        assert_eq!(packs_report(&two), Some((true, 9, vec![0xC9AE_0870, 5])));
        assert_eq!(packs_report(&two[..11]), None); // cut short
        assert_eq!(packs_report(&[HELLO, 0, 0, 0, 3, 0]), None);
    }

    #[test]
    fn chat_lines() {
        assert_eq!(chat_message(" /flood start 12\n"), b"\x08/flood start 12");
        assert_eq!(chat_message("Zoë: hi"), b"\x08Zo: hi");
        assert_eq!(chat_message(&"x".repeat(600)).len(), 1 + CHAT_MAX);
        assert_eq!(chat_line(b"\x08\\#ff0\\Flo: hi"), Some("\\#ff0\\Flo: hi".to_string()));
        assert_eq!(chat_line(&[HELLO, 0, 0, 0, 5]), None);
        assert_eq!(chat_line(&[]), None);
    }

    #[test]
    fn hellos() {
        assert_eq!(hello_protocol(&[HELLO, 0, 0, 0, 1]), Some(1));
        assert_eq!(hello_protocol(&[HOST, 0, 0, 0, 1]), None);
        assert_eq!(hello_protocol(&[HELLO, 0, 0]), None);
    }
}
