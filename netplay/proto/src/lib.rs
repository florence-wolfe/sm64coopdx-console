//! Message formats for sm64coopdx console online: UDP, big-endian, between a game's host app and each of
//! its guests' (a lobby: the guests talk only to the host, as coopdx's own sockets do), once each knows
//! the other's addresses from the room server: the hello that opens the path through both routers, pings,
//! and the consoles' datagrams (coopdx's packets, n64/src/link.h), one in each, as the consoles' network
//! sends them: unreliable and unordered, as UDP, since coopdx's network resends what must arrive. Each
//! carries the session, a number only the two apps know (the guest's join id), so stray packets are
//! ignored.
//!
//! Every packet starts with the magic, the protocol version and the message type.

pub const VERSION: u8 = 1;
pub const MAGIC: [u8; 4] = *b"CDXN";
/// The longest console datagram a packet carries: the console's longest (its PACKET_LENGTH, 1024 bytes,
/// and a 4-byte hash) with room, well under a typical path MTU.
pub const MAX_DATAGRAM: usize = 1100;
/// Longest player name, in bytes of UTF-8.
pub const MAX_NAME: usize = 32;
pub const DEFAULT_APP_PORT: u16 = 46500;

use std::fmt;

/// A room code: 40 random bits, written as 8 characters of Crockford's base32 (digits and capital
/// letters without I, L, O and U), as `K7QX-2M4P`.
#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
pub struct Code(u64);

const ALPHABET: &[u8; 32] = b"0123456789ABCDEFGHJKMNPQRSTVWXYZ";
const CODE_CHARS: usize = 8;

/// The values of a code's characters as people type them: any case, with or without dashes or
/// spaces, and the look-alikes I and L for 1 and O for 0.
fn digits(text: &str) -> Option<Vec<u8>> {
    text.chars()
        .filter(|c| *c != '-' && !c.is_whitespace())
        .map(|c| {
            let c = match c.to_ascii_uppercase() {
                'I' | 'L' => '1',
                'O' => '0',
                c => c,
            };
            ALPHABET.iter().position(|&a| char::from(a) == c).map(|v| v as u8)
        })
        .collect()
}

impl Code {
    pub fn from_random(bytes: [u8; 5]) -> Code {
        Code(bytes.iter().fold(0, |code, &b| code << 8 | u64::from(b)))
    }

    pub fn parse(text: &str) -> Option<Code> {
        let digits = digits(text)?;
        (digits.len() == CODE_CHARS).then(|| Code(digits.iter().fold(0, |code, &d| code << 5 | u64::from(d))))
    }
}

impl fmt::Display for Code {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        for i in 0..CODE_CHARS {
            if i == CODE_CHARS / 2 {
                f.write_str("-")?;
            }
            let value = (self.0 >> (5 * (CODE_CHARS - 1 - i))) & 31;
            write!(f, "{}", char::from(ALPHABET[value as usize]))?;
        }
        Ok(())
    }
}

/// Between a host's app and a guest's, with the session.
#[derive(Clone, Debug, PartialEq)]
pub enum Peer {
    /// Sent to every address the other app might have until it answers; `heard` says this app has
    /// heard from it. `name`: its player's.
    Hello { heard: bool, name: String },
    /// `sent_us` is the sender's clock, returned as is in the pong.
    Ping { sent_us: u64 },
    Pong { sent_us: u64 },
    /// A console datagram, for the other app's console.
    Data { datagram: Vec<u8> },
    /// Leaving on purpose.
    Bye,
}

#[derive(Debug, PartialEq, Eq)]
pub enum DecodeError {
    /// Not one of this protocol's packets.
    NotOurs,
    /// Another protocol version.
    Version(u8),
    Malformed,
}

pub fn encode(session: u64, message: &Peer) -> Vec<u8> {
    use Peer::*;
    let mut w = Writer::new(MAGIC);
    match message {
        Hello { heard, name } => {
            w.u8(1).u64(session).u8(u8::from(*heard)).name(name);
        }
        Ping { sent_us } => {
            w.u8(2).u64(session).u64(*sent_us);
        }
        Pong { sent_us } => {
            w.u8(3).u64(session).u64(*sent_us);
        }
        Data { datagram } => {
            let len = datagram.len().min(MAX_DATAGRAM);
            w.u8(4).u64(session).u16(len as u16).bytes(&datagram[..len]);
        }
        Bye => {
            w.u8(5).u64(session);
        }
    }
    w.0
}

/// The session and the message.
pub fn decode(data: &[u8]) -> Result<(u64, Peer), DecodeError> {
    use Peer::*;
    let mut r = Reader { data, pos: 0 };
    let magic: [u8; 4] = r.take(4).ok_or(DecodeError::NotOurs)?.try_into().unwrap();
    if magic != MAGIC {
        return Err(DecodeError::NotOurs);
    }
    let version = r.u8().ok_or(DecodeError::Malformed)?;
    if version != VERSION {
        return Err(DecodeError::Version(version));
    }
    let message = (|| {
        let kind = r.u8()?;
        let session = r.u64()?;
        let message = match kind {
            1 => Hello { heard: r.flag()?, name: r.name()? },
            2 => Ping { sent_us: r.u64()? },
            3 => Pong { sent_us: r.u64()? },
            4 => {
                let len = usize::from(r.u16()?);
                if len > MAX_DATAGRAM {
                    return None;
                }
                Data { datagram: r.take(len)?.to_vec() }
            }
            5 => Bye,
            _ => return None,
        };
        Some((session, message))
    })();
    match message {
        Some(message) if r.pos == data.len() => Ok(message),
        _ => Err(DecodeError::Malformed),
    }
}

