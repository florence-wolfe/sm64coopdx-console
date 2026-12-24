//! The console link on a SummerCart64: the cartridge's USB serial protocol (SummerCart64 docs
//! 03_usb_interface.md). The ROM's side is n64/src/link_sc64.c.
//!
//! From the console, its datagrams come framed (link.rs's frame) in DATA packets of type 'N'. To it, the app
//! writes them in the cartridge's memory (INBOX_AT), where the console looks once a frame: the cartridge's own
//! way, packets the console asks for (USB_WRITE), took it a dozen commands a frame, 4-5 ms of its game's time.
//! What the console hasn't read by the time the ring has come round again is lost, as UDP's datagrams can be, and
//! coopdx's network sends again what must arrive. The console's IS-Viewer text (its log) comes as IS_VIEWER_64 packets.
//!
//! The cartridge is reached through its serial port, except on a Mac, where the app talks to its USB chip
//! itself (ftdi.rs).

use crate::link::{Datagram, Link, LinkError, frame, unframe};
use serialport::{SerialPort, SerialPortType};
use std::collections::VecDeque;
use std::io::Write;
use std::time::{Duration, Instant};

pub const VID: u16 = 0x0403;
pub const PID: u16 = 0x6014;
const USB_TYPE: u8 = b'N';
/// Where the datagrams to the console go in the cartridge's memory, from the ROM's base (n64/src/link_sc64.c's INBOX):
/// past the packs, where it would keep a 64DD's IPL. First INBOX_MAGIC and how many bytes have ever been written to the
/// ring, then the ring. Each datagram, framed (link.rs's frame), takes whole 8 bytes, its length never 0, and each
/// writing whole 16s, a line of the console's cache: what fills them is zeros.
const INBOX_AT: u32 = 0x03BC_0000;
const INBOX_MAGIC: [u8; 4] = *b"INBX";
const INBOX_RING: u32 = INBOX_AT + 0x40;
const INBOX_SIZE: u32 = 0x2_0000;
/// Config option ROM_WRITE_ENABLE: lets the console write the cartridge's memory, which its IS-Viewer
/// log needs (the cartridge reads the text from there; sc64deployer turns both on together).
const CONFIG_ROM_WRITE_ENABLE: u32 = 1;
/// Config option ISV_ADDRESS: where the console's IS-Viewer buffer is, from the ROM's base (0: off).
const CONFIG_ISV_ADDRESS: u32 = 4;
const ISV_OFFSET: u32 = 0x03FF_0000;
/// Where character packs go in the cartridge's memory, from the ROM's base (n64/src/characters.h's
/// N64_PACKS_DELIVERED): past any ROM of the game's. The room for them is up to the datagrams' (INBOX_AT; the
/// saves and the log's buffer are after it).
const PACKS_AT: u32 = 0x0200_0000;
pub const PACKS_ROOM: usize = (INBOX_AT - PACKS_AT) as usize;
/// The bytes one command writes there or reads back.
const PACKS_CHUNK: usize = 0x1_0000;
const RESET_TIMEOUT: Duration = Duration::from_secs(1);
const RESPONSE_TIMEOUT: Duration = Duration::from_secs(2);
/// The port's timeout, which serialport uses for writes (reads only take what has arrived). Windows
/// returns a write that times out as having written nothing.
const WRITE_TIMEOUT: Duration = Duration::from_millis(100);
/// How long a packet may take to go out before the console counts as lost: a USB hiccup is a stutter.
pub const WRITE_GIVE_UP: Duration = Duration::from_secs(1);

/// The most one write gives the port. serialport's write waits until the port is writable, which on a
/// Mac is some room, not room for all of it, and then waits for the port to take all it was given.
const WRITE_CHUNK: usize = 64;

/// Writes all of `data`, a chunk at a time, retrying writes that take nothing or time out (a Windows player
/// lost the console to "failed to write whole buffer" when the port's 1 ms timeout was also the write's)
/// until `give_up` has passed. While the port takes nothing, `stalled` reads what the cartridge is
/// sending: it takes nothing more from the computer until its own data is read.
fn write_fully<P: Write + ?Sized>(port: &mut P, data: &[u8], give_up: Duration, mut stalled: impl FnMut(&mut P)) -> std::io::Result<()> {
    let start = Instant::now();
    let mut done = 0;
    while done < data.len() {
        match port.write(&data[done..data.len().min(done + WRITE_CHUNK)]) {
            Ok(0) => stalled(port),
            Ok(n) => done += n,
            Err(e) if matches!(e.kind(), std::io::ErrorKind::TimedOut | std::io::ErrorKind::Interrupted | std::io::ErrorKind::WouldBlock) => stalled(port),
            Err(e) => return Err(e),
        }
        if done < data.len() && start.elapsed() > give_up {
            return Err(std::io::Error::new(std::io::ErrorKind::TimedOut, format!("wrote {done} of {} bytes", data.len())));
        }
    }
    Ok(())
}
/// Tries at resetting the link and identifying the cartridge: the first sometimes gets no answer (the
/// first console-to-Ares game), and the next does.
const OPEN_ATTEMPTS: u32 = 3;
/// How long the cartridge is looked for again when its port goes away (macOS has dropped its USB for a
/// moment, the console playing on) before the console counts as lost.
const RECONNECT_GIVE_UP: Duration = Duration::from_secs(10);

