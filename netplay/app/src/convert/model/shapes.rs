//! A character's shapes: the cases of its model's switches that its mod's Lua picks from, as the ball that Sonic is while he
//! spins. All of them in its body's block, his would be twice as big, for what's drawn now and then: so its body has each such
//! switch's first case alone, as without its moves, and the others are models of their own in its moves' pack, which the
//! console reads as one's first drawn (n64/src/mod_assets.c's n64_mod_shape).

use super::super::dynos::{Model, Ptr};
use super::{geo_length, geo_switch};

type Words = Vec<(u32, Option<Ptr>)>;

/// Numbers each switch that Lua picks from more than one case of, in what `m` draws (its last geo layout), by which its function
/// is named ("geo_ball_switch#0"), and leaves it its first; the others, each as a geo layout of its own: "#0:1", the switch's
/// number and the case's, and its words.
pub fn split(m: &mut Model) -> Result<Vec<(String, Words)>, String> {
    let (mut shapes, mut number) = (vec![], 0);
    let mut todo: Vec<String> = m.geos.keys().last().cloned().into_iter().collect();
    let (mut seen, mut done) = (todo.clone(), 0);
    loop {
        // each layout drawn, then each shape: its own switches' cases, and the layouts it branches to
        let words = match todo.pop() {
            Some(name) => {
                let words = cut(&name, std::mem::take(&mut m.geos[&name]), &mut number, &mut shapes)?;
                m.geos[&name] = words;
                &m.geos[&name]
            }
            None if done < shapes.len() => {
                let (name, words): (String, Words) = std::mem::take(&mut shapes[done]);
                let words = cut(&name, words, &mut number, &mut shapes)?;
                shapes[done] = (name, words);
                done += 1;
                &shapes[done - 1].1
            }
            None => return Ok(shapes),
        };
        for to in words.iter().filter_map(|w| if let Some(Ptr::To(to, _)) = &w.1 { Some(to) } else { None }) {
            if m.geos.contains_key(to) && !seen.contains(to) {
                seen.push(to.clone());
                todo.push(to.clone());
            }
        }
    }
}

/// Layout `name`'s words without those cases, which go to `shapes`.
fn cut(name: &str, mut words: Words, number: &mut u32, shapes: &mut Vec<(String, Words)>) -> Result<Words, String> {
    let short = || format!("{name}: a geo layout cut short");
    let mut i = 0;
    while i < words.len() {
        let n = geo_length(&words, i)?;
        let lua = match words.get(i + 1) {
            Some((_, Some(Ptr::Lua(f)))) if geo_switch(words[i].0 & 255) => f.clone(),
            _ => {
                i += n;
                continue;
            }
        };
        if words.get(i + n).is_none_or(|w| w.0 & 255 != 0x04) {
            i += n;
            continue;
        }
        let (mut starts, mut depth, mut j) = (vec![], 0, i + n);
        loop {
            let o = words.get(j).ok_or_else(short)?.0 & 255;
            depth += i32::from(o == 0x04) - i32::from(o == 0x05);
            if depth == 0 {
                break;
            }
            if depth == 1 && o != 0x04 && o != 0x05 {
                starts.push(j);
            }
            j += geo_length(&words, j)?;
        }
        if starts.len() > 1 {
            words[i + 1].1 = Some(Ptr::Lua(format!("{lua}#{number}")));
            starts.push(j);
            for (k, at) in starts.windows(2).enumerate().skip(1) {
                let mut own = vec![(0x0B, None), (0x04, None)];
                own.extend_from_slice(&words[at[0]..at[1]]);
                own.extend([(0x05, None), (0x01, None)]);
                shapes.push((format!("#{number}:{k}"), own));
            }
            words.drain(starts[1]..j);
            *number += 1;
        }
        i += n;
    }
    Ok(words)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_switch_s_cases_but_the_first_are_layouts_of_their_own_those_in_them_too() {
        let (open, close, end) = ((0x04, None), (0x05, None), (0x01, None));
        let dl = |list: &str| [(0x0115, None), (0, Some(Ptr::To(list.into(), 0)))];
        let switch = |f: Ptr| [(0x000E, None), (0, Some(f)), open.clone()];
        let lua = |name: &str| Ptr::Lua(name.into());
        let layout = |parts: &[&[(u32, Option<Ptr>)]]| parts.concat();
        let mut m = Model::default();
        // a layout branched to, one that nothing draws, and the top: a switch of the game's; one of Lua's of three cases, the
        // second with another in it and a branch, the third a node with what's under it; and one of a case alone
        m.geos.insert("branched".into(), layout(&[&switch(lua("mouth")), &dl("shut"), &dl("open"), &[close.clone(), (0x03, None)]]));
        m.geos.insert("unused".into(), layout(&[&switch(lua("never")), &dl("a"), &dl("b"), &[close.clone(), end.clone()]]));
        let branch = [(0x0102, None), (0, Some(Ptr::To("branched".into(), 0)))];
        let scaled = layout(&[&[(0x1D, None), (0x10000, None), open.clone()], &dl("ball"), &[close.clone()]]);
        let inner = layout(&[&[(0x0B, None), open.clone()], &switch(lua("shoes")), &dl("shoe"), &dl("boot"), &[close.clone()], &branch, &[close.clone()]]);
        let top = layout(&[
            &[(0x0B, None), open.clone()], &switch(Ptr::Func(0)), &dl("eye"), &dl("lid"), &[close.clone()],
            &switch(lua("ball")), &dl("body"), &inner, &scaled, &[close.clone()],
            &switch(lua("alone")), &dl("one"), &[close.clone()], &[close.clone(), end.clone()],
        ]);
        m.geos.insert("top".into(), top);

        let shapes = split(&mut m).unwrap();
        let whole = |words: &[(u32, Option<Ptr>)]| layout(&[&[(0x0B, None), open.clone()], words, &[close.clone(), end.clone()]]);
        assert_eq!(m.geos["top"], layout(&[
            &[(0x0B, None), open.clone()], &switch(Ptr::Func(0)), &dl("eye"), &dl("lid"), &[close.clone()],
            &switch(lua("ball#0")), &dl("body"), &[close.clone()], &switch(lua("alone")), &dl("one"), &[close.clone()], &[close.clone(), end.clone()],
        ]));
        let inner = layout(&[&[(0x0B, None), open.clone()], &switch(lua("shoes#1")), &dl("shoe"), &[close.clone()], &branch, &[close.clone()]]);
        assert_eq!(shapes, [
            ("#0:1".to_string(), whole(&inner)),
            ("#0:2".to_string(), whole(&scaled)),
            ("#1:1".to_string(), whole(&dl("boot"))),
            ("#2:1".to_string(), whole(&dl("open"))),
        ]);
        assert_eq!(m.geos["branched"], layout(&[&switch(lua("mouth#2")), &dl("shut"), &[close.clone(), (0x03, None)]]));
        assert_eq!(m.geos["unused"].len(), 9);
        assert_eq!(m.geos.keys().last().unwrap(), "top");
    }
}
