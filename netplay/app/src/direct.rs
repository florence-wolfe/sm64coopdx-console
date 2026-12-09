//! Where an app can be reached: its public address, from public STUN servers, and its address on its
//! home network, which the room server passes to the other players' apps (rooms.rs); then the relay
//! opens the path through both routers (relay.rs).

use crate::net::Net;
use crate::play::{Ui, log};
use crate::stun;
use std::net::{Ipv4Addr, SocketAddr, SocketAddrV4, ToSocketAddrs, UdpSocket};
use std::time::{Duration, Instant};

/// Public STUN servers, asked at once.
const STUN_SERVERS: [&str; 2] = ["stun.l.google.com:19302", "stun.cloudflare.com:3478"];
const STUN_EVERY: Duration = Duration::from_millis(500);
const STUN_GIVE_UP: Duration = Duration::from_secs(3);
/// While waiting for the other player, ask again this often: a router forgets an idle public address
/// after a minute or so, and the other player couldn't reach it any more.
const REFRESH_EVERY: Duration = Duration::from_secs(20);

/// An app's addresses: public (0.0.0.0:0 if no STUN server answered) and on its home network.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Addresses {
    pub public: SocketAddrV4,
    pub lan: SocketAddrV4,
}

/// Another player's app, from the room server.
#[derive(Clone, Debug)]
pub struct Met {
    /// The same number on both sides: the guest's join id.
    pub session: u64,
    /// Their player's name.
    pub name: String,
    /// Every address the other app might have: public, then home network.
    pub candidates: Vec<SocketAddrV4>,
}

/// This computer's address on its home network: the interface that would reach the internet
/// (connecting a UDP socket sends nothing).
pub fn lan_address(port: u16) -> SocketAddrV4 {
    let probe = || {
        let probe = UdpSocket::bind(("0.0.0.0", 0)).ok()?;
        probe.connect(("8.8.8.8", 80)).ok()?;
        match probe.local_addr().ok()? {
            SocketAddr::V4(a) if !a.ip().is_unspecified() => Some(SocketAddrV4::new(*a.ip(), port)),
            _ => None,
        }
    };
    probe().unwrap_or(SocketAddrV4::new(Ipv4Addr::UNSPECIFIED, port))
}

pub fn candidates(theirs: Addresses) -> Vec<SocketAddrV4> {
    let mut all = vec![];
    for a in [theirs.public, theirs.lan] {
        if !a.ip().is_unspecified() && a.port() != 0 && !all.contains(&a) {
            all.push(a);
        }
    }
    all
}

/// This app's public address, from the first STUN server to answer, kept while the app waits.
pub struct Public {
    servers: Vec<SocketAddrV4>,
    transaction: [u8; 12],
    /// The address, and the server that gave it.
    found: Option<(SocketAddrV4, SocketAddrV4)>,
    next_refresh: Instant,
    warned: bool,
}

impl Public {
    /// None if the person left meanwhile.
    pub fn find(net: &mut Net, ui: &mut dyn Ui) -> Option<Public> {
        let first_v4 = |name: &str| {
            name.to_socket_addrs().ok()?.find_map(|a| match a {
                SocketAddr::V4(a) => Some(a),
                _ => None,
            })
        };
        let mut transaction = [0u8; 12];
        getrandom::fill(&mut transaction).expect("the operating system's random numbers");
        let mut public = Public {
            servers: STUN_SERVERS.iter().filter_map(|name| first_v4(name)).collect(),
            transaction,
            found: None,
            next_refresh: Instant::now() + REFRESH_EVERY,
            warned: false,
        };
        let start = Instant::now();
        let mut next_ask = start;
        while public.found.is_none() && !public.servers.is_empty() && start.elapsed() < STUN_GIVE_UP {
            if ui.stopped() {
                return None;
            }
            if Instant::now() >= next_ask {
                public.ask(net);
                next_ask += STUN_EVERY;
            }
            for (data, from) in net.receive(Duration::from_millis(50)) {
                if public.found.is_none()
                    && let Some(a) = stun::mapped_address(&data, transaction)
                {
                    public.found = Some((a, from));
                }
            }
        }
        if public.found.is_none() {
            log(ui, "No STUN server answered, so only players on your home network can reach you.");
        }
        Some(public)
    }

    /// 0.0.0.0:0 if no STUN server answered.
    pub fn address(&self) -> SocketAddrV4 {
        self.found.map_or(SocketAddrV4::new(Ipv4Addr::UNSPECIFIED, 0), |(a, _)| a)
    }

    fn ask(&self, net: &Net) {
        for &server in &self.servers {
            net.send_now(&stun::request(self.transaction), server);
        }
    }

    /// Keeps the router's mapping of this app's address: asks again when it's time (a router forgets an
    /// idle mapping after a minute or so). Returns the packets in `received` that aren't the STUN
    /// servers' answers, which it takes; and the new address if it changed.
    pub fn keep(&mut self, net: &mut Net, received: Vec<(Vec<u8>, SocketAddrV4)>, ui: &mut dyn Ui) -> (Vec<(Vec<u8>, SocketAddrV4)>, Option<SocketAddrV4>) {
        if Instant::now() >= self.next_refresh {
            self.ask(net);
            self.next_refresh += REFRESH_EVERY;
        }
        let mut changed = None;
        let mut others = vec![];
        for (data, from) in received {
            let Some(a) = stun::mapped_address(&data, self.transaction) else {
                others.push((data, from));
                continue;
            };
            match self.found {
                Some((current, server)) if from != server => {
                    if a != current && !self.warned {
                        self.warned = true;
                        log(ui, "Your router gives each destination its own port, so the other player may not get through to you. If you can't connect, try Tailscale.");
                    }
                }
                Some((current, _)) if a == current => {}
                _ => {
                    self.found = Some((a, from));
                    changed = Some(a);
                }
            }
        }
        (others, changed)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn code(public: &str, lan: &str) -> Addresses {
        Addresses { public: public.parse().unwrap(), lan: lan.parse().unwrap() }
    }

    #[test]
    fn unknown_addresses_are_left_out() {
        let theirs = code("0.0.0.0:0", "10.0.0.2:46464");
        assert_eq!(candidates(theirs), vec!["10.0.0.2:46464".parse().unwrap()]);
        let same = code("10.0.0.2:46464", "10.0.0.2:46464");
        assert_eq!(candidates(same).len(), 1);
    }
}