/// A packet from the cartridge.
#[derive(Debug, PartialEq)]
enum Packet {
    /// The response to a command (`CMP`, `RSP` in the docs), or its error (`ERR`).
    Response { id: u8, error: bool, data: Vec<u8> },
    /// Something the console or the cartridge sent on its own (`PKT`).
    Async { id: u8, data: Vec<u8> },
}

/// Takes the complete packets off the front of `buffer`.
fn parse_packets(buffer: &mut Vec<u8>) -> Result<Vec<Packet>, String> {
    let mut packets = vec![];
    let mut at = 0;
    while buffer.len() - at >= 8 {
        let length = u32::from_be_bytes(buffer[at + 4..at + 8].try_into().unwrap()) as usize;
        if buffer.len() - at < 8 + length {
            break;
        }
        let id = buffer[at + 3];
        let data = buffer[at + 8..at + 8 + length].to_vec();
        packets.push(match &buffer[at..at + 3] {
            b"CMP" | b"RSP" => Packet::Response { id, error: false, data },
            b"ERR" => Packet::Response { id, error: true, data },
            b"PKT" => Packet::Async { id, data },
            token => return Err(format!("unexpected packet {token:?} from the SummerCart64")),
        });
        at += 8 + length;
    }
    buffer.drain(..at);
    Ok(packets)
}

/// The cartridge's ports, likeliest first. A Mac can list one cartridge more than once: with FTDI's
/// driver installed beside Apple's, the port named after the cartridge's serial number answers, while
/// Apple's (usbserial-N) didn't (sc64deployer got "invalid data" there too). So call-out ports (cu,
/// which don't wait for a carrier) named after the cartridge come first.
fn rank_ports(mut ports: Vec<String>) -> Vec<String> {
    ports.sort_by_key(|name| (!name.contains("/cu."), !name.contains("SC64")));
    ports
}

/// The SummerCart64's serial ports, by its USB ids and name, likeliest first.
fn find() -> Result<Vec<String>, String> {
    let ports = serialport::available_ports().map_err(|e| format!("Can't list serial ports: {e}"))?;
    let found: Vec<String> = ports
        .into_iter()
        .filter(|p| match &p.port_type {
            SerialPortType::UsbPort(usb) => {
                usb.vid == VID
                    && usb.pid == PID
                    && (usb.product.as_deref() == Some("SC64") || usb.serial_number.as_deref().is_some_and(|s| s.starts_with("SC64")))
            }
            _ => false,
        })
        .map(|p| p.port_name)
        .collect();
    if found.is_empty() {
        return Err("No SummerCart64 found: is it plugged in, with the console on?".into());
    }
    Ok(rank_ports(found))
}

/// Every USB serial port, likeliest first, for choosing the cartridge's by hand (Settings, --sc64-port)
/// when the automatic choice gets it wrong.
pub fn usb_ports() -> Vec<String> {
    let ports = serialport::available_ports().unwrap_or_default();
    rank_ports(ports.into_iter().filter(|p| matches!(p.port_type, SerialPortType::UsbPort(_))).map(|p| p.port_name).collect())
}

/// Adds what has arrived on the port to `incoming`, without waiting.
fn read_waiting(port: &mut dyn SerialPort, incoming: &mut Vec<u8>) -> Result<(), String> {
    let waiting = port.bytes_to_read().map_err(io)? as usize;
    if waiting > 0 {
        let mut buf = vec![0u8; waiting];
        match port.read(&mut buf) {
            Ok(n) => incoming.extend_from_slice(&buf[..n]),
            Err(e) if e.kind() == std::io::ErrorKind::TimedOut => {}
            Err(e) => return Err(io(e)),
        }
    }
    Ok(())
}

/// The cartridge's port, as `Sc64` uses one.
pub trait Port {
    /// Writes all of `data`, adding what the cartridge sends meanwhile to `incoming`: it takes nothing
    /// more from the computer until its own data is read.
    fn write_reading(&mut self, data: &[u8], incoming: &mut Vec<u8>) -> Result<(), String>;
    /// Adds what has arrived to `incoming`, without waiting.
    fn read_waiting(&mut self, incoming: &mut Vec<u8>) -> Result<(), String>;
    fn set_dtr(&mut self, level: bool) -> Result<(), String>;
    fn dsr(&mut self) -> Result<bool, String>;
    /// Drops what's waiting, both ways.
    fn clear(&mut self) -> Result<(), String>;
}

/// The name of the group `gid` in /etc/group's text.
#[cfg(any(target_os = "linux", test))]
fn group_name(groups: &str, gid: u32) -> Option<&str> {
    groups.lines().find_map(|line| {
        let mut fields = line.split(':');
        let name = fields.next()?;
        (fields.nth(1)?.parse() == Ok(gid)).then_some(name)
    })
}

