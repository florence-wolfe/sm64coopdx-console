//! A character's voices as the console's sound engine plays them, as n64/tools/characters.py's voices and voice
//! make them in this repository's build: each clip given a codebook (n64/tools/sdk-tools' tabledesign -s 1) and
//! encoded with it (vadpcm_enc -c), both ported here to give the same bytes; and the bank of them in the
//! character's block (struct N64VoiceBank, n64/src/characters.h), with their ADPCM, which the pack puts after the
//! blocks.

#![allow(clippy::needless_range_loop)] // the SDK tools' loops, as they are

use super::{Object, Target};
use std::collections::BTreeMap;

/// CharacterSounds the game plays as a random one of the next few sound ids (characters.py's VOICE_VARIANTS).
const VARIANTS: [(&str, usize); 3] = [("YAH_WAH_HOO", 3), ("PANTING", 3), ("YAHOO_WAHA_YIPPEE", 5)];
/// The highest rate a voice's clip is kept at (characters.py's VOICE_RATE_MAX: a pack's clips are 16 kHz but for a few).
pub const RATE_MOST: f64 = 22050.0;
/// The sound player's: 120 beats a minute, 48 ticks a beat.
const TICKS_PER_SECOND: f64 = 96.0;
/// A codebook's order and how many predictors it has (tabledesign -s 1).
const ORDER: usize = 2;
const PREDICTORS: usize = 2;

/// A clip: mono, 16-bit. Its file's rate may be higher.
pub struct Clip {
    pub rate: f64,
    pub file_rate: f64,
    pub samples: Vec<i16>,
}

/// A clip encoded: its rate, codebook (tabledesign's numbers) and ADPCM (padded to an even length).
#[derive(Clone)]
pub struct Encoded {
    pub rate: f64,
    pub book: Vec<i32>,
    pub data: Vec<u8>,
}

fn variants(name: &str) -> usize {
    VARIANTS.iter().find(|v| v.0 == name).map_or(1, |v| v.1)
}

