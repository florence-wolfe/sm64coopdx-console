//! What a host's app passes on from one guest to the others itself: where their players are, and their pings of each
//! other. All else that guests tell each other, the host's console passes on with its next frame (packet_pass_on,
//! src/pc/network/packets/packet.c): what must arrive, which it sends again until each of them has it, and objects, whose
//! state mustn't overtake an event of theirs, which would then be dropped as older (packet_object.c).
//!
//! A packet as a console writes it (src/pc/network/packets/packet_read_write.c): its kind; 2 bytes, 0 unless it must
//! arrive; flags; the number of the player it's for, or ALL; if it's only for players in one area, which (the course, the
//! act, the level in 2 bytes, the area); what it says; and 4 bytes that all before them are XORed into.

/// The kinds (src/pc/network/packets/packet.h).
const PLAYER: u8 = 1;
const PING: u8 = 22;
const PONG: u8 = 23;
const CHANGE_LEVEL: u8 = 25;
const CHANGE_AREA: u8 = 26;
/// Flags: only for players in its player's area; for the host's console to pass on.
const IN_AREA: u8 = 1;
const PASS_ON: u8 = 2;
/// For all the other players; and the host's player's number.
const ALL: u8 = 0xFF;
const HOST: u8 = 0;

/// What the host's app knows of a guest's game, from its console's packets.
#[derive(Default)]
pub struct Guest {
    /// The area its player is in or going to, as a packet has it.
    area: Option<[u8; 5]>,
    /// Its player's number in the game.
    player: Option<u8>,
    /// The last ping each other guest sent it: that guest's number here, and the time in it, by its console's clock.
    pings: Vec<(u8, [u8; 8])>,
}