/// What to do about a port that can't be opened, where that is known. On Linux a serial port is its
/// group's to open (dialout, or uucp on SteamOS and Arch), which a user isn't in to begin with.
#[cfg(target_os = "linux")]
fn open_hint(name: &str, error: &serialport::Error) -> String {
    use std::os::unix::fs::MetadataExt;
    if error.kind != serialport::ErrorKind::Io(std::io::ErrorKind::PermissionDenied) {
        return String::new();
    }
    let groups = std::fs::read_to_string("/etc/group").unwrap_or_default();
    match std::fs::metadata(name).ok().and_then(|port| group_name(&groups, port.gid())) {
        Some(group) => format!(" (serial ports are the group {group}'s: run `sudo usermod -aG {group} $USER` in a terminal, then log out and in again)"),
        None => String::new(),
    }
}

#[cfg(not(target_os = "linux"))]
fn open_hint(_name: &str, _error: &serialport::Error) -> String {
    String::new()
}

/// A serial port.
struct Serial(Box<dyn SerialPort>);

impl Serial {
    fn open(name: &str) -> Result<Serial, String> {
        match serialport::new(name, 115_200).timeout(WRITE_TIMEOUT).open() {
            Ok(port) => Ok(Serial(port)),
            Err(e) => Err(format!("Can't open {name}: {e}{}", open_hint(name, &e))),
        }
    }
}

impl Port for Serial {
    fn write_reading(&mut self, data: &[u8], incoming: &mut Vec<u8>) -> Result<(), String> {
        // no flush: it waits for the cartridge to take everything, as a whole write would
        write_fully(&mut *self.0, data, WRITE_GIVE_UP, |port| {
            let _ = read_waiting(port, incoming);
        })
        .map_err(io)
    }

    fn read_waiting(&mut self, incoming: &mut Vec<u8>) -> Result<(), String> {
        read_waiting(&mut *self.0, incoming)
    }

    fn set_dtr(&mut self, level: bool) -> Result<(), String> {
        self.0.write_data_terminal_ready(level).map_err(io)
    }

    fn dsr(&mut self) -> Result<bool, String> {
        self.0.read_data_set_ready().map_err(io)
    }

    fn clear(&mut self) -> Result<(), String> {
        self.0.clear(serialport::ClearBuffer::All).map_err(io)
    }
}

/// What's still waiting to go out is dropped: closing the port waits for it to, and the cartridge takes
/// nothing more once no one reads what it sends (a closed game's console still logging), so the port
/// would stay busy until it's unplugged.
impl Drop for Serial {
    fn drop(&mut self) {
        let _ = self.0.clear(serialport::ClearBuffer::Output);
    }
}

/// No port: what `Sc64` has before one is opened, and while a lost one is opened again.
struct Closed;

impl Port for Closed {
    fn write_reading(&mut self, _: &[u8], _: &mut Vec<u8>) -> Result<(), String> {
        Err(io("no port is open"))
    }
    fn read_waiting(&mut self, _: &mut Vec<u8>) -> Result<(), String> {
        Err(io("no port is open"))
    }
    fn set_dtr(&mut self, _: bool) -> Result<(), String> {
        Err(io("no port is open"))
    }
    fn dsr(&mut self) -> Result<bool, String> {
        Err(io("no port is open"))
    }
    fn clear(&mut self) -> Result<(), String> {
        Err(io("no port is open"))
    }
}

pub struct Sc64 {
    port: Box<dyn Port>,
    /// The port asked for (Settings, --sc64-port), if one was.
    chosen: Option<String>,
    incoming: Vec<u8>,
    to_console: VecDeque<Datagram>,
    /// The bytes ever written to the console's ring (INBOX_AT).
    written: u32,
    /// The console's log, a line at a time: written here and, for its network lines ("coopdx:"),
    /// returned by `console_lines`.
    isv: Option<Box<dyn Write + Send>>,
    isv_partial: Vec<u8>,
    net_lines: Vec<String>,
    round_trips: u32,
    round_trip_total: Duration,
    last_round_trip: Duration,
}

pub fn io(e: impl std::fmt::Display) -> String {
    format!("SummerCart64: {e}")
}

impl Sc64 {
    /// Opens the cartridge's port (`port`; or, on a Mac, its USB chip itself; or the first of its ports
    /// that answers), resets the USB link, and turns IS-Viewer forwarding (with the ROM write it needs) on
    /// if there's a log for it, off if not.
    pub fn open(port: Option<&str>, isv: Option<Box<dyn Write + Send>>) -> Result<Sc64, String> {
        let mut sc64 = Sc64::new(port, isv);
        sc64.connect()?;
        Ok(sc64)
    }

