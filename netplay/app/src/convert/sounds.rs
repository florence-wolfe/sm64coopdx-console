//! A mod's own sounds (its sound/ files that its Lua plays by their names) as the console's sound engine plays them
//! (n64/src/mod_sounds.c): ADPCM as a character's voices are (voice.rs), which stays in the cartridge. And its music,
//! sequences (.m64) that are the console's own kind.

use super::source::Source;
use super::voice::{self, Encoded};
use std::collections::HashSet;

/// The rate the console plays sound at: one at a higher rate has more than it can play.
const RATE_MOST: f64 = 32000.0;
/// What a mod's sounds take at most, all of them: a song takes a megabyte a minute at that rate, and the cartridge has some
/// 29 MB beside the game, for all the packs of one.
const ROOM: usize = 16 << 20;
/// Where they'd take more, its songs (those longer than this, in seconds) are at the highest of these rates that has them fit.
const SONG: f64 = 20.0;
const LOWER: [f64; 3] = [22050.0, 16000.0, 11025.0];
/// A stereo one that's longer than this has both its sides, in twice the room, where there is that at its rate; else, and all
/// others, they're mixed.
const STEREO: f64 = 5.0;
/// After its ADPCM a sound has the two samples before every so many 9 bytes of it (n64/src/mod_sounds.c's EVERY), by which the
/// console can go on from anywhere in it: each is worked out of the two before.
const PLACES: usize = 32;

pub struct Sound {
    /// its file, as its mod has it
    pub path: String,
    /// its place among the mod's assets
    pub at: usize,
    pub samples: usize,
    /// its file's rate, which its loop points are given in
    pub file_rate: f64,
    /// None: it's silent on the console
    pub encoded: Option<Encoded>,
    /// a stereo one's right side (`encoded` its left), and how far after that it is; None and 0: it has one channel
    pub right: Option<Encoded>,
    pub right_at: usize,
}

impl Sound {
    fn seconds(&self) -> f64 {
        self.encoded.as_ref().map_or(0.0, |e| self.samples as f64 / e.rate)
    }
}

fn sound(source: &Source, path: &str, most: f64) -> Result<Sound, String> {
    let clip = super::clip(source, &path["sound/".len()..], most).unwrap_or_else(|| Err(format!("{path}: it's gone")))?;
    let clip = voice::at_most(clip, most); // (an AIFF file's is as it is)
    Ok(Sound { path: path.into(), at: 0, samples: clip.samples.len(), file_rate: clip.file_rate, encoded: Some(voice::encode(&clip)), right: None, right_at: 0 })
}

/// Those of the mod's sounds that are stereo and long, in stereo, as long as there's room.
fn in_stereo(source: &Source, found: &mut [Sound], room: usize) {
    let mut left = room.saturating_sub(found.iter().map(|s| s.samples * 9 / 16).sum());
    for s in found.iter_mut().filter(|s| s.seconds() > STEREO) {
        let rate = s.encoded.as_ref().unwrap().rate;
        if s.samples * 9 / 16 > left {
            continue;
        }
        if let Some(sides) = super::clip_sides(source, &s.path["sound/".len()..], rate) {
            let [l, r] = voice::encode_sides(&sides);
            (s.encoded, s.right) = (Some(l), Some(r));
            left -= s.samples * 9 / 16;
        }
    }
}

/// The rate at which a mod's songs fit in `room` with its other sounds; None: at none.
fn songs_rate(found: &[Sound], room: usize) -> Option<f64> {
    let samples = |s: &Sound, most: f64| match &s.encoded {
        Some(e) if s.seconds() > SONG => s.seconds() * e.rate.min(most),
        _ => s.samples as f64,
    };
    let fits = |most: &f64| found.iter().map(|s| samples(s, *most)).sum::<f64>() / 16.0 * 9.0 <= room as f64;
    std::iter::once(RATE_MOST).chain(LOWER).find(fits)
}