/// A datagram from guest `from`'s console, one of `guests` by their numbers here: which of the others get it from here, as it
/// is, and what the host's console gets of it (None: nothing).
pub fn take(guests: &mut [(u8, &mut Guest)], from: u8, datagram: &[u8]) -> (Vec<u8>, Option<Vec<u8>>) {
    let mut kept = datagram.to_vec();
    let Some(me) = guests.iter().position(|(number, _)| *number == from) else { return (vec![], Some(kept)) };
    match *datagram {
        // (each of the four in 2 bytes; from then on the host's console, too, has it get what's for those there)
        [CHANGE_LEVEL | CHANGE_AREA, _, _, _, _, _, course, _, act, high, level, _, area, _, _, _, _] => {
            guests[me].1.area = Some([course, act, high, level, area]);
        }
        [PLAYER, 0, 0, flags, ALL, course, act, high, level, area, player, .., _, _, _, _] if flags == IN_AREA | PASS_ON => {
            let area = Some([course, act, high, level, area]);
            (guests[me].1.area, guests[me].1.player) = (area, Some(player));
            // not for the console to pass on (the flags are in the first of the last 4 bytes, as they're the fourth)
            let sum = kept.len() - 4;
            kept[3] ^= PASS_ON;
            kept[sum] ^= PASS_ON;
            return (guests.iter().filter(|(number, g)| *number != from && g.area == area).map(|g| g.0).collect(), Some(kept));
        }
        // To a player not known yet, none: if the host's console passed it on, the answer would come to that console, which
        // takes the time in it, by another console's clock, for its own (a guest's ping was up to a second so).
        [PING, 0, 0, _, player, _, ref sent @ .., _, _, _, _] if player != HOST && sent.len() == 8 => {
            let Some((to, guest)) = guests.iter_mut().find(|(_, g)| g.player == Some(player)) else { return (vec![], None) };
            guest.pings.retain(|(by, _)| *by != from);
            guest.pings.push((from, sent.try_into().unwrap()));
            return (vec![*to], None);
        }
        [PONG, 0, 0, _, _, _, ref sent @ .., _, _, _, _] => {
            let pings = &mut guests[me].1.pings;
            if let Some(i) = pings.iter().position(|(_, s)| s[..] == *sent) {
                return (vec![pings.remove(i).0], None);
            }
        }
        _ => {}
    }
    (vec![], Some(kept))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A packet as a console writes it.
    fn packet(kind: u8, number: u16, flags: u8, whose: u8, says: &[u8]) -> Vec<u8> {
        let mut d = [&[kind][..], &number.to_be_bytes(), &[flags, whose], says].concat();
        d.extend(hash(&d));
        d
    }

    /// packet_read_write.c's packet_hash
    fn hash(d: &[u8]) -> [u8; 4] {
        d.iter().enumerate().fold(0u32, |h, (i, &b)| h ^ (b as u32) << (8 * (i % 4))).to_be_bytes()
    }

    /// Where a player is, and a packet of its: `player` number, and something of it that's another each time.
    const BOB: [u8; 5] = [1, 1, 0, 9, 1];
    const CASTLE: [u8; 5] = [0, 0, 0, 16, 1];
    fn position(area: [u8; 5], player: u8, x: u8) -> Vec<u8> {
        packet(PLAYER, 0, IN_AREA | PASS_ON, ALL, &[&area[..], &[player, x, 77, 88, 99, 11, 22]].concat())
    }
    fn goes_to([course, act, high, level, area]: [u8; 5], number: u16) -> Vec<u8> {
        packet(CHANGE_LEVEL, number, 0, HOST, &[0, course, 0, act, high, level, 0, area])
    }
    fn ping(kind: u8, whose: u8, player: u8, sent: f64) -> Vec<u8> {
        packet(kind, 0, 0, whose, &[&[player][..], &sent.to_be_bytes()].concat())
    }

    /// Guests 11, 12 and 13, the game's players 1, 2 and 3: the first two in Bob-omb Battlefield, the third at the castle.
    fn three() -> Vec<Guest> {
        let mut guests: Vec<Guest> = (0..3).map(|_| Guest::default()).collect();
        for (i, area) in [(1, BOB), (2, BOB), (3, CASTLE)] {
            give(&mut guests, 10 + i, &position(area, i, 0));
        }
        guests
    }
    fn give(guests: &mut [Guest], from: u8, datagram: &[u8]) -> (Vec<u8>, Option<Vec<u8>>) {
        take(&mut (11..).zip(guests).collect::<Vec<_>>(), from, datagram)
    }

    #[test]
    fn a_position_goes_to_those_in_its_area_and_the_console_keeps_it_to_itself() {
        let mut guests = three();
        let d = position(BOB, 1, 5);
        let (to, console) = give(&mut guests, 11, &d);
        assert_eq!(to, [12]);
        // the console's is the same but for the flag, and its hash is right
        let console = console.unwrap();
        assert_eq!(console[3], IN_AREA);
        assert_eq!([&console[..3], &console[4..d.len() - 4]], [&d[..3], &d[4..d.len() - 4]]);
        assert_eq!(console[d.len() - 4..], hash(&console[..d.len() - 4]));
        // one alone in its area: nobody's, nor the console's to pass on
        let (to, console) = give(&mut guests, 13, &position(CASTLE, 3, 5));
        assert_eq!((to, console.unwrap()[3]), (vec![], IN_AREA));
    }

    #[test]
    fn a_guest_gets_the_positions_of_where_it_s_going_from_when_it_says_so() {
        let mut guests = three();
        let d = goes_to(CASTLE, 9);
        assert_eq!(give(&mut guests, 12, &d), (vec![], Some(d)));
        assert!(give(&mut guests, 11, &position(BOB, 1, 6)).0.is_empty());
        assert_eq!(give(&mut guests, 13, &position(CASTLE, 3, 6)).0, [12]);
        // and one that has just connected, none till then
        guests.push(Guest::default());
        assert_eq!(give(&mut guests, 13, &position(CASTLE, 3, 7)).0, [12]);
        give(&mut guests, 14, &goes_to(CASTLE, 1));
        assert_eq!(give(&mut guests, 13, &position(CASTLE, 3, 8)).0, [12, 14]);
    }

    #[test]
    fn a_ping_goes_to_its_guest_and_its_answer_to_who_sent_it() {
        let mut guests = three();
        let (one, three) = (ping(PING, 2, 2, 12.5), ping(PING, 2, 2, 99.25));
        assert_eq!(give(&mut guests, 11, &one), (vec![12], None));
        assert_eq!(give(&mut guests, 13, &three), (vec![12], None));
        // (a console answers whoever it's linked to: the host)
        let (to_three, to_one) = (ping(PONG, HOST, 2, 99.25), ping(PONG, HOST, 2, 12.5));
        assert_eq!(give(&mut guests, 12, &to_three), (vec![13], None));
        assert_eq!(give(&mut guests, 12, &to_one), (vec![11], None));
        // the host's console's own pings, and the answers to them
        for d in [ping(PING, HOST, 0, 13.0), ping(PONG, HOST, 2, 600.0), to_one] {
            assert_eq!(give(&mut guests, 12, &d), (vec![], Some(d)));
        }
        // one of a player that isn't known yet is nobody's: the host's console would have the answer to it, by another clock
        assert_eq!(give(&mut guests, 11, &ping(PING, 7, 7, 15.0)), (vec![], None));
    }

    #[test]
    fn the_rest_is_the_console_s_as_it_is() {
        let mut guests = three();
        let mut others = vec![
            packet(2, 0, IN_AREA | PASS_ON, ALL, &[&BOB[..], &[1; 30]].concat()), // an object's state
            packet(2, 7, IN_AREA | PASS_ON, ALL, &[&BOB[..], &[1; 30]].concat()),
            packet(47, 8, PASS_ON, ALL, &[1; 20]), // what a mod shares
            packet(0, 0, 0, HOST, &[1, 0, 7]),
            packet(PLAYER, 9, IN_AREA | PASS_ON, ALL, &[&BOB[..], &[1; 30]].concat()), // one that must arrive
            packet(PLAYER, 0, PASS_ON, ALL, &[1; 30]),
        ];
        for short in [position(BOB, 1, 5), goes_to(BOB, 3), ping(PING, 2, 2, 1.0), ping(PONG, 0, 2, 1.0)] {
            others.extend((0..14).map(|n| short[..n].to_vec()));
        }
        for d in others {
            assert_eq!(give(&mut guests, 11, &d), (vec![], Some(d)));
        }
    }

    #[test]
    fn the_kinds_are_the_game_s() {
        let text = include_str!("../../../src/pc/network/packets/packet.h");
        let (_, list) = text.split_once("enum PacketType {").unwrap();
        let names: Vec<&str> = list.split_once('}').unwrap().0.lines().filter_map(|l| l.trim().split(',').next()).filter(|n| n.starts_with("PACKET_")).collect();
        for (name, kind) in [("PLAYER", PLAYER), ("PING", PING), ("PONG", PONG), ("CHANGE_LEVEL", CHANGE_LEVEL), ("CHANGE_AREA", CHANGE_AREA)] {
            assert_eq!(names[kind as usize], format!("PACKET_{name}"));
        }
    }
}