    fn new(port: Option<&str>, isv: Option<Box<dyn Write + Send>>) -> Sc64 {
        Sc64 {
            port: Box::new(Closed),
            chosen: port.map(str::to_string),
            incoming: vec![],
            to_console: VecDeque::new(),
            written: 0,
            isv,
            isv_partial: vec![],
            net_lines: vec![],
            round_trips: 0,
            round_trip_total: Duration::ZERO,
            last_round_trip: Duration::ZERO,
        }
    }

    /// Opens the port and starts the link on it.
    fn connect(&mut self) -> Result<(), String> {
        if let Some(name) = self.chosen.clone() {
            let started = Serial::open(&name).and_then(|port| self.start(Box::new(port), &name));
            return started.map_err(|e| format!("{e}. Check the SummerCart64 port in Settings."));
        }
        // A Mac's serial ports stop passing on what the cartridge sends (ftdi.rs).
        #[cfg(target_os = "macos")]
        match crate::ftdi::open().and_then(|usb| usb.map(|usb| self.start(Box::new(usb), "USB")).transpose()) {
            Ok(Some(())) => return Ok(()),
            Ok(None) => {}
            Err(e) => eprintln!("{e}: trying the SummerCart64's serial port, which a Mac can stop reading"),
        }
        let ports = find()?;
        let mut last_error = String::new();
        for name in &ports {
            match Serial::open(name).and_then(|port| self.start(Box::new(port), name)) {
                Ok(()) => return Ok(()),
                Err(e) => last_error = e,
            }
        }
        if ports.len() > 1 {
            last_error += &format!(" (no answer on {}: choose the SummerCart64 port in Settings)", ports.join(", "));
        }
        Err(last_error)
    }

    /// Starts the link on the open `port` (`name`), which is closed again if it can't be.
    fn start(&mut self, port: Box<dyn Port>, name: &str) -> Result<(), String> {
        self.port = port;
        match self.set_up() {
            Ok(()) => {
                eprintln!("SummerCart64 open on {name}");
                Ok(())
            }
            Err(e) => {
                self.port = Box::new(Closed);
                Err(format!("{name}: {e}"))
            }
        }
    }

    /// Resets the link, checks that a SummerCart64 answers, and sets the IS-Viewer forwarding and the console's ring.
    fn set_up(&mut self) -> Result<(), String> {
        let mut attempt = 1;
        let id = loop {
            let answer = self.reset().and_then(|()| self.command(b'v', 0, 0, &[]));
            match answer {
                Ok(id) => break id,
                Err(_) if attempt < OPEN_ATTEMPTS => attempt += 1,
                Err(e) => return Err(e),
            }
        };
        if id != b"SCv2" {
            return Err(format!("it answers as {id:?}, not a SummerCart64 v2"));
        }
        let logging = self.isv.is_some();
        self.command(b'C', CONFIG_ROM_WRITE_ENABLE, u32::from(logging), &[])?;
        self.command(b'C', CONFIG_ISV_ADDRESS, if logging { ISV_OFFSET } else { 0 }, &[])?;
        // the ring goes on where an app before this one left it, as the console reads on; its first since the cartridge
        // was switched on starts it
        let head = self.command(b'm', INBOX_AT, 8, &[])?;
        self.written = if head[..4] == INBOX_MAGIC { u32::from_be_bytes(head[4..8].try_into().unwrap()) } else { 0 };
        self.write_head()
    }

    /// Resets the serial link (it can be out of step after an aborted transfer): DTR high until the
    /// cartridge raises DSR, clear the buffers, then DTR low until it drops DSR.
    fn reset(&mut self) -> Result<(), String> {
        for level in [true, false] {
            self.port.set_dtr(level)?;
            let start = Instant::now();
            while self.port.dsr()? != level {
                if start.elapsed() > RESET_TIMEOUT {
                    return Err("The SummerCart64 didn't answer the reset".into());
                }
                std::thread::sleep(Duration::from_millis(1));
            }
            if level {
                self.port.clear()?;
                self.incoming.clear();
            }
        }
        Ok(())
    }

    fn write_command(&mut self, id: u8, arg0: u32, arg1: u32, data: &[u8]) -> Result<(), String> {
        let mut packet = Vec::with_capacity(12 + data.len());
        packet.extend_from_slice(b"CMD");
        packet.push(id);
        packet.extend_from_slice(&arg0.to_be_bytes());
        packet.extend_from_slice(&arg1.to_be_bytes());
        packet.extend_from_slice(data);
        self.port.write_reading(&packet, &mut self.incoming)
    }

    /// Runs a command and waits for its response. Only used before the console's game is in a room (while
    /// opening, and to put packs): console datagrams that come in meanwhile are dropped, which is fine
    /// then, as the console repeats its hello.
    fn command(&mut self, id: u8, arg0: u32, arg1: u32, data: &[u8]) -> Result<Vec<u8>, String> {
        self.write_command(id, arg0, arg1, data)?;
        let start = Instant::now();
        loop {
            for packet in self.read_packets()? {
                match packet {
                    Packet::Response { id: r, error, data } if r == id => {
                        if error {
                            return Err(format!("SummerCart64 command {:?} failed", char::from(id)));
                        }
                        return Ok(data);
                    }
                    Packet::Response { .. } => {}
                    Packet::Async { id, data } => {
                        self.handle_async(id, &data);
                    }
                }
            }
            if start.elapsed() > RESPONSE_TIMEOUT {
                return Err(format!("The SummerCart64 didn't answer command {:?}", char::from(id)));
            }
            std::thread::sleep(Duration::from_millis(1)); // reads don't wait
        }
    }

