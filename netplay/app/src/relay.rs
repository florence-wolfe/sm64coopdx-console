//! The game, once the apps know each other's addresses (rooms.rs): a host's app with a connection to each
//! guest's, a guest's with one to the host's. Each connection opens a path through both routers (each
//! side sends hellos to every address the other might have until one answers), pings, and carries the
//! consoles' datagrams both ways, one in each packet, as they come: unreliable, as UDP is, since coopdx's
//! network sends again what must arrive. On the host's side, the console's datagrams go to the guest
//! whose peer number they carry, and a guest's come in with it (n64/src/link.h); on a guest's side, the
//! host is peer 0.
//!
//! A connection that goes quiet for LOST is reported; for GONE, it's dropped, and the console told
//! (LINK_PEER_GONE): on a host, that player leaves the game; on a guest, the game ends.

use crate::direct::{Met, Public};
use crate::link::{Link, LinkError, PEER_COMPUTER, PEER_GONE, PEER_MANY, role_message, room_message};
use crate::net::Net;
use crate::play::{Event, Player, Ui, log};
use crate::rooms::{FromLobby, ToLobby};
use sm64coopdx_online_proto::{Code, DecodeError, Peer, VERSION, decode, encode};
use std::collections::VecDeque;
use std::net::SocketAddrV4;
use std::sync::mpsc;
use std::time::{Duration, Instant};

/// A host's guests at most: eight players, the room server's rooms (its own limit is eight guests, each knock
/// counted, a declined one too). A console's game takes as many as its ROM's MAX_PLAYERS (include/types.h),
/// and the host's console turns away the rest (coopdx's "party full").
pub const MAX_GUESTS: usize = 7;
const HELLO_EVERY: Duration = Duration::from_millis(100);
const PING_EVERY: Duration = Duration::from_secs(1);
const STATUS_EVERY: Duration = Duration::from_secs(5);
/// Quiet this long while opening the path: give up on it.
const PUNCH: Duration = Duration::from_secs(60);
/// Quiet this long: the connection is lost, for now.
const LOST: Duration = Duration::from_secs(5);
/// Quiet this long: gone (coopdx's own timeouts are 15 seconds).
const GONE: Duration = Duration::from_secs(20);

/// A connection to another player's app.
struct Connection {
    /// Its console's peer number on this one: the guest's, on a host; 0, the host, on a guest.
    number: u8,
    session: u64,
    name: String,
    candidates: Vec<SocketAddrV4>,
    /// Where its packets come from: the latest.
    address: Option<SocketAddrV4>,
    heard_us: bool,
    opened: Instant,
    last_received: Instant,
    next_hello: Instant,
    next_ping: Instant,
    rtts: VecDeque<f64>,
    announced: bool,
    lost: bool,
}

impl Connection {
    fn new(number: u8, met: Met) -> Connection {
        let now = Instant::now();
        Connection {
            number,
            session: met.session,
            name: met.name,
            candidates: met.candidates,
            address: None,
            heard_us: false,
            opened: now,
            last_received: now,
            next_hello: now,
            next_ping: now,
            rtts: VecDeque::new(),
            announced: false,
            lost: false,
        }
    }

    fn connected(&self) -> bool {
        self.address.is_some() && self.heard_us
    }

    fn ping_ms(&self) -> Option<f64> {
        let n = self.rtts.len();
        (n > 0).then(|| self.rtts.iter().sum::<f64>() / n as f64 * 1000.0)
    }
}

/// This app's side of the game.
pub enum Side {
    /// Hosting: the lobby's thread's channels, and whether to accept every guest without asking (tests).
    Host { from_lobby: mpsc::Receiver<FromLobby>, to_lobby: mpsc::Sender<ToLobby>, accept_all: bool },
    /// A guest, connecting to the host, in the room with the code.
    Guest { host: Met, code: Code },
}