/// The mod's sounds but those in `others` (files in its sound/), their ADPCM put after its other assets, and those that are silent
/// and why; those in `unheard` are too, as nothing plays them.
pub fn sounds(source: &Source, others: &HashSet<String>, unheard: &HashSet<String>, assets: &mut Vec<u8>) -> (Vec<Sound>, Vec<String>) {
    let paths = source.paths();
    let wanted = |p: &&String| p.strip_prefix("sound/").is_some_and(|f| !others.contains(f)) && [".ogg", ".aiff", ".mp3"].iter().any(|e| p.ends_with(e));
    let mut issues = vec![];
    let silent = |path: &str| Sound { path: path.into(), at: 0, samples: 0, file_rate: 0.0, encoded: None, right: None, right_at: 0 };
    let mut found: Vec<Sound> = paths
        .iter()
        .filter(wanted)
        .map(|path| {
            if unheard.contains(&path["sound/".len()..]) {
                return silent(path);
            }
            sound(source, path, RATE_MOST).unwrap_or_else(|e| {
                issues.push(format!("{e}: silent"));
                silent(path)
            })
        })
        .collect();
    let most = loop {
        if let Some(most) = songs_rate(&found, ROOM) {
            break most;
        }
        // not at any: without the longest one
        let longest = found.iter_mut().max_by(|a, b| a.seconds().total_cmp(&b.seconds())).unwrap();
        issues.push(format!("{}: {:.0} seconds, for which its mod's other sounds leave no room: silent", longest.path, longest.seconds()));
        *longest = silent(&longest.path);
    };
    for s in &mut found {
        if s.seconds() > SONG && s.encoded.as_ref().is_some_and(|e| e.rate > most) {
            *s = sound(source, &s.path, most).unwrap(); // (it was read before)
        }
    }
    in_stereo(source, &mut found, ROOM);
    for s in &mut found {
        s.at = assets.len();
        for (i, e) in s.encoded.iter().chain(&s.right).enumerate() {
            if i != 0 {
                s.right_at = assets.len() - s.at;
            }
            assets.extend(&e.data);
            assets.resize(assets.len().next_multiple_of(16), 0);
            let played = voice::decode(e);
            let last = |c: &[i16]| [c[c.len() - 2], c[c.len() - 1]];
            let before = std::iter::once([0; 2]).chain(played.chunks_exact(PLACES * 16).map(last));
            assets.extend(before.flatten().flat_map(i16::to_be_bytes));
            assets.resize(assets.len().next_multiple_of(16), 0);
        }
    }
    (found, issues)
}

pub struct Music {
    /// its file, as its mod has it
    pub path: String,
    /// its place among the mod's assets
    pub at: usize,
    pub size: usize,
}