struct Writer(Vec<u8>);

impl Writer {
    fn new(magic: [u8; 4]) -> Writer {
        let mut w = Writer(Vec::with_capacity(64));
        w.bytes(&magic).u8(VERSION);
        w
    }
    fn bytes(&mut self, b: &[u8]) -> &mut Writer {
        self.0.extend_from_slice(b);
        self
    }
    fn u8(&mut self, v: u8) -> &mut Writer {
        self.bytes(&[v])
    }
    fn u16(&mut self, v: u16) -> &mut Writer {
        self.bytes(&v.to_be_bytes())
    }
    fn u64(&mut self, v: u64) -> &mut Writer {
        self.bytes(&v.to_be_bytes())
    }
    /// Cut to MAX_NAME bytes at a character boundary.
    fn name(&mut self, name: &str) -> &mut Writer {
        let mut end = name.len().min(MAX_NAME);
        while !name.is_char_boundary(end) {
            end -= 1;
        }
        self.u8(end as u8).bytes(&name.as_bytes()[..end])
    }
}

struct Reader<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> Reader<'a> {
    fn take(&mut self, n: usize) -> Option<&'a [u8]> {
        let b = self.data.get(self.pos..self.pos + n)?;
        self.pos += n;
        Some(b)
    }
    fn u8(&mut self) -> Option<u8> {
        Some(self.take(1)?[0])
    }
    fn flag(&mut self) -> Option<bool> {
        match self.u8()? {
            0 => Some(false),
            1 => Some(true),
            _ => None,
        }
    }
    fn u16(&mut self) -> Option<u16> {
        Some(u16::from_be_bytes(self.take(2)?.try_into().ok()?))
    }
    fn u64(&mut self) -> Option<u64> {
        Some(u64::from_be_bytes(self.take(8)?.try_into().ok()?))
    }
    fn name(&mut self) -> Option<String> {
        let len = usize::from(self.u8()?);
        if len > MAX_NAME {
            return None;
        }
        String::from_utf8(self.take(len)?.to_vec()).ok()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn codes_print_and_parse() {
        let code = Code::from_random([0xA5, 0x3C, 0x0F, 0xF0, 0x81]);
        let text = code.to_string();
        assert_eq!(text.len(), 9);
        assert_eq!(&text[4..5], "-");
        assert_eq!(Code::parse(&text), Some(code));
        assert_eq!(Code::parse(&text.to_lowercase().replace('-', " ")), Some(code));
        assert_eq!(Code::from_random([0; 5]).to_string(), "0000-0000");
        assert_eq!(Code::from_random([0xFF; 5]).to_string(), "ZZZZ-ZZZZ");
    }

    #[test]
    fn code_look_alikes_and_mistakes() {
        assert_eq!(Code::parse("OOOO-IIII"), Code::parse("0000-1111"));
        assert_eq!(Code::parse("oooo-llll"), Code::parse("0000-1111"));
        assert_eq!(Code::parse("0000-111"), None); // too short
        assert_eq!(Code::parse("0000-11111"), None); // too long
        assert_eq!(Code::parse("0000-111U"), None); // U isn't in the alphabet
    }

    #[test]
    fn peer_round_trip() {
        let messages = [
            Peer::Hello { heard: true, name: "Flo".into() },
            Peer::Ping { sent_us: 123_456 },
            Peer::Pong { sent_us: 123_456 },
            Peer::Data { datagram: vec![7; 1028] },
            Peer::Data { datagram: vec![] },
            Peer::Bye,
        ];
        for m in messages {
            assert_eq!(decode(&encode(0xDEAD_BEEF, &m)), Ok((0xDEAD_BEEF, m.clone())), "{m:?}");
        }
    }

    #[test]
    fn datagrams_are_cut_to_max_datagram() {
        let m = Peer::Data { datagram: vec![1; MAX_DATAGRAM + 10] };
        match decode(&encode(1, &m)) {
            Ok((_, Peer::Data { datagram })) => assert_eq!(datagram.len(), MAX_DATAGRAM),
            other => panic!("{other:?}"),
        }
    }

    #[test]
    fn long_names_are_cut_at_a_character_boundary() {
        let name = "é".repeat(MAX_NAME); // 2 bytes each
        match decode(&encode(0, &Peer::Hello { heard: false, name })) {
            Ok((_, Peer::Hello { name, .. })) => assert_eq!(name, "é".repeat(MAX_NAME / 2)),
            other => panic!("{other:?}"),
        }
    }

    #[test]
    fn bad_packets() {
        assert_eq!(decode(b"HTTP/1.1"), Err(DecodeError::NotOurs));
        assert_eq!(decode(b"CD"), Err(DecodeError::NotOurs));
        let mut packet = encode(1, &Peer::Bye);
        packet[4] = VERSION + 1;
        assert_eq!(decode(&packet), Err(DecodeError::Version(VERSION + 1)));
        let packet = encode(1, &Peer::Ping { sent_us: 5 });
        assert_eq!(decode(&packet[..packet.len() - 1]), Err(DecodeError::Malformed));
        let mut long = packet.clone();
        long.push(0);
        assert_eq!(decode(&long), Err(DecodeError::Malformed));
        let mut unknown = encode(1, &Peer::Bye);
        unknown[5] = 99;
        assert_eq!(decode(&unknown), Err(DecodeError::Malformed));
        // the splitscreen app's packets aren't ours
        assert_eq!(decode(b"S64N\x02\x05"), Err(DecodeError::NotOurs));
    }
}