/// Each CharacterSound's name (src/game/characters.h's, but CHAR_SOUND_) and first sound id, in order; and how
/// many ids there are (characters.py's voice_ids).
pub fn voice_ids() -> (Vec<(&'static str, usize)>, usize) {
    let text = include_str!("../../../../src/game/characters.h");
    let text = &text[text.find("enum CharacterSound {").unwrap()..];
    let mut rest = &text[..text.find("CHAR_SOUND_MAX").unwrap()];
    let (mut ids, mut n) = (vec![], 0);
    while let Some(at) = rest.find("CHAR_SOUND_") {
        rest = &rest[at + "CHAR_SOUND_".len()..];
        let end = rest.find(|c: char| !(c.is_ascii_alphanumeric() || c == '_')).unwrap_or(rest.len());
        if rest[end..].starts_with(',') {
            ids.push((&rest[..end], n));
            n += variants(&rest[..end]);
        }
    }
    (ids, n)
}

/// An AIFF file's samples: 16-bit, mono.
pub fn read_aiff(bytes: &[u8]) -> Result<Clip, String> {
    if bytes.get(..4) != Some(b"FORM") || bytes.get(8..12) != Some(b"AIFF") {
        return Err("not an AIFF file".into());
    }
    let (mut at, mut comm, mut ssnd) = (12, None, None);
    while at + 8 <= bytes.len() {
        let size = u32::from_be_bytes(bytes[at + 4..at + 8].try_into().unwrap()) as usize;
        let body = bytes.get(at + 8..at + 8 + size).ok_or("an AIFF file cut short")?;
        match &bytes[at..at + 4] {
            b"COMM" => comm = Some(body),
            b"SSND" => ssnd = Some(body),
            _ => {}
        }
        at += 8 + size + size % 2;
    }
    let comm = comm.filter(|c| c.len() >= 18).ok_or("an AIFF file with no COMM chunk")?;
    let half = |o: usize| u16::from_be_bytes([comm[o], comm[o + 1]]);
    let (channels, frames, bits) = (half(0), u32::from_be_bytes(comm[2..6].try_into().unwrap()) as usize, half(6));
    if channels != 1 || bits != 16 {
        return Err(format!("an AIFF file of {channels} channels of {bits} bits, not one of 16"));
    }
    // the rate, an 80-bit float (assemble_sound.py's parse_f80)
    let (exp, mantissa) = (half(8) & 0x7FFF, u64::from_be_bytes(comm[10..18].try_into().unwrap()));
    let rate = mantissa as f64 / 2f64.powi(63) * 2f64.powi(i32::from(exp) - 0x3FFF);
    let ssnd = ssnd.ok_or("an AIFF file with no SSND chunk")?;
    let offset = 8 + u32::from_be_bytes(ssnd.get(..4).ok_or("an AIFF file cut short")?.try_into().unwrap()) as usize;
    let data = ssnd.get(offset..offset + frames * 2).ok_or("an AIFF file cut short")?;
    Ok(Clip { rate, file_rate: rate, samples: data.chunks(2).map(|s| i16::from_be_bytes([s[0], s[1]])).collect() })
}

/// An Ogg Vorbis file's rate and its channels, from -1 to 1.
pub fn ogg(bytes: &[u8]) -> Result<(f64, Vec<Vec<f32>>), String> {
    let mut r = lewton::inside_ogg::OggStreamReader::new(std::io::Cursor::new(bytes)).map_err(|e| format!("not an Ogg Vorbis clip ({e})"))?;
    let mut channels = vec![vec![]; usize::from(r.ident_hdr.audio_channels)];
    while let Some(packet) = r.read_dec_packet_generic::<Vec<Vec<f32>>>().map_err(|e| format!("a damaged Ogg Vorbis clip ({e})"))? {
        channels.iter_mut().zip(packet).for_each(|(c, p)| c.extend(p));
    }
    // as long as its last page's position says (ffmpeg's demuxer is off from it by up to a few hundred samples)
    if let Some(end) = r.get_last_absgp() {
        channels.iter_mut().for_each(|c| c.truncate(usize::try_from(end).unwrap_or(usize::MAX)));
    }
    Ok((f64::from(r.ident_hdr.audio_sample_rate), channels))
}

/// An Ogg Vorbis clip as the build has ffmpeg decode it (characters.py's voices): its channels mixed into one, at
/// its rate up to `most` (resampled above it), 16-bit.
pub fn read_ogg(bytes: &[u8], most: f64) -> Result<Clip, String> {
    ogg(bytes).map(|file| mixed(file, most))
}

/// An MP3 file's, as an Ogg Vorbis one's.
pub fn mp3(bytes: &[u8]) -> Result<(f64, Vec<Vec<f32>>), String> {
    let decoded = nanomp3::decode_all::<f32>(bytes);
    let channels = match decoded.channels {
        Some(channels) if !decoded.format_changed => channels as usize,
        None if decoded.sample_rate == 0 => return Err("not an MP3 clip".into()),
        _ => return Err("an MP3 clip whose rate or channels change".into()),
    };
    Ok((f64::from(decoded.sample_rate), (0..channels).map(|c| decoded.samples.iter().skip(c).step_by(channels).copied().collect()).collect()))
}

/// An MP3 clip, as read_ogg's is.
pub fn read_mp3(bytes: &[u8], most: f64) -> Result<Clip, String> {
    mp3(bytes).map(|file| mixed(file, most))
}

fn mixed((rate, channels): (f64, Vec<Vec<f32>>), most: f64) -> Clip {
    let (n, length) = (channels.len() as f32, channels.iter().map(|c| c.len()).min().unwrap_or(0));
    mono(rate, (0..length).map(|i| channels.iter().map(|c| c[i]).sum::<f32>() / n).collect(), most)
}

/// The left and the right side of a stereo file, each a clip; None: it has one channel, or two that are as good as the same (what's
/// different between them a hundredth of what they have together).
pub fn sides((rate, channels): (f64, Vec<Vec<f32>>), most: f64) -> Option<[Clip; 2]> {
    let [left, right]: [Vec<f32>; 2] = channels.try_into().ok()?;
    let power = |f: fn(f64, f64) -> f64| left.iter().zip(&right).map(|(&l, &r)| f(f64::from(l), f64::from(r))).map(|x| x * x).sum::<f64>();
    let (together, apart) = (power(|l, r| l + r), power(|l, r| l - r));
    (apart > together * 1e-4).then(|| [left, right].map(|side| mono(rate, side, most)))
}

/// Samples from -1 to 1 as a clip, resampled if their rate's above `most`.
fn mono(file_rate: f64, mixed: Vec<f32>, most: f64) -> Clip {
    let (rate, mixed) = if file_rate > most { (most, resample(&mixed, file_rate as u64, most as u64)) } else { (file_rate, mixed) };
    let samples = mixed.iter().map(|x| (x * 32768.0).round_ties_even().clamp(-32768.0, 32767.0) as i16).collect();
    Clip { rate, file_rate, samples }
}

/// A clip at a rate of `most` at most.
pub fn at_most(clip: Clip, most: f64) -> Clip {
    if clip.rate <= most { clip } else { mono(clip.rate, clip.samples.iter().map(|&s| f32::from(s) / 32768.0).collect(), most) }
}

/// The modified Bessel function of order 0 (a Kaiser window's).
fn bessel_i0(x: f64) -> f64 {
    let (mut sum, mut term, mut k) = (1.0, 1.0, 1.0);
    while term > sum * 1e-17 {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        k += 1.0;
    }
    sum
}

/// Samples at a lower rate: each a windowed sinc's sum of those around it, as ffmpeg's resampler makes them by
/// default (a Kaiser window, its beta 9, 32 taps at the lower rate, the cutoff 0.97 of its Nyquist frequency). An
/// output sample falls between input samples at one of a few places (the rates' ratio's), each one's taps made once.
fn resample(x: &[f32], from: u64, to: u64) -> Vec<f32> {
    let factor = to as f64 / from as f64;
    let cutoff = 0.97 * factor;
    let half = (16.0 / factor).ceil() as i64;
    let n = (x.len() as f64 * factor).round() as usize;
    let mut kernels: std::collections::HashMap<u64, Vec<f64>> = std::collections::HashMap::new();
    (0..n)
        .map(|i| {
            // at input sample k0 and r / to past it
            let (k0, r) = ((i as u64 * from / to) as i64, i as u64 * from % to);
            let first = if r == 0 { -half } else { -half + 1 };
            let taps = kernels.entry(r).or_insert_with(|| {
                (first..=half)
                    .map(|j| {
                        let d = r as f64 / to as f64 - j as f64;
                        let sinc = if d == 0.0 { 1.0 } else { super::sines::sin_cos(std::f64::consts::PI * cutoff * d).0 / (std::f64::consts::PI * cutoff * d) };
                        let w = d / half as f64;
                        cutoff * sinc * bessel_i0(9.0 * (1.0 - w * w).max(0.0).sqrt()) / bessel_i0(9.0)
                    })
                    .collect()
            });
            let mut sum = 0.0;
            for (j, tap) in (first..=half).zip(taps.iter()) {
                if let Some(&v) = usize::try_from(k0 + j).ok().and_then(|k| x.get(k)) {
                    sum += f64::from(v) * tap;
                }
            }
            sum as f32
        })
        .collect()
}

// --- tabledesign (n64/tools/sdk-tools/tabledesign), each function its namesake -----------------------------
// The build's tools are GCC's for aarch64 in GNU C mode, which fuses a multiply into the add or subtraction after it
// (its assembly has where): mul_add there, one rounding as it has, and the same codebooks.

fn durbin(arg0: &[f64], n: usize, arg2: &mut [f64], arg3: &mut [f64]) {
    arg3[0] = 1.0;
    let mut div = arg0[0];
    for i in 1..=n {
        let mut sum = 0.0;
        for j in 1..i {
            sum = arg3[j].mul_add(arg0[i - j], sum);
        }
        arg3[i] = if div > 0.0 { -(arg0[i] + sum) / div } else { 0.0 };
        arg2[i] = arg3[i];
        for j in 1..i {
            arg3[j] = arg3[i - j].mul_add(arg3[i], arg3[j]);
        }
        div *= (-arg3[i]).mul_add(arg3[i], 1.0);
    }
}

fn afromk(input: &[f64], out: &mut [f64], n: usize) {
    out[0] = 1.0;
    for i in 1..=n {
        out[i] = input[i];
        for j in 1..i {
            out[j] = out[i - j].mul_add(out[i], out[j]);
        }
    }
}

/// Whether the reflection coefficients came out (0: they did).
fn kfroma(input: &mut [f64], out: &mut [f64], n: usize) -> i32 {
    let mut next = vec![0.0; n + 1];
    let mut ret = 0;
    out[n] = input[n];
    for i in (1..n).rev() {
        for j in 0..=i {
            let temp = out[i + 1];
            let div = (-temp).mul_add(temp, 1.0);
            if div == 0.0 {
                return 1;
            }
            next[j] = (-input[i + 1 - j]).mul_add(temp, input[j]) / div;
        }
        input[..=i].copy_from_slice(&next[..=i]);
        out[i] = next[i];
        if out[i].abs() > 1.0 {
            ret += 1;
        }
    }
    ret
}

fn rfroma(arg0: &[f64], n: usize, arg2: &mut [f64]) {
    let mut mat = vec![vec![0.0; n + 1]; n + 1];
    mat[n][0] = 1.0;
    for i in 1..=n {
        mat[n][i] = -arg0[i];
    }
    for i in (1..=n).rev() {
        let div = (-mat[i][i]).mul_add(mat[i][i], 1.0);
        for j in 1..i {
            mat[i - 1][j] = mat[i][i - j].mul_add(mat[i][i], mat[i][j]) / div;
        }
    }
    arg2[0] = 1.0;
    for i in 1..=n {
        arg2[i] = 0.0;
        for j in 1..=i {
            arg2[i] = mat[i][j].mul_add(arg2[i - j], arg2[i]);
        }
    }
}

fn model_dist(arg0: &[f64], arg1: &[f64], n: usize) -> f64 {
    let mut sp3c = vec![0.0; n + 1];
    let mut sp38 = vec![0.0; n + 1];
    rfroma(arg1, n, &mut sp3c);
    for i in 0..=n {
        for j in 0..=n - i {
            sp38[i] = arg0[j].mul_add(arg0[i + j], sp38[i]);
        }
    }
    let mut ret = sp38[0] * sp3c[0];
    for i in 1..=n {
        ret = (2.0 * sp3c[i]).mul_add(sp38[i], ret);
    }
    ret
}

/// The autocorrelation matrix and vector of a frame (at m in samples, the frame before it before it).
fn acmat(samples: &[i16], m: usize, n: usize, len: usize, out: &mut [[f64; ORDER + 1]; ORDER + 1]) {
    for i in 1..=n {
        for j in 1..=n {
            out[i][j] = 0.0;
            for k in 0..len {
                out[i][j] += f64::from(i32::from(samples[m + k - i]) * i32::from(samples[m + k - j]));
            }
        }
    }
}

fn acvect(samples: &[i16], m: usize, n: usize, len: usize, out: &mut [f64]) {
    for i in 0..=n {
        out[i] = 0.0;
        for j in 0..len {
            out[i] -= f64::from(i32::from(samples[m + j - i]) * i32::from(samples[m + j]));
        }
    }
}

/// LU decomposition (Numerical Recipes' ludcmp, as tabledesign has it): whether it failed.
fn lud(a: &mut [[f64; ORDER + 1]; ORDER + 1], n: usize, indx: &mut [usize; ORDER + 1]) -> bool {
    let mut vv = [0.0; ORDER + 1];
    for i in 1..=n {
        let big = (1..=n).map(|j| a[i][j].abs()).fold(0.0, |big: f64, t| if t > big { t } else { big });
        if big == 0.0 {
            return true;
        }
        vv[i] = 1.0 / big;
    }
    for j in 1..=n {
        for i in 1..j {
            let mut sum = a[i][j];
            for k in 1..i {
                sum = (-a[i][k]).mul_add(a[k][j], sum);
            }
            a[i][j] = sum;
        }
        let (mut big, mut imax) = (0.0, 0);
        for i in j..=n {
            let mut sum = a[i][j];
            for k in 1..j {
                sum = (-a[i][k]).mul_add(a[k][j], sum);
            }
            a[i][j] = sum;
            let dum = vv[i] * sum.abs();
            if dum >= big {
                big = dum;
                imax = i;
            }
        }
        if j != imax {
            a.swap(imax, j);
            vv[imax] = vv[j];
        }
        indx[j] = imax;
        if a[j][j] == 0.0 {
            return true;
        }
        if j != n {
            let dum = 1.0 / a[j][j];
            for i in j + 1..=n {
                a[i][j] *= dum;
            }
        }
    }
    let (mut min, mut max) = (1e10, 0.0);
    for i in 1..=n {
        let temp = a[i][i].abs();
        if temp < min {
            min = temp;
        }
        if temp > max {
            max = temp;
        }
    }
    min / max < 1e-10
}

fn lubksb(a: &[[f64; ORDER + 1]; ORDER + 1], n: usize, indx: &[usize; ORDER + 1], b: &mut [f64]) {
    let mut ii = 0;
    for i in 1..=n {
        let ip = indx[i];
        let mut sum = b[ip];
        b[ip] = b[i];
        if ii != 0 {
            for j in ii..i {
                sum = (-a[i][j]).mul_add(b[j], sum);
            }
        } else if sum != 0.0 {
            ii = i;
        }
        b[i] = sum;
    }
    for i in (1..=n).rev() {
        let mut sum = b[i];
        for j in i + 1..=n {
            sum = (-a[i][j]).mul_add(b[j], sum);
        }
        b[i] = sum / a[i][i];
    }
}

fn split(table: &mut [[f64; ORDER + 1]], delta: &[f64], order: usize, npredictors: usize, scale: f64) {
    for i in 0..npredictors {
        for j in 0..=order {
            table[i + npredictors][j] = delta[j].mul_add(scale, table[i][j]);
        }
    }
}

fn refine(table: &mut [[f64; ORDER + 1]], order: usize, npredictors: usize, data: &[[f64; ORDER + 1]], iters: usize) {
    let mut rsums = vec![[0.0; ORDER + 1]; npredictors];
    let mut counts = vec![0; npredictors];
    let mut temp = [0.0; ORDER + 1];
    for _ in 0..iters {
        counts.fill(0);
        rsums.iter_mut().for_each(|r| r.fill(0.0));
        for d in data {
            let (mut best_value, mut best_index) = (1e30, 0);
            for j in 0..npredictors {
                let dist = model_dist(&table[j], d, order);
                if dist < best_value {
                    best_value = dist;
                    best_index = j;
                }
            }
            counts[best_index] += 1;
            rfroma(d, order, &mut temp);
            for j in 0..=order {
                rsums[best_index][j] += temp[j];
            }
        }
        for i in 0..npredictors {
            if counts[i] > 0 {
                for j in 0..=order {
                    rsums[i][j] /= f64::from(counts[i]);
                }
            }
        }
        for i in 0..npredictors {
            durbin(&rsums[i], order, &mut temp, &mut table[i]);
            for t in &mut temp[1..=order] {
                *t = t.clamp(-0.9999999999, 0.9999999999);
            }
            let k = temp;
            afromk(&k, &mut table[i], order);
        }
    }
}

/// A predictor's row as tabledesign prints it: its 8 by order numbers, times 2048 and rounded.
fn print_entry(row: &[f64], order: usize, out: &mut Vec<i32>) {
    let mut table = [[0.0f64; ORDER]; 8];
    for i in 0..order {
        for j in i..order {
            table[i][j] = -row[order - j + i];
        }
    }
    for i in 1..8 {
        for j in 1..=order {
            if i >= j {
                for k in 0..order {
                    table[i][k] = (-row[j]).mul_add(table[i - j][k], table[i][k]);
                }
            }
        }
    }
    for i in 0..order {
        for t in &table {
            let fval = t[i] * 2048.0;
            out.push(if fval < 0.0 { (fval - 0.5) as i32 } else { (fval + 0.5) as i32 });
        }
    }
}

/// tabledesign -s 1: a clip's codebook, its numbers as tabledesign prints them, each predictor's in turn.
pub fn tabledesign(samples: &[i16]) -> Vec<i32> {
    const FRAME: usize = 16;
    let order = ORDER;
    let mut buf = [0i16; 2 * FRAME];
    let mut data: Vec<[f64; ORDER + 1]> = vec![];
    let (mut vec, mut spf4, mut mat, mut perm) = ([0.0; ORDER + 1], [0.0; ORDER + 1], [[0.0; ORDER + 1]; ORDER + 1], [0; ORDER + 1]);
    for frame in samples.chunks_exact(FRAME) {
        buf[FRAME..].copy_from_slice(frame);
        acvect(&buf, FRAME, order, FRAME, &mut vec);
        if vec[0].abs() > 10.0 {
            acmat(&buf, FRAME, order, FRAME, &mut mat);
            if !lud(&mut mat, order, &mut perm) {
                lubksb(&mat, order, &perm, &mut vec);
                vec[0] = 1.0;
                if kfroma(&mut vec, &mut spf4, order) == 0 {
                    let mut row = [0.0; ORDER + 1];
                    row[0] = 1.0;
                    for k in &mut spf4[1..=order] {
                        *k = k.clamp(-0.9999999999, 0.9999999999);
                    }
                    afromk(&spf4, &mut row, order);
                    data.push(row);
                }
            }
        }
        buf.copy_within(FRAME.., 0);
    }
    let mut table = [[0.0; ORDER + 1]; PREDICTORS];
    let mut vec = [0.0; ORDER + 1];
    vec[0] = 1.0;
    for d in &data {
        rfroma(d, order, &mut table[0]);
        for j in 1..=order {
            vec[j] += table[0][j];
        }
    }
    for v in &mut vec[1..=order] {
        *v /= data.len() as f64;
    }
    durbin(&vec, order, &mut spf4, &mut table[0]);
    for k in &mut spf4[1..=order] {
        *k = k.clamp(-0.9999999999, 0.9999999999);
    }
    afromk(&spf4, &mut table[0], order);
    let mut predictors = 1;
    while predictors < PREDICTORS {
        let mut delta = [0.0; ORDER + 1];
        delta[order - 1] = -1.0;
        split(&mut table, &delta, order, predictors, 0.01);
        predictors *= 2;
        refine(&mut table, order, predictors, &data, 2);
    }
    let mut out = vec![];
    for row in &table {
        print_entry(row, order, &mut out);
    }
    out
}

// --- vadpcm_enc -c (n64/tools/sdk-tools/adpcm) -----------------------------------------------------------------

/// "out / 2^11", rounded down.
fn inner_product(length: usize, v1: &[i32], v2: &[i32]) -> i32 {
    let out = (0..length).fold(0i32, |out, j| out.wrapping_add(v1[j].wrapping_mul(v2[j])));
    out.div_euclid(1 << 11)
}

fn qsample(x: f32, scale: i32) -> i16 {
    let x = f64::from(x / scale as f32);
    (if x > 0.0 { x + 0.4999999 } else { x - 0.4999999 }) as i32 as i16
}

/// Each predictor's table, as readcodebook makes it of the codebook's numbers: 8 rows of order + 8.
fn coef_table(book: &[i32]) -> Vec<[[i32; ORDER + 8]; 8]> {
    let order = ORDER;
    book.chunks(order * 8)
        .map(|entry| {
            let mut t = [[0; ORDER + 8]; 8];
            for j in 0..order {
                for k in 0..8 {
                    t[k][j] = entry[j * 8 + k];
                }
            }
            for k in 1..8 {
                t[k][order] = t[k - 1][order - 1];
            }
            t[0][order] = 1 << 11;
            for k in 1..8 {
                for j in k..8 {
                    t[j][k + order] = t[j - k][order];
                }
            }
            t
        })
        .collect()
}

/// vencodeframe: 16 samples (as many as there are, the rest 0) as 9 bytes.
fn encode_frame(input: &[i16], state: &mut [i32; 16], table: &[[[i32; ORDER + 8]; 8]], out: &mut Vec<u8>) {
    let order = ORDER;
    let mut buf = [0i16; 16];
    buf[..input.len()].copy_from_slice(input);
    let (llevel, ulevel) = (-8, 7);
    let mut prediction = [0i32; 16];
    let mut in_vector = [0i32; 16];
    let mut e = [0f32; 16];
    // the predictor whose errors are least
    let run = |k: usize, state: &[i32; 16], prediction: &mut [i32; 16], in_vector: &mut [i32; 16], e: &mut [f32; 16]| {
        in_vector[..order].copy_from_slice(&state[16 - order..]);
        for i in 0..8 {
            prediction[i] = inner_product(order + i, &table[k][i], in_vector);
            in_vector[i + order] = i32::from(buf[i]).wrapping_sub(prediction[i]);
            e[i] = in_vector[i + order] as f32;
        }
        for i in 0..order {
            in_vector[i] = prediction[8 - order + i].wrapping_add(in_vector[8 + i]);
        }
        for i in 0..8 {
            prediction[8 + i] = inner_product(order + i, &table[k][i], in_vector);
            in_vector[i + order] = i32::from(buf[8 + i]).wrapping_sub(prediction[8 + i]);
            e[8 + i] = in_vector[i + order] as f32;
        }
    };
    let (mut min, mut optimalp) = (1e30f32, 0);
    for k in 0..table.len() {
        run(k, state, &mut prediction, &mut in_vector, &mut e);
        let mut se = 0.0f32;
        for x in e {
            se = x.mul_add(x, se);
        }
        if se < min {
            min = se;
            optimalp = k;
        }
    }
    run(optimalp, state, &mut prediction, &mut in_vector, &mut e);
    // the errors clamped to 16 bits, and the scale that makes the largest 4 bits
    let ie: Vec<i32> = e
        .iter()
        .map(|&x| {
            let x = x.clamp(-32768.0, 32767.0);
            if x > 0.0 { (f64::from(x) + 0.5) as i32 } else { (f64::from(x) - 0.5) as i32 }
        })
        .collect();
    let mut max = 0;
    for &v in &ie {
        if f64::from(v).abs() > f64::from(max).abs() {
            max = v;
        }
    }
    let mut scale = 0;
    while scale <= 12 && !(max <= ulevel && max >= llevel) {
        max /= 2;
        scale += 1;
    }
    let save_state = *state;
    let mut ix = [0i16; 16];
    scale -= 1;
    let mut iters = 0;
    loop {
        iters += 1;
        let mut max_clip = 0;
        scale = (scale + 1).min(12);
        in_vector[..order].copy_from_slice(&save_state[16 - order..]);
        for half in 0..2 {
            if half == 1 {
                for i in 0..order {
                    in_vector[i] = state[8 - order + i];
                }
            }
            for i in 0..8 {
                let s = half * 8 + i;
                prediction[s] = inner_product(order + i, &table[optimalp][i], &in_vector);
                let se = f32::from(buf[s]) - prediction[s] as f32;
                ix[s] = qsample(se, 1 << scale);
                let cv = i32::from(ix[s].clamp(llevel as i16, ulevel as i16)) - i32::from(ix[s]);
                max_clip = max_clip.max(cv.abs());
                ix[s] = (i32::from(ix[s]) + cv) as i16;
                in_vector[i + order] = i32::from(ix[s]).wrapping_mul(1 << scale);
                state[s] = prediction[s].wrapping_add(in_vector[i + order]);
            }
        }
        if !(max_clip >= 2 && iters < 2) {
            break;
        }
    }
    out.push((scale << 4) as u8 | (optimalp & 0xF) as u8);
    for i in (0..16).step_by(2) {
        out.push(((ix[i] as u8) << 4) | (ix[i + 1] as u8 & 0xF));
    }
}

/// vadpcm_enc -c: a clip (without loops) as ADPCM with its codebook, padded to an even length.
pub fn vadpcm(samples: &[i16], book: &[i32]) -> Vec<u8> {
    let table = coef_table(book);
    let mut state = [0i32; 16];
    let mut out = vec![];
    for frame in samples.chunks(16) {
        encode_frame(frame, &mut state, &table, &mut out);
    }
    if out.len() % 2 != 0 {
        out.push(0);
    }
    out
}

/// A clip as the console's microcode plays it back (n64/rsp/audio.s): 16 samples of each 9 bytes.
pub fn decode(clip: &Encoded) -> Vec<i16> {
    decode_after(clip, [0; 2])
}

/// The same, after the two samples before it.
pub fn decode_after(clip: &Encoded, mut last: [i32; 2]) -> Vec<i16> {
    let mut out = Vec::with_capacity(clip.data.len() / 9 * 16);
    for frame in clip.data.chunks_exact(9) {
        let (scale, book) = (frame[0] >> 4, &clip.book[usize::from(frame[0] & 15) * 16..]);
        let e: Vec<i32> = frame[1..].iter().flat_map(|b| [*b as i8 >> 4, (*b << 4) as i8 >> 4]).map(|x| i32::from(x) << scale).collect();
        for e in e.chunks(8) {
            let eight: Vec<i32> = (0..8)
                .map(|i| {
                    let before = book[i] * last[0] + book[8 + i] * last[1] + (0..i).map(|j| book[8 + i - 1 - j] * e[j]).sum::<i32>();
                    ((before + (e[i] << 11)) >> 11).clamp(-32768, 32767)
                })
                .collect();
            last = [eight[6], eight[7]];
            out.extend(eight.iter().map(|&x| x as i16));
        }
    }
    out
}

pub fn encode(clip: &Clip) -> Encoded {
    let book = tabledesign(&clip.samples);
    Encoded { rate: clip.rate, data: vadpcm(&clip.samples, &book), book }
}

/// A song's two sides, with one codebook for both.
pub fn encode_sides(sides: &[Clip; 2]) -> [Encoded; 2] {
    let book = tabledesign(&[&sides[0].samples[..], &sides[1].samples[..]].concat());
    [0, 1].map(|i| Encoded { rate: sides[i].rate, data: vadpcm(&sides[i].samples, &book), book: book.clone() })
}

/// A character's voices (each CharacterSound's clips, by its name without CHAR_SOUND_, in the order they're
/// given), with the clips they name that there are: the bank's objects (after the models' in the source), their
/// ADPCM, and the CharacterSounds they're for.
pub fn bank(voices: &[(String, Vec<String>)], clips: &BTreeMap<String, Encoded>) -> (Vec<Object>, Vec<u8>, Vec<String>) {
    let (ids, count) = voice_ids();
    let (mut slots, mut kinds): (BTreeMap<usize, &str>, Vec<String>) = (BTreeMap::new(), vec![]);
    for (kind, names) in voices {
        let names: Vec<&String> = names.iter().filter(|n| clips.contains_key(*n)).collect();
        let Some(&(_, id)) = ids.iter().find(|(name, _)| name == kind) else { continue };
        if names.is_empty() {
            continue;
        }
        kinds.push(kind.clone());
        for j in 0..variants(kind) {
            slots.insert(id + j, names[j % names.len()]);
        }
    }
    if slots.is_empty() {
        return (vec![], vec![], kinds);
    }
    let object = |name: &str, global, align| Object { name: name.into(), global, align, bytes: vec![], fixups: vec![] };
    let sym = |name: String| super::gbi::Pointer::To(Target::Sym(name, 0));
    let mut objects = vec![];
    // coopdx's characters' voices' envelope and release (sound/sound_banks/26_custom_luigi.json)
    let mut envelope = object("n64_voice_envelope", false, 4);
    for (delay, arg) in [(2, 32700), (1, 32700), (32700, 29430), (-1i16, 0i16)] {
        envelope.bytes.extend(delay.to_be_bytes());
        envelope.bytes.extend(arg.to_be_bytes());
    }
    objects.push(envelope);
    let used: Vec<&str> = slots.values().copied().collect::<std::collections::BTreeSet<_>>().into_iter().collect();
    let (mut data, mut seconds) = (vec![], BTreeMap::new());
    for (i, clip) in used.iter().enumerate() {
        let a = &clips[*clip];
        let size = a.data.len();
        let end = size / 9 * 16 + size % 2 + size % 9; // its samples (assemble_sound.py's, for a sample without a loop)
        seconds.insert(*clip, end as f64 / a.rate);
        let mut book = object(&format!("n64_voice_book_{i}"), false, 8);
        book.word(ORDER as u32);
        book.word(PREDICTORS as u32);
        for v in &a.book {
            book.bytes.extend((*v as i16).to_be_bytes());
        }
        let mut lp = object(&format!("n64_voice_loop_{i}"), false, 8);
        lp.word(0);
        lp.word(end as u32);
        lp.bytes.resize(48, 0);
        let mut sample = object(&format!("n64_voice_sample_{i}"), false, 4);
        sample.bytes.extend([0, 1, 0, 0]);
        sample.word(data.len() as u32); // its place among the voices' ADPCM (the game makes it the ROM's)
        sample.pointer(&sym(lp.name.clone()));
        sample.pointer(&sym(book.name.clone()));
        sample.word((size + size % 2) as u32);
        objects.extend([book, lp, sample]);
        data.extend(&a.data);
        data.resize(data.len().next_multiple_of(16), 0);
    }
    // each id's, its clip (at its pitch: a pack's voices' is their own; tuning, as assemble_sound.py's: rate / 32000)
    for (&s, clip) in &slots {
        let i = used.iter().position(|c| c == clip).unwrap();
        let tuning: f32 = format!("{:.6}", clips[*clip].rate / 32000.0).parse().unwrap();
        let mut o = object(&format!("n64_voice_instrument_{s}"), false, 4);
        o.bytes.extend([1, 0, 127, 208]);
        o.pointer(&sym("n64_voice_envelope".into()));
        o.bytes.extend([0; 8]);
        o.pointer(&sym(format!("n64_voice_sample_{i}")));
        o.word(tuning.to_bits());
        o.bytes.extend([0; 8]);
        objects.push(o);
    }
    let mut instruments = object("n64_voice_instruments", false, 4);
    for s in 0..count {
        match slots.get(&s) {
            Some(_) => instruments.pointer(&sym(format!("n64_voice_instrument_{s}"))),
            None => instruments.word(0),
        }
    }
    let mut samples = object("n64_voice_samples", false, 4);
    for i in 0..used.len() {
        samples.pointer(&sym(format!("n64_voice_sample_{i}")));
    }
    let mut ticks = object("n64_voice_ticks", false, 4);
    let mut velocities = object("n64_voice_velocities", false, 4);
    for s in 0..count {
        let t = slots.get(&s).map_or(0, |clip| (0x7FFF).min((seconds[clip] * TICKS_PER_SECOND + 0.999) as i64 + 2));
        ticks.bytes.extend((t as u16).to_be_bytes());
        velocities.bytes.push(if slots.contains_key(&s) { 127 } else { 0 });
    }
    let mut bank = object("n64_voice_bank", true, 4);
    bank.bytes.extend([count as u8, used.len() as u8, 0, 0]);
    for name in ["n64_voice_instruments", "n64_voice_samples", "n64_voice_ticks", "n64_voice_velocities"] {
        bank.pointer(&sym(name.into()));
    }
    objects.extend([instruments, samples, ticks, velocities, bank]);
    (objects, data, kinds)
}