/// The mod's sequences, put after its other assets as their files are, and those that couldn't be read.
pub fn music(source: &Source, assets: &mut Vec<u8>) -> (Vec<Music>, Vec<String>) {
    let (mut found, mut issues) = (vec![], vec![]);
    for path in source.paths().iter().filter(|p| p.starts_with("sound/") && p.ends_with(".m64")) {
        match source.read(path).unwrap_or_else(|| Err("it's gone".into())) {
            Ok(data) => {
                found.push(Music { path: path.clone(), at: assets.len(), size: data.len() });
                assets.extend(data);
                assets.resize(assets.len().next_multiple_of(16), 0);
            }
            Err(e) => issues.push(format!("{path}: {e}")),
        }
    }
    (found, issues)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn folder(path: &str) -> Source {
        Source::Folder(std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../").join(path))
    }

    /// How loud a tone is in the samples, from 0 to 1.
    fn tone(samples: &[i16], rate: f64, hz: f64) -> f64 {
        let (mut a, mut b) = (0.0, 0.0);
        for (i, s) in samples.iter().enumerate() {
            let t = 2.0 * std::f64::consts::PI * hz * i as f64 / rate;
            a += f64::from(*s) * t.cos();
            b += f64::from(*s) * t.sin();
        }
        2.0 * a.hypot(b) / samples.len() as f64 / 32768.0
    }

    #[test]
    fn a_mod_s_sounds_are_what_its_files_have() {
        let mut assets = vec![0; 16];
        let (found, issues) = sounds(&folder("n64/tools/lua_tests/sounds"), &HashSet::new(), &HashSet::new(), &mut assets);
        let names: Vec<&str> = found.iter().map(|s| s.path.as_str()).collect();
        assert_eq!(names, ["sound/tone-1000.ogg", "sound/tone-1500.ogg", "sound/tone-2000.mp3", "sound/tone-2500.ogg", "sound/tone-3000.aiff", "sound/unread.mp3"]);
        for (s, (hz, rate, loud)) in found.iter().zip([(1000.0, 32000.0, 0.5), (1500.0, 32000.0, 0.2), (2000.0, 32000.0, 0.2), (2500.0, 32000.0, 0.2), (3000.0, 16000.0, 0.2)]) {
            let e = s.encoded.as_ref().unwrap();
            assert_eq!((e.rate, s.at % 16, &assets[s.at..s.at + e.data.len()] == &e.data[..]), (rate, 0, true), "{}", s.path);
            let heard = voice::decode(e);
            assert!(heard.len() >= s.samples && heard.len() < s.samples + 32, "{}: {} of {}", s.path, heard.len(), s.samples);
            let middle = &heard[1024..s.samples - 1024];
            assert!((tone(middle, rate, hz) - loud).abs() < 0.02 * loud, "{}: {}", s.path, tone(middle, rate, hz));
        }
        assert_eq!((found[5].samples, found[5].encoded.is_none()), (0, true));
        assert_eq!(issues, ["sound/unread.mp3: not an MP3 clip: silent"]);
    }

    #[test]
    fn a_mod_s_music_is_its_files() {
        let mut assets = vec![0; 16];
        let mod_ = folder("n64/tools/lua_tests/music");
        let (found, issues) = music(&mod_, &mut assets);
        let names: Vec<&str> = found.iter().map(|m| m.path.as_str()).collect();
        assert_eq!((names, issues), (vec!["sound/large.m64", "sound/other.m64", "sound/song.m64"], vec![]));
        for m in &found {
            assert_eq!((m.at % 16, &assets[m.at..m.at + m.size]), (0, &mod_.read(&m.path).unwrap().unwrap()[..]), "{}", m.path);
        }
    }

    /// The console goes on from any of a sound's samples by the 16 it's among, decoded from the last place on that has the two
    /// before it (n64/src/mod_sounds.c's samples_at): they're what they are from the start.
    #[test]
    fn a_sound_goes_on_from_anywhere() {
        let mut assets = vec![];
        let (found, issues) = sounds(&folder("n64/tools/lua_tests/songs"), &HashSet::new(), &HashSet::new(), &mut assets);
        assert_eq!((found.iter().map(|s| (s.file_rate, s.samples / 32000)).collect::<Vec<_>>(), issues.len()), (vec![(44100.0, 6), (44100.0, 22)], 0));
        for (s, e, start) in found.iter().flat_map(|s| s.encoded.iter().map(move |e| (s, e, s.at)).chain(s.right.iter().map(move |e| (s, e, s.at + s.right_at)))) {
            let all = voice::decode(e);
            assert_eq!((e.rate, &assets[start..start + e.data.len()] == &e.data[..]), (32000.0, true), "{}", s.path);
            for at in (0..e.data.len() / 9).step_by(13) {
                let first = at / PLACES * PLACES;
                let place = &assets[(start + e.data.len()).next_multiple_of(16) + first / PLACES * 4..][..4];
                let last = [0, 2].map(|i| i32::from(i16::from_be_bytes([place[i], place[i + 1]])));
                let part = Encoded { data: e.data[first * 9..(at + 1) * 9].to_vec(), ..e.clone() };
                assert_eq!(voice::decode_after(&part, last)[(at - first) * 16..], all[at * 16..(at + 1) * 16], "{} {at}", s.path);
            }
        }
    }

    /// A stereo song has its two sides, as loud as in its file, by one codebook; one whose sides are the same, or for which there's no
    /// room, is mixed.
    #[test]
    fn a_stereo_song_has_both_its_sides() {
        let source = folder("n64/tools/lua_tests/songs");
        let (mut found, _) = sounds(&source, &HashSet::new(), &HashSet::new(), &mut vec![]);
        assert_eq!(found.iter().map(|s| (s.path.as_str(), s.right.is_some())).collect::<Vec<_>>(), [("sound/sides.mp3", true), ("sound/song.ogg", false)]);
        let (left, right) = (found[0].encoded.clone().unwrap(), found[0].right.clone().unwrap());
        assert_eq!((left.data.len(), &left.book), (right.data.len(), &right.book));
        for (side, hz, other) in [(&left, 2500.0, 3000.0), (&right, 3000.0, 2500.0)] {
            let heard = voice::decode(side);
            let middle = &heard[1024..heard.len() - 1024];
            assert!((tone(middle, 32000.0, hz) - 0.2).abs() < 0.004 && tone(middle, 32000.0, other) < 0.002, "{hz}: {}, {}", tone(middle, 32000.0, hz), tone(middle, 32000.0, other));
        }
        let all: usize = found.iter().map(|s| s.samples * 9 / 16).sum();
        let mut mixed = |room: usize| {
            found[0] = sound(&source, "sound/sides.mp3", RATE_MOST).unwrap();
            in_stereo(&source, &mut found, room);
            found[0].right.is_none()
        };
        let one = 6 * 32000 * 9 / 16;
        assert_eq!([mixed(all + one - 1000), mixed(all + one + 1000)], [true, false]);
    }

    /// What every system makes of a file is the same, or a guest's pack of a mod isn't the host's (sines.rs): what each does here is what a Mac did.
    #[test]
    fn a_song_is_the_same_on_every_system() {
        let mut assets = vec![];
        sounds(&folder("n64/tools/lua_tests/songs"), &HashSet::new(), &HashSet::new(), &mut assets);
        assert_eq!(format!("{} bytes, {:08x}", assets.len(), crate::packs::crc32(&[&assets])), "620544 bytes, fd9b5324");
    }

    #[test]
    fn a_song_that_nothing_plays_takes_no_room() {
        let mut assets = vec![];
        let (found, issues) = sounds(&folder("n64/tools/lua_tests/songs"), &HashSet::new(), &["song.ogg", "sides.mp3"].map(String::from).into(), &mut assets);
        assert_eq!((found[1].path.as_str(), found[1].samples, found[1].encoded.is_none(), issues.len(), assets.len()), ("sound/song.ogg", 0, true, 0, 0));
    }

    /// A song for each of `seconds`, at 32000 Hz.
    fn songs(seconds: &[usize]) -> Vec<Sound> {
        let encoded = || Some(Encoded { rate: RATE_MOST, book: vec![], data: vec![] });
        seconds.iter().map(|s| Sound { path: String::new(), at: 0, samples: s * 32000, file_rate: 44100.0, encoded: encoded(), right: None, right_at: 0 }).collect()
    }

    #[test]
    fn songs_have_the_highest_rate_that_fits() {
        // 18000 bytes a second at 32000 Hz; a sound of 20 seconds isn't a song
        assert_eq!(songs_rate(&songs(&[100, 20]), 120 * 18000), Some(32000.0));
        assert_eq!(songs_rate(&songs(&[100, 20]), 120 * 18000 - 1), Some(22050.0));
        assert_eq!(songs_rate(&songs(&[100, 20]), 20 * 18000 + 100 * 9000), Some(16000.0));
        assert_eq!(songs_rate(&songs(&[100, 20]), 20 * 18000 + 100 * 6000), None);
    }

    /// What each of a mod's sounds takes, and how near its file what's played is (SOUNDS_MOD: the mod's folder); each as
    /// the console has it, a WAV in SOUNDS_OUT, if that's set.
    #[test]
    #[ignore]
    fn sizes() {
        let source = Source::Folder(std::env::var("SOUNDS_MOD").unwrap().into());
        let mut assets = vec![];
        let (found, issues) = sounds(&source, &HashSet::new(), &HashSet::new(), &mut assets);
        for s in &found {
            let Some(e) = &s.encoded else { continue };
            let clip = super::super::clip(&source, &s.path["sound/".len()..], RATE_MOST).unwrap().unwrap();
            let heard = voice::decode(e);
            let signal: f64 = clip.samples.iter().map(|&x| f64::from(x).powi(2)).sum();
            let noise: f64 = clip.samples.iter().zip(&heard).map(|(&x, &y)| (f64::from(x) - f64::from(y)).powi(2)).sum();
            let sides = if s.right.is_some() { "stereo" } else { "mono" };
            println!("{:32} {sides:6} {:6} Hz {:5.2} s {:6} bytes, {:4.1} dB over its noise", s.path, e.rate, s.samples as f64 / e.rate, e.data.len(), 10.0 * (signal / noise).log10());
            if let Ok(out) = std::env::var("SOUNDS_OUT") {
                let data: Vec<u8> = heard.iter().flat_map(|x| x.to_le_bytes()).collect();
                let (rate, n) = (e.rate as u32, data.len() as u32);
                let head = [&b"RIFF"[..], &(36 + n).to_le_bytes(), b"WAVEfmt ", &16u32.to_le_bytes(), &[1, 0, 1, 0], &rate.to_le_bytes(), &(2 * rate).to_le_bytes(), &[2, 0, 16, 0], b"data", &n.to_le_bytes()].concat();
                std::fs::write(format!("{out}/{}.wav", s.path.rsplit('/').next().unwrap()), [head, data].concat()).unwrap();
            }
        }
        println!("{} sounds, {} bytes, checksum {:08x}", found.len(), assets.len(), crate::packs::crc32(&[&assets]));
        issues.iter().for_each(|i| println!("  {i}"));
    }
}