    /// What has arrived, without waiting: the port's timeout is for writes, and the game's loop does the
    /// waiting (on the network).
    fn read_packets(&mut self) -> Result<Vec<Packet>, String> {
        self.port.read_waiting(&mut self.incoming)?;
        parse_packets(&mut self.incoming)
    }

    /// An asynchronous packet; returns the console's datagrams in it.
    fn handle_async(&mut self, id: u8, data: &[u8]) -> Vec<Datagram> {
        match id {
            b'U' if data.len() >= 4 && data[0] == USB_TYPE => {
                let mut payload = data[4..].to_vec();
                unframe(&mut payload)
            }
            b'I' => {
                self.isv_text(data);
                vec![]
            }
            _ => vec![],
        }
    }

    fn isv_text(&mut self, text: &[u8]) {
        // The console pads its messages to whole words with NULs (src/isviewer.c).
        let text: Vec<u8> = text.iter().copied().filter(|&b| b != 0).collect();
        if let Some(log) = &mut self.isv {
            let _ = log.write_all(&text);
        }
        self.isv_partial.extend_from_slice(&text);
        while let Some(end) = self.isv_partial.iter().position(|&b| b == b'\n') {
            let line: Vec<u8> = self.isv_partial.drain(..=end).collect();
            let line = String::from_utf8_lossy(&line).trim_end().to_string();
            if line.starts_with("coopdx:") {
                self.net_lines.push(line);
            }
        }
    }

    /// Opens the cartridge's port again after it failed with `error`. Meanwhile the console's game goes on,
    /// and what it sent or was sent is lost, as UDP's can be: coopdx sends again what must arrive.
    fn reconnect(&mut self, error: String) -> Result<(), String> {
        eprintln!("{error}: opening the SummerCart64 again");
        self.port = Box::new(Closed); // first: a port the app still has open can't be opened again
        let start = Instant::now();
        while start.elapsed() < RECONNECT_GIVE_UP {
            std::thread::sleep(Duration::from_millis(200));
            if self.connect().is_ok() {
                return Ok(());
            }
        }
        Err(error)
    }

    /// The datagrams waiting, to the console's ring, and then how far it's written: the cartridge does one command
    /// after the other.
    fn send_waiting(&mut self) -> Result<(), String> {
        let mut data = vec![];
        for (peer, datagram) in self.to_console.drain(..).filter(|(_, d)| !d.is_empty()) {
            data.extend(frame([(peer, datagram)]));
            data.resize(data.len().next_multiple_of(8), 0);
        }
        if data.is_empty() {
            return Ok(());
        }
        data.resize(data.len().next_multiple_of(16), 0);
        let mut rest = &data[..];
        while !rest.is_empty() {
            let at = self.written % INBOX_SIZE; // to the ring's end, then from its start
            let (part, after) = rest.split_at(rest.len().min((INBOX_SIZE - at) as usize));
            self.write_command(b'M', INBOX_RING + at, part.len() as u32, part)?;
            self.written = self.written.wrapping_add(part.len() as u32);
            rest = after;
        }
        self.write_head()
    }

    fn write_head(&mut self) -> Result<(), String> {
        let head = [INBOX_MAGIC, self.written.to_be_bytes()].concat();
        self.write_command(b'M', INBOX_AT, head.len() as u32, &head)
    }
}

impl Link for Sc64 {
    fn send(&mut self, peer: u8, datagram: Vec<u8>) {
        self.to_console.push_back((peer, datagram));
    }

    fn exchange(&mut self) -> Result<Vec<Datagram>, LinkError> {
        let start = Instant::now();
        let packets = match self.send_waiting().and_then(|()| self.read_packets()) {
            Ok(packets) => packets,
            Err(e) => {
                self.reconnect(e).map_err(LinkError::Lost)?;
                vec![]
            }
        };
        let mut datagrams = vec![];
        for packet in packets {
            if let Packet::Async { id, data } = packet {
                datagrams.extend(self.handle_async(id, &data));
            }
        }
        self.last_round_trip = start.elapsed();
        self.round_trips += 1;
        self.round_trip_total += self.last_round_trip;
        Ok(datagrams)
    }

    fn average_round_trip(&self) -> Duration {
        self.round_trip_total / self.round_trips.max(1)
    }

    fn console_lines(&mut self) -> Vec<String> {
        std::mem::take(&mut self.net_lines)
    }

