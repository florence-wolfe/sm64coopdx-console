//! Message formats for sm64coopdx console online: UDP, big-endian, between a game's host app and each of
//! its guests' (a lobby: the guests talk only to the host, as coopdx's own sockets do), once each knows
//! the other's addresses from the room server: the hello that opens the path through both routers, pings,
//! and the consoles' datagrams (coopdx's packets, n64/src/link.h), one in each, as the consoles' network
//! sends them: unreliable and unordered, as UDP, since coopdx's network resends what must arrive. Each
//! carries the session, a number only the two apps know (the guest's join id), so stray packets are
//! ignored. And the host's character packs, which a guest's app asks for, list and pieces, again until they've
//! all come (the host's app answers each request as it comes, keeping nothing), telling the host's how far it is.
//!
//! Every packet starts with the magic, the protocol version and the message type.

/// 3: Hello's release; a pack's mod's source in the list. 4: whether a pack is characters' moves.
pub const VERSION: u8 = 4;
pub const MAGIC: [u8; 4] = *b"CDXN";
/// The longest console datagram a packet carries: the console's longest (its PACKET_LENGTH, 1024 bytes,
/// and a 4-byte hash) with room, well under a typical path MTU.
pub const MAX_DATAGRAM: usize = 1100;
/// Longest player name, in bytes of UTF-8.
pub const MAX_NAME: usize = 32;
/// A pack's piece: its bytes from its number times this on.
pub const CHUNK: usize = 1024;
/// Entries in a page of the host's packs' list, a page a packet (each with a source at most: 266 bytes).
pub const LIST_PAGE: usize = 4;
/// Longest pack description (its characters' names), in bytes of UTF-8.
pub const MAX_DESCRIPTION: usize = 64;
/// Longest download address of a pack's mod.
pub const MAX_SOURCE: usize = 160;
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

/// One of the host's character packs, as its list offers it.
#[derive(Clone, Debug, PartialEq)]
pub struct Offered {
    pub size: u32,
    /// Its checksum (its header's).
    pub checksum: u32,
    /// Its characters' names.
    pub description: String,
    /// The mod it's made of, if the host downloaded it (the guest's app makes its own of the same file).
    pub source: Option<Source>,
    /// Whether it's characters' moves, scripts: a guest without the mod plays without them, and isn't sent them.
    pub moves: bool,
}

/// A mod's file: its download address and SHA-256.
#[derive(Clone, Debug, PartialEq)]
pub struct Source {
    pub url: String,
    pub sha256: [u8; 32],
}

/// Where a guest is with the host's packs, before its console joins.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Fetch {
    /// Its player's deciding whether to take them.
    Deciding,
    /// Getting them: the bytes come, and to come.
    Downloading { got: u32, all: u32 },
    /// Putting them in its console.
    Loading,
}

