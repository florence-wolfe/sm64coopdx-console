//! A mod's own sounds (its sound/ files that its Lua plays by their names) as the console's sound engine plays them
//! (n64/src/mod_sounds.c): ADPCM as a character's voices are (voice.rs), which stays in the cartridge. And its music,
//! sequences (.m64) that are the console's own kind.

use super::source::Source;
use super::voice::{self, Encoded};
use std::collections::HashSet;

/// The rate the console plays sound at: one at a higher rate has more than it can play.
const RATE_MOST: f64 = 32000.0;
/// The longest a sound is, in seconds: coopdx plays whole songs as streams, which would take a megabyte a minute.
const LONGEST: f64 = 20.0;

pub struct Sound {
    /// its file, as its mod has it
    pub path: String,
    /// its place among the mod's assets
    pub at: usize,
    pub samples: usize,
    /// None: it's silent on the console
    pub encoded: Option<Encoded>,
}

/// The mod's sounds but those in `others` (files in its sound/), their ADPCM put after its other assets, and those that are silent
/// and why.
pub fn sounds(source: &Source, others: &HashSet<String>, assets: &mut Vec<u8>) -> (Vec<Sound>, Vec<String>) {
    let (mut found, mut issues) = (vec![], vec![]);
    let paths = source.paths();
    let sound = |p: &&String| p.strip_prefix("sound/").is_some_and(|f| !others.contains(f)) && [".ogg", ".aiff", ".mp3"].iter().any(|e| p.ends_with(e));
    for path in paths.iter().filter(sound) {
        let clip = super::clip(source, &path["sound/".len()..], RATE_MOST).unwrap_or_else(|| Err(format!("{path}: it's gone")));
        let clip = clip.and_then(|c| match c.samples.len() as f64 / c.rate {
            s if s > LONGEST => Err(format!("{path}: {s:.0} seconds, more than the {LONGEST:.0} that a sound has here")),
            _ => Ok(c),
        });
        let (samples, encoded) = match clip {
            Ok(c) => (c.samples.len(), Some(voice::encode(&c))),
            Err(e) => {
                issues.push(format!("{e}: silent"));
                (0, None)
            }
        };
        let at = assets.len();
        if let Some(e) = &encoded {
            assets.extend(&e.data);
            assets.resize(assets.len().next_multiple_of(16), 0);
        }
        found.push(Sound { path: path.clone(), at, samples, encoded });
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
        let (found, issues) = sounds(&folder("n64/tools/lua_tests/sounds"), &HashSet::new(), &mut assets);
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

    /// What each of a mod's sounds takes, and how near its file what's played is (SOUNDS_MOD: the mod's folder); each as
    /// the console has it, a WAV in SOUNDS_OUT, if that's set.
    #[test]
    #[ignore]
    fn sizes() {
        let source = Source::Folder(std::env::var("SOUNDS_MOD").unwrap().into());
        let mut assets = vec![];
        let (found, issues) = sounds(&source, &HashSet::new(), &mut assets);
        for s in &found {
            let Some(e) = &s.encoded else { continue };
            let clip = super::super::clip(&source, &s.path["sound/".len()..], RATE_MOST).unwrap().unwrap();
            let heard = voice::decode(e);
            let signal: f64 = clip.samples.iter().map(|&x| f64::from(x).powi(2)).sum();
            let noise: f64 = clip.samples.iter().zip(&heard).map(|(&x, &y)| (f64::from(x) - f64::from(y)).powi(2)).sum();
            println!("{:32} {:6} Hz {:5.2} s {:6} bytes, {:4.1} dB over its noise", s.path, e.rate, s.samples as f64 / e.rate, e.data.len(), 10.0 * (signal / noise).log10());
            if let Ok(out) = std::env::var("SOUNDS_OUT") {
                let data: Vec<u8> = heard.iter().flat_map(|x| x.to_le_bytes()).collect();
                let (rate, n) = (e.rate as u32, data.len() as u32);
                let head = [&b"RIFF"[..], &(36 + n).to_le_bytes(), b"WAVEfmt ", &16u32.to_le_bytes(), &[1, 0, 1, 0], &rate.to_le_bytes(), &(2 * rate).to_le_bytes(), &[2, 0, 16, 0], b"data", &n.to_le_bytes()].concat();
                std::fs::write(format!("{out}/{}.wav", s.path.rsplit('/').next().unwrap()), [head, data].concat()).unwrap();
            }
        }
        println!("{} sounds, {} bytes", found.len(), assets.len());
        issues.iter().for_each(|i| println!("  {i}"));
    }
}