/// Relays until the game ends. Ok says how it ended normally (left, or the host left), Err why it
/// couldn't go on.
pub fn run(console: &mut dyn Link, net: &mut Net, public: &mut Public, side: Side, name: &str, ui: &mut dyn Ui) -> Result<String, String> {
    let clock = Instant::now();
    let mut connections: Vec<Connection> = vec![];
    // Peer numbers aren't used again in a game, so the console can't take a new guest for an old one.
    let mut next_number: u8 = 1;
    let mut asking: Option<Met> = None;
    let mut next_status = Instant::now() + STATUS_EVERY;
    let host = matches!(side, Side::Host { .. });
    if let Side::Guest { host, .. } = &side {
        connections.push(Connection::new(0, host.clone()));
        log(ui, format!("Connecting to {}...", host.name));
    }

    let bye = |net: &mut Net, connections: &[Connection]| {
        for c in connections.iter().filter(|c| c.address.is_some()) {
            for _ in 0..3 {
                net.send_now(&encode(c.session, &Peer::Bye), c.address.unwrap());
            }
        }
    };
    let players = |connections: &[Connection]| -> Vec<Player> {
        connections
            .iter()
            .map(|c| Player { name: c.name.clone(), connected: c.connected(), lost: c.lost, ping_ms: c.ping_ms() })
            .collect()
    };

    loop {
        if ui.stopped() {
            bye(net, &connections);
            // the console's game with the others is over: a guest's goes back to a game of its own, a
            // host's carries on alone
            for c in &connections {
                console.send(PEER_COMPUTER, vec![PEER_GONE, c.number]);
            }
            let _ = console.exchange();
            return Ok("Left the game.".into());
        }
        let now = Instant::now();
        let mut changed = false;

        // Host: guests asking to join, and the answers to them.
        if let Side::Host { from_lobby, to_lobby, accept_all } = &side {
            while let Ok(message) = from_lobby.try_recv() {
                match message {
                    FromLobby::Closed(why) => {
                        bye(net, &connections);
                        return Err(why);
                    }
                    FromLobby::Knock(guest) if connections.len() >= MAX_GUESTS => {
                        log(ui, format!("{} asked to join, but the game is full ({} players).", guest.name, MAX_GUESTS + 1));
                        let _ = to_lobby.send(ToLobby::Answer { join: guest.session, accept: false });
                    }
                    FromLobby::Knock(guest) if *accept_all => {
                        log(ui, format!("{} joins.", guest.name));
                        let _ = to_lobby.send(ToLobby::Answer { join: guest.session, accept: true });
                        connections.push(Connection::new(next_number, guest));
                        next_number = next_number.wrapping_add(1).min(PEER_COMPUTER - 1);
                        changed = true;
                    }
                    FromLobby::Knock(guest) => {
                        ui.ask(&guest.name);
                        asking = Some(guest);
                    }
                }
            }
            if asking.is_some()
                && let Some(accept) = ui.answer()
            {
                let guest = asking.take().unwrap();
                let _ = to_lobby.send(ToLobby::Answer { join: guest.session, accept });
                if accept && connections.len() < MAX_GUESTS {
                    connections.push(Connection::new(next_number, guest));
                    next_number = next_number.wrapping_add(1).min(PEER_COMPUTER - 1);
                    changed = true;
                } else {
                    log(ui, format!("Declined {}.", guest.name));
                }
            }
        }

        // Opening paths: hellos to every address each connection's app might have until it answers.
        for c in connections.iter_mut().filter(|c| !c.connected() && now >= c.next_hello) {
            let hello = encode(c.session, &Peer::Hello { heard: c.address.is_some(), name: name.to_string() });
            let targets = c.address.map_or(c.candidates.clone(), |a| vec![a]);
            for to in targets {
                net.send_to(hello.clone(), to);
            }
            c.next_hello = now + HELLO_EVERY;
        }
        let before = connections.len();
        connections.retain(|c| {
            let given_up = !c.connected() && now - c.opened > PUNCH && now - c.last_received > PUNCH;
            if given_up {
                log(ui, format!("Couldn't reach {}: a router may be blocking it (try Tailscale).", c.name));
            }
            !given_up
        });
        if !host && connections.is_empty() {
            return Err("Couldn't reach the host.".into());
        }
        changed |= connections.len() != before;

        // The console: its datagrams to the connections they're for.
        let datagrams = match console.exchange() {
            Ok(datagrams) => datagrams,
            Err(LinkError::Reset(e)) => {
                bye(net, &connections);
                return Err(format!("{e}. Start the game again."));
            }
            Err(LinkError::Lost(e)) => {
                bye(net, &connections);
                return Err(format!("Lost the console ({e})."));
            }
        };
        for (peer, datagram) in datagrams {
            if peer == PEER_COMPUTER {
                continue; // its hellos
            }
            if peer == PEER_MANY {
                // the host's console's for several guests: each gets its copy
                for (number, datagram) in many(&datagram) {
                    if let Some(c) = connections.iter().find(|c| c.number == number && c.connected()) {
                        net.send_to(encode(c.session, &Peer::Data { datagram: datagram.to_vec() }), c.address.unwrap());
                    }
                }
                continue;
            }
            if let Some(c) = connections.iter().find(|c| c.number == peer && c.connected()) {
                net.send_to(encode(c.session, &Peer::Data { datagram }), c.address.unwrap());
            }
        }
        for line in console.console_lines() {
            log(ui, line);
        }

        // Pings, for the status, which also keep each path open.
        for c in connections.iter_mut().filter(|c| c.connected() && now >= c.next_ping) {
            net.send_to(encode(c.session, &Peer::Ping { sent_us: clock.elapsed().as_micros() as u64 }), c.address.unwrap());
            c.next_ping = now + PING_EVERY;
        }

        let wait = if connections.iter().any(|c| c.connected()) { Duration::from_millis(1) } else { Duration::from_millis(20) };
        let received = net.receive(wait);
        let (received, moved) = public.keep(net, received, ui);
        if moved.is_some() {
            log(ui, "Your public address changed. If the others can't reach you, start again.");
        }
        for (data, from) in received {
            let (session, message) = match decode(&data) {
                Ok(decoded) => decoded,
                Err(DecodeError::Version(v)) if connections.iter().any(|c| c.candidates.contains(&from) || c.address == Some(from)) => {
                    bye(net, &connections);
                    return Err(format!("Another player's app speaks protocol version {v}, this one {VERSION}: update both."));
                }
                Err(_) => continue,
            };
            let Some(index) = connections.iter().position(|c| c.session == session) else { continue };
            let c = &mut connections[index];
            // Packets with the session count from any address, and replies go where the latest came
            // from: there can be two working paths (home network and public), and if each app kept the
            // first one it heard from, they could keep different ones and drop each other's packets.
            // Following the latest also follows a router that moves the mapping.
            c.address = Some(from);
            let now = Instant::now();
            if c.lost {
                c.lost = false;
                changed = true;
                log(ui, format!("{} is back after {:.0} s.", c.name, (now - c.last_received).as_secs_f64()));
            }
            c.last_received = now;
            match message {
                Peer::Hello { heard, name: their_name } => {
                    if !their_name.is_empty() {
                        c.name = their_name;
                    }
                    c.heard_us |= heard;
                    if !heard || c.connected() {
                        net.send_to(encode(c.session, &Peer::Hello { heard: true, name: name.to_string() }), from);
                    }
                }
                Peer::Ping { sent_us } => {
                    net.send_to(encode(c.session, &Peer::Pong { sent_us }), from);
                    c.heard_us = true;
                }
                Peer::Pong { sent_us } => {
                    let rtt = (clock.elapsed().as_micros() as u64).saturating_sub(sent_us) as f64 / 1e6;
                    c.rtts.push_back(rtt);
                    if c.rtts.len() > 5 {
                        c.rtts.pop_front();
                    }
                }
                Peer::Data { datagram } => {
                    c.heard_us = true;
                    console.send(c.number, datagram);
                }
                Peer::Bye => {
                    let c = connections.remove(index);
                    console.send(PEER_COMPUTER, vec![PEER_GONE, c.number]);
                    changed = true;
                    if !host {
                        return Ok(format!("{} ended the game.", c.name));
                    }
                    log(ui, format!("{} left.", c.name));
                    continue;
                }
            }
            if !c.announced && c.connected() {
                c.announced = true;
                changed = true;
                log(ui, format!("Connected to {} at {from}.", c.name));
                if let Side::Guest { code, .. } = &side {
                    // the guest's console joins the host's game now there's a way to it
                    console.send(PEER_COMPUTER, role_message(false, name));
                    console.send(PEER_COMPUTER, room_message(Some(*code)));
                    ui.report(Event::Playing(c.name.clone()));
                }
            }
        }

        // Connections gone quiet.
        let now = Instant::now();
        let mut i = 0;
        while i < connections.len() {
            let c = &mut connections[i];
            let quiet = now - c.last_received;
            if c.connected() && quiet > GONE {
                let c = connections.remove(i);
                console.send(PEER_COMPUTER, vec![PEER_GONE, c.number]);
                changed = true;
                if !host {
                    return Err(format!("Lost the connection to {}.", c.name));
                }
                log(ui, format!("Lost {}: they've left the game.", c.name));
                continue;
            }
            if c.connected() && quiet > LOST && !c.lost {
                c.lost = true;
                changed = true;
                log(ui, format!("Lost the connection to {}; waiting for up to {} seconds...", c.name, GONE.as_secs()));
            }
            i += 1;
        }

        if host && (changed || now >= next_status) {
            ui.report(Event::Players(players(&connections)));
        }
        if now >= next_status {
            next_status = now + STATUS_EVERY;
            if !host && let Some(c) = connections.first() {
                let ping = c.ping_ms().map_or("?".to_string(), |p| format!("{p:.0}"));
                ui.report(Event::Status(format!(
                    "ping {ping} ms, console link {:.0} ms",
                    console.average_round_trip().as_secs_f64() * 1000.0
                )));
            }
        }
    }
}

/// A PEER_MANY datagram's guests and the datagram each gets: its first byte how many, then each one's peer
/// number, then the datagram. Nothing for one too short for what it says.
fn many(data: &[u8]) -> Vec<(u8, &[u8])> {
    let Some((&count, rest)) = data.split_first() else { return Vec::new() };
    let count = count as usize;
    if rest.len() < count {
        return Vec::new();
    }
    let (numbers, datagram) = rest.split_at(count);
    numbers.iter().map(|&number| (number, datagram)).collect()
}

#[cfg(test)]
mod tests {
    use super::many;

    #[test]
    fn many_gives_each_guest_the_datagram() {
        assert_eq!(many(&[2, 3, 5, 0xAA, 0xBB]), vec![(3, &[0xAA, 0xBB][..]), (5, &[0xAA, 0xBB][..])]);
    }

    #[test]
    fn many_too_short_is_none() {
        assert!(many(&[]).is_empty());
        assert!(many(&[3, 1, 2]).is_empty());
    }
}