    /// The cartridge's memory takes the computer's writes while a game runs, and the game goes on as it
    /// was (the test memory_past_the_rom_takes_writes). It isn't the SD card's ROM that's written: the
    /// packs are gone when the console is switched off.
    fn put_packs(&mut self, packs: &[u8]) -> Result<(), String> {
        if packs.len() > PACKS_ROOM {
            let megabytes = |bytes: usize| bytes as f64 / f64::from(1 << 20);
            return Err(format!("The packs are {:.1} MB: the SummerCart64 has room for {:.1} MB.", megabytes(packs.len()), megabytes(PACKS_ROOM)));
        }
        for (i, chunk) in packs.chunks(PACKS_CHUNK).enumerate() {
            let at = PACKS_AT + (i * PACKS_CHUNK) as u32;
            self.command(b'M', at, chunk.len() as u32, chunk)?;
            if self.command(b'm', at, chunk.len() as u32, &[])? != chunk {
                return Err("The SummerCart64's memory doesn't read back as the packs written to it.".into());
            }
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A port that takes nothing for its first `stalls` writes (as Windows reports a write that timed
    /// out: Ok(0)), then a few bytes at a time.
    struct Stalling {
        stalls: u32,
        got: Vec<u8>,
    }

    impl Write for Stalling {
        fn write(&mut self, data: &[u8]) -> std::io::Result<usize> {
            if self.stalls > 0 {
                self.stalls -= 1;
                return Ok(0);
            }
            let n = data.len().min(5);
            self.got.extend_from_slice(&data[..n]);
            Ok(n)
        }
        fn flush(&mut self) -> std::io::Result<()> {
            Ok(())
        }
    }

    #[test]
    fn writes_survive_a_port_that_stalls() {
        // A Windows player lost the console to "failed to write whole buffer": a write timing out.
        let mut port = Stalling { stalls: 3, got: vec![] };
        let data: Vec<u8> = (0..44).collect();
        write_fully(&mut port, &data, Duration::from_secs(1), |_| {}).unwrap();
        assert_eq!(port.got, data);
        // A port that never takes anything is an error once the time is up.
        let mut stuck = Stalling { stalls: u32::MAX, got: vec![] };
        assert!(write_fully(&mut stuck, &data, Duration::from_millis(20), |_| {}).is_err());
    }

    /// The cartridge sending too: after each write it has something for the computer, and takes nothing
    /// more (its port times out) until the computer reads it, as its own sending waits for that; and a
    /// write of more than the port has room for would wait for good (a blocking write).
    struct Jammed {
        room: usize,
        unread: bool,
        got: Vec<u8>,
    }

    impl Write for Jammed {
        fn write(&mut self, data: &[u8]) -> std::io::Result<usize> {
            if self.unread {
                return Err(std::io::ErrorKind::TimedOut.into());
            }
            assert!(data.len() <= self.room, "a write of {} bytes, with room for {}, would wait for good", data.len(), self.room);
            self.got.extend_from_slice(data);
            self.unread = true;
            Ok(data.len())
        }
        fn flush(&mut self) -> std::io::Result<()> {
            Ok(())
        }
    }

    #[test]
    fn writes_read_what_the_cartridge_sends_meanwhile() {
        // A console hosting two Ares players lost them: the app's write of a packet waited for the
        // cartridge to take it, and the cartridge for the app to read what it was sending.
        let mut port = Jammed { room: WRITE_CHUNK, unread: false, got: vec![] };
        let data: Vec<u8> = (0..3000).map(|i| i as u8).collect();
        write_fully(&mut port, &data, Duration::from_secs(1), |p| p.unread = false).unwrap();
        assert_eq!(port.got, data);
    }

    #[test]
    fn a_port_s_group_is_found_by_its_number() {
        let groups = "root:x:0:\nuucp:x:986:\ndialout:x:20:deck,flo\n";
        assert_eq!(group_name(groups, 986), Some("uucp"));
        assert_eq!(group_name(groups, 20), Some("dialout"));
        assert_eq!(group_name(groups, 98), None);
    }

    #[test]
    fn the_port_named_after_the_cartridge_comes_first() {
        // A Mac with FTDI's driver beside Apple's lists one cartridge twice; only the port named after
        // its serial number answered (sc64deployer got "invalid data" from Apple's usbserial-2).
        let ports = ["/dev/tty.usbserial-SC64AB12", "/dev/cu.usbserial-2", "/dev/cu.usbserial-SC64AB12", "/dev/tty.usbserial-2"];
        let ranked = rank_ports(ports.iter().map(|p| p.to_string()).collect());
        assert_eq!(ranked, ["/dev/cu.usbserial-SC64AB12", "/dev/cu.usbserial-2", "/dev/tty.usbserial-SC64AB12", "/dev/tty.usbserial-2"]);
        // Elsewhere there is one port, with no such name.
        assert_eq!(rank_ports(vec!["COM3".into()]), ["COM3"]);
    }

    fn packet(token: &[u8; 3], id: u8, data: &[u8]) -> Vec<u8> {
        [&token[..], &[id], &(data.len() as u32).to_be_bytes(), data].concat()
    }

    #[test]
    fn packets_split_anywhere() {
        let stream = [packet(b"CMP", b'v', b"SCv2"), packet(b"PKT", b'I', b"sum 1\n"), packet(b"ERR", b'C', &[])].concat();
        // Fed a byte at a time, the same packets come out, each once complete.
        let mut buffer = vec![];
        let mut packets = vec![];
        for &b in &stream {
            buffer.push(b);
            packets.extend(parse_packets(&mut buffer).unwrap());
        }
        assert_eq!(packets, vec![
            Packet::Response { id: b'v', error: false, data: b"SCv2".to_vec() },
            Packet::Async { id: b'I', data: b"sum 1\n".to_vec() },
            Packet::Response { id: b'C', error: true, data: vec![] },
        ]);
        assert!(buffer.is_empty());
    }

    #[test]
    fn garbage_is_an_error() {
        let mut buffer = packet(b"XYZ", 0, &[]);
        assert!(parse_packets(&mut buffer).is_err());
    }

    /// A cartridge: its memory, which the commands M and m write and read, and its answers.
    struct Cartridge {
        memory: std::rc::Rc<std::cell::RefCell<Vec<u8>>>,
        ready: bool,
    }

    impl Port for Cartridge {
        fn write_reading(&mut self, data: &[u8], incoming: &mut Vec<u8>) -> Result<(), String> {
            let word = |at: usize| u32::from_be_bytes(data[at..at + 4].try_into().unwrap()) as usize;
            let (id, at, length) = (data[3], word(4), word(8));
            let mut memory = self.memory.borrow_mut();
            let answer = match id {
                b'v' => b"SCv2".to_vec(),
                b'm' => memory[at..at + length].to_vec(),
                b'M' => {
                    memory[at..at + length].copy_from_slice(&data[12..]);
                    vec![]
                }
                _ => vec![],
            };
            incoming.extend(packet(b"CMP", id, &answer));
            Ok(())
        }
        fn read_waiting(&mut self, _: &mut Vec<u8>) -> Result<(), String> {
            Ok(())
        }
        fn set_dtr(&mut self, level: bool) -> Result<(), String> {
            self.ready = level;
            Ok(())
        }
        fn dsr(&mut self) -> Result<bool, String> {
            Ok(self.ready)
        }
        fn clear(&mut self) -> Result<(), String> {
            Ok(())
        }
    }

    /// The console's reading of it (n64/src/link_sc64.c's fetch and link_recv), from the byte `read` on.
    fn console_reads(memory: &[u8], read: &mut u32) -> Vec<Datagram> {
        let inbox = INBOX_AT as usize;
        assert_eq!(memory[inbox..inbox + 4], INBOX_MAGIC);
        let written = u32::from_be_bytes(memory[inbox + 4..inbox + 8].try_into().unwrap());
        assert_eq!(written % 16, 0, "a DMA's whole lines");
        let byte = |at: u32| memory[(INBOX_RING + at % INBOX_SIZE) as usize];
        let mut datagrams = vec![];
        while *read != written {
            let length = u16::from_be_bytes([byte(*read), byte(read.wrapping_add(1))]);
            if length == 0 {
                *read = read.wrapping_add(8);
                continue;
            }
            datagrams.push((byte(read.wrapping_add(2)), (0..u32::from(length)).map(|i| byte(read.wrapping_add(3 + i))).collect()));
            *read = read.wrapping_add((3 + u32::from(length)).next_multiple_of(8));
        }
        datagrams
    }

    #[test]
    fn datagrams_go_to_the_console_through_the_cartridge_s_memory() {
        let memory = std::rc::Rc::new(std::cell::RefCell::new(vec![0xA5; 64 << 20]));
        let cartridge = || Box::new(Cartridge { memory: memory.clone(), ready: false });
        let mut sc64 = Sc64::new(None, None);
        sc64.start(cartridge(), "a test's").unwrap();
        // More than the ring holds, a few at a time, so they go round its end at every place.
        let mut read = 0;
        for round in 0..2000u32 {
            let sent: Vec<Datagram> = (0..round % 4).map(|i| (i as u8, vec![(round + i) as u8; 1 + (round * 37 + i * 211) as usize % 900])).collect();
            for (peer, datagram) in sent.clone() {
                sc64.send(peer, datagram);
            }
            assert!(sc64.exchange().is_ok_and(|got| got.is_empty()));
            assert_eq!(console_reads(&memory.borrow(), &mut read), sent, "round {round}");
        }
        assert!(read > 4 * INBOX_SIZE);
        // The app opening the cartridge again goes on where it was: the console reads on.
        sc64.start(cartridge(), "a test's").unwrap();
        sc64.send(7, vec![1, 2, 3]);
        assert!(sc64.exchange().is_ok());
        assert_eq!(console_reads(&memory.borrow(), &mut read), [(7, vec![1, 2, 3])]);
        // (the packs' room ends before it)
        assert!(PACKS_AT as usize + PACKS_ROOM <= INBOX_AT as usize);
    }

    /// With a real cartridge plugged in: bursts from it (memory reads, which it answers by itself, the
    /// console on or off) all arrive. Through a Mac's serial port (SC64_PORT=/dev/cu.usbserial-...) they
    /// stopped in one run of four (ftdi.rs). `cargo test --release -- --ignored bursts --nocapture`
    #[test]
    #[ignore]
    fn bursts_from_a_real_cartridge_arrive() {
        let port = std::env::var("SC64_PORT").ok();
        let mut sc64 = Sc64::open(port.as_deref(), None).unwrap();
        let start = Instant::now();
        let mut bursts = 0;
        while start.elapsed() < Duration::from_secs(30) {
            let data = sc64.command(b'm', 0, 4096, &[]).unwrap_or_else(|e| panic!("{e}: burst {bursts}, {:?} in", start.elapsed()));
            assert_eq!(data.len(), 4096);
            bursts += 1;
        }
        eprintln!("{bursts} bursts");
    }

    /// With a real cartridge plugged in: its ring as it is once it's been switched on, never written to, for the test of a game
    /// that starts before any app has (n64/tools/console_test.sh after it). `cargo test --release -- --ignored ring_never --nocapture`
    #[test]
    #[ignore]
    fn a_ring_never_begun() {
        let port = std::env::var("SC64_PORT").ok();
        let mut sc64 = Sc64::open(port.as_deref(), None).unwrap();
        sc64.command(b'M', INBOX_AT, 8, &[0; 8]).unwrap();
        assert_eq!(sc64.command(b'm', INBOX_AT, 8, &[]).unwrap(), [0; 8]);
    }

    /// With a real cartridge plugged in and a game running on the console: the computer writes the
    /// cartridge's memory past the ROM, where character packs would go, and reads the same back, for a
    /// minute of play. `cargo test --release -- --ignored memory_past --nocapture`
    #[test]
    #[ignore]
    fn memory_past_the_rom_takes_writes() {
        // Half way up the cartridge's 64 MiB (a USB command's addresses are from its base): no ROM of the
        // game's reaches it, and the saves and the log's buffer are at the top.
        const AT: u32 = 0x0200_0000;
        const CHUNK: u32 = 0x1_0000;
        let port = std::env::var("SC64_PORT").ok();
        let mut sc64 = Sc64::open(port.as_deref(), None).unwrap();
        let start = Instant::now();
        let (mut rounds, mut writing, mut reading) = (0u32, Duration::ZERO, Duration::ZERO);
        while start.elapsed() < Duration::from_secs(60) {
            let data: Vec<u8> = (0..CHUNK).map(|i| ((i ^ rounds).wrapping_mul(2654435761) >> 24) as u8).collect();
            let before = Instant::now();
            sc64.command(b'M', AT, CHUNK, &data).unwrap_or_else(|e| panic!("{e}: round {rounds}"));
            writing += before.elapsed();
            let before = Instant::now();
            let back = sc64.command(b'm', AT, CHUNK, &[]).unwrap_or_else(|e| panic!("{e}: round {rounds}"));
            reading += before.elapsed();
            assert!(back == data, "round {rounds}: the memory read back differs");
            rounds += 1;
        }
        let megabytes = f64::from(rounds) * f64::from(CHUNK) / 1e6;
        eprintln!("{megabytes:.0} MB written at {:.2} MB/s and read back at {:.2} MB/s", megabytes / writing.as_secs_f64(), megabytes / reading.as_secs_f64());
    }

    /// With a real cartridge plugged in and the game started from its SD card (the cartridge's menu): the
    /// card is the console's until it's switched off, as its save goes there, so the computer is refused
    /// it, and character packs can't be put on it during a game. (With the console off this fails, the
    /// computer having got the card.) `cargo test --release -- --ignored sd_card --nocapture`
    #[test]
    #[ignore]
    fn the_sd_card_is_the_consoles_during_a_game() {
        const SD_ERROR_LOCKED: u32 = 30;
        let port = std::env::var("SC64_PORT").ok();
        let mut sc64 = Sc64::open(port.as_deref(), None).unwrap();
        // SD_CARD_OP's init: 1, as the firmware has it (sw/controller/src/sd.h; the docs' table has init and
        // deinit the other way round).
        sc64.write_command(b'i', 0, 1, &[]).unwrap();
        let start = Instant::now();
        let (error, data) = loop {
            let answer = sc64.read_packets().unwrap().into_iter().find_map(|packet| match packet {
                Packet::Response { id: b'i', error, data } => Some((error, data)),
                _ => None,
            });
            if let Some(answer) = answer {
                break answer;
            }
            assert!(start.elapsed() < RESPONSE_TIMEOUT, "the SummerCart64 didn't answer");
            std::thread::sleep(Duration::from_millis(1));
        };
        if !error {
            sc64.command(b'i', 0, 0, &[]).unwrap(); // deinit: the card isn't left the computer's
        }
        assert!(error && data[..4] == SD_ERROR_LOCKED.to_be_bytes(), "the computer's init of the card: error {error}, {data:?}");
    }
}