/// Between a host's app and a guest's, with the session.
#[derive(Clone, Debug, PartialEq)]
pub enum Peer {
    /// Sent to every address the other app might have until it answers; `heard` says this app has
    /// heard from it. `name`: its player's; `release`: its app's (everyone in a game has the same).
    Hello { heard: bool, name: String, release: String },
    /// `sent_us` is the sender's clock, returned as is in the pong.
    Ping { sent_us: u64 },
    Pong { sent_us: u64 },
    /// A console datagram, for the other app's console.
    Data { datagram: Vec<u8> },
    /// Leaving on purpose.
    Bye,
    /// Guest: a page of the host's packs' list.
    ListWant { page: u8 },
    /// Host: a page of its packs' list (`pages` in all; none: one, with no entries).
    List { page: u8, pages: u8, entries: Vec<Offered> },
    /// Guest: a piece of a pack (by its place in the list).
    ChunkWant { pack: u8, chunk: u32 },
    /// Host: that piece (CHUNK bytes, the last fewer).
    Chunk { pack: u8, chunk: u32, data: Vec<u8> },
    /// Guest: where it is with them (again now and then).
    Fetching(Fetch),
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
        Hello { heard, name, release } => {
            w.u8(1).u64(session).u8(u8::from(*heard)).name(name).name(release);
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
        ListWant { page } => {
            w.u8(6).u64(session).u8(*page);
        }
        List { page, pages, entries } => {
            w.u8(7).u64(session).u8(*page).u8(*pages).u8(entries.len().min(LIST_PAGE) as u8);
            for e in entries.iter().take(LIST_PAGE) {
                w.u32(e.size).u32(e.checksum).text(&e.description, MAX_DESCRIPTION);
                match &e.source {
                    Some(s) => w.u8(1).text(&s.url, MAX_SOURCE).bytes(&s.sha256),
                    None => w.u8(0),
                };
                w.u8(e.moves as u8);
            }
        }
        ChunkWant { pack, chunk } => {
            w.u8(8).u64(session).u8(*pack).u32(*chunk);
        }
        Chunk { pack, chunk, data } => {
            let len = data.len().min(CHUNK);
            w.u8(9).u64(session).u8(*pack).u32(*chunk).u16(len as u16).bytes(&data[..len]);
        }
        Fetching(fetch) => {
            let (step, got, all) = match *fetch {
                Fetch::Deciding => (0, 0, 0),
                Fetch::Downloading { got, all } => (1, got, all),
                Fetch::Loading => (2, 0, 0),
            };
            w.u8(10).u64(session).u8(step).u32(got).u32(all);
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
            1 => Hello { heard: r.flag()?, name: r.name()?, release: r.name()? },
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
            6 => ListWant { page: r.u8()? },
            7 => {
                let (page, pages, count) = (r.u8()?, r.u8()?, usize::from(r.u8()?));
                if count > LIST_PAGE {
                    return None;
                }
                let mut entries = vec![];
                for _ in 0..count {
                    let (size, checksum, description) = (r.u32()?, r.u32()?, r.text(MAX_DESCRIPTION)?);
                    let source = match r.u8()? {
                        0 => None,
                        1 => Some(Source { url: r.text(MAX_SOURCE)?, sha256: r.take(32)?.try_into().ok()? }),
                        _ => return None,
                    };
                    entries.push(Offered { size, checksum, description, source, moves: r.flag()? });
                }
                List { page, pages, entries }
            }
            8 => ChunkWant { pack: r.u8()?, chunk: r.u32()? },
            9 => {
                let (pack, chunk, len) = (r.u8()?, r.u32()?, usize::from(r.u16()?));
                if len > CHUNK {
                    return None;
                }
                Chunk { pack, chunk, data: r.take(len)?.to_vec() }
            }
            10 => {
                let (step, got, all) = (r.u8()?, r.u32()?, r.u32()?);
                Fetching(match step {
                    0 => Fetch::Deciding,
                    1 => Fetch::Downloading { got, all },
                    2 => Fetch::Loading,
                    _ => return None,
                })
            }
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
    fn u32(&mut self, v: u32) -> &mut Writer {
        self.bytes(&v.to_be_bytes())
    }
    fn u64(&mut self, v: u64) -> &mut Writer {
        self.bytes(&v.to_be_bytes())
    }
    /// Cut to MAX_NAME bytes at a character boundary.
    fn name(&mut self, name: &str) -> &mut Writer {
        self.text(name, MAX_NAME)
    }
    /// Cut to `most` bytes at a character boundary.
    fn text(&mut self, text: &str, most: usize) -> &mut Writer {
        let mut end = text.len().min(most);
        while !text.is_char_boundary(end) {
            end -= 1;
        }
        self.u8(end as u8).bytes(&text.as_bytes()[..end])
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
    fn u32(&mut self) -> Option<u32> {
        Some(u32::from_be_bytes(self.take(4)?.try_into().ok()?))
    }
    fn u64(&mut self) -> Option<u64> {
        Some(u64::from_be_bytes(self.take(8)?.try_into().ok()?))
    }
    fn name(&mut self) -> Option<String> {
        self.text(MAX_NAME)
    }
    fn text(&mut self, most: usize) -> Option<String> {
        let len = usize::from(self.u8()?);
        if len > most {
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
            Peer::Hello { heard: true, name: "Flo".into(), release: "0.0.10".into() },
            Peer::Ping { sent_us: 123_456 },
            Peer::Pong { sent_us: 123_456 },
            Peer::Data { datagram: vec![7; 1028] },
            Peer::Data { datagram: vec![] },
            Peer::Bye,
            Peer::ListWant { page: 3 },
            Peer::List { page: 0, pages: 2, entries: vec![Offered { size: 300_000, checksum: 0xC9AE_0870, description: "Toadette".into(), source: None, moves: false }] },
            Peer::List {
                page: 1,
                pages: 2,
                entries: vec![Offered {
                    size: 1_400_000,
                    checksum: 0x1234_5678,
                    description: "Flood Expanded's levels".into(),
                    source: Some(Source { url: "https://mods.sm64coopdx.com/mods/flood-expanded.23/version/2212/download".into(), sha256: [0xD2; 32] }),
                    moves: true,
                }],
            },
            Peer::List { page: 0, pages: 1, entries: vec![] },
            Peer::ChunkWant { pack: 4, chunk: 70_000 },
            Peer::Chunk { pack: 4, chunk: 70_000, data: vec![9; CHUNK] },
            Peer::Chunk { pack: 0, chunk: 0, data: vec![1; 17] },
            Peer::Fetching(Fetch::Deciding),
            Peer::Fetching(Fetch::Downloading { got: 40_960, all: 1_300_000 }),
            Peer::Fetching(Fetch::Loading),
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

    /// A page of the list, its entries' texts and sources as long as they may be, in a packet the path takes.
    #[test]
    fn a_full_page_of_packs_fits_a_datagram() {
        let full = Offered {
            size: u32::MAX,
            checksum: u32::MAX,
            description: "d".repeat(MAX_DESCRIPTION),
            source: Some(Source { url: "u".repeat(MAX_SOURCE), sha256: [0xFF; 32] }),
            moves: true,
        };
        let packet = encode(u64::MAX, &Peer::List { page: 0, pages: 1, entries: vec![full; LIST_PAGE] });
        assert!(packet.len() <= MAX_DATAGRAM, "{} bytes", packet.len());
    }

    #[test]
    fn long_names_are_cut_at_a_character_boundary() {
        let name = "é".repeat(MAX_NAME); // 2 bytes each
        match decode(&encode(0, &Peer::Hello { heard: false, name, release: String::new() })) {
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
