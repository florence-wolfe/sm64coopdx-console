//! Sines and cosines that are the same on every system. A guest's app knows a mod for the host's by its pack's checksum (sync.rs's own_pack), so every
//! system has to make the same of the same file. But the Ogg Vorbis decoder (lewton) makes its tables with the C library's sinf and cosf, whose last
//! digits are each system's own: over a song some samples came out one apart, others on Windows, on Linux and on a Mac. So the app has those functions
//! itself, which the linker takes before the system's, of additions, multiplications and divisions alone, which every processor does alike.

use std::f64::consts::FRAC_PI_2;

/// An angle's sine and cosine: those of what's left of it without its quarter turns, by their series, to where a term is below a double's last digit.
pub fn sin_cos(x: f64) -> (f64, f64) {
    let quarters = (x / FRAC_PI_2).round();
    let r = x - quarters * FRAC_PI_2;
    let series = |first: f64, from: u32| {
        (from..from + 18).step_by(2).fold((first, first), |(sum, term), k| {
            let term = term * -(r * r) / f64::from(k * (k + 1));
            (sum + term, term)
        })
    };
    let ((s, _), (c, _)) = (series(r, 2), series(1.0, 1));
    match quarters.rem_euclid(4.0) as i32 {
        0 => (s, c),
        1 => (c, -s),
        2 => (-s, -c),
        _ => (-c, s),
    }
}

#[unsafe(no_mangle)]
extern "C" fn sinf(x: f32) -> f32 {
    sin_cos(x.into()).0 as f32
}

#[unsafe(no_mangle)]
extern "C" fn cosf(x: f32) -> f32 {
    sin_cos(x.into()).1 as f32
}

/// What the compiler has in place of the two for one angle, on Linux and on a Mac.
#[cfg(target_os = "linux")]
#[unsafe(no_mangle)]
unsafe extern "C" fn sincosf(x: f32, sin: *mut f32, cos: *mut f32) {
    let (s, c) = sin_cos(x.into());
    unsafe { (*sin, *cos) = (s as f32, c as f32) };
}
#[cfg(target_vendor = "apple")]
#[repr(C)]
struct SinCos(f32, f32);
#[cfg(target_vendor = "apple")]
#[unsafe(no_mangle)]
extern "C" fn __sincosf_stret(x: f32) -> SinCos {
    let (s, c) = sin_cos(x.into());
    SinCos(s as f32, c as f32)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::hint::black_box;

    /// They're right, and they're what everything here has for the C library's: each alone, and both of an angle.
    #[test]
    fn everything_has_these_sines() {
        for i in -20000..20000 {
            let x = black_box(i as f32 * 0.01);
            let (s, c) = sin_cos(x.into());
            let exact = f64::from(x).sin_cos();
            assert!((s - exact.0).abs() < 1e-13 && (c - exact.1).abs() < 1e-13, "{x}: {s} and {c}, not {exact:?}");
            assert_eq!((x.sin().to_bits(), x.sin_cos().1.to_bits()), ((s as f32).to_bits(), (c as f32).to_bits()), "both of {x}");
        }
        for i in 0..20000 {
            let (a, b) = (black_box(i as f32 * 0.003), black_box(i as f32 * 0.007));
            assert_eq!(a.sin().to_bits(), (sin_cos(a.into()).0 as f32).to_bits(), "the sine of {a}");
            assert_eq!(b.cos().to_bits(), (sin_cos(b.into()).1 as f32).to_bits(), "the cosine of {b}");
        }
    }
}
