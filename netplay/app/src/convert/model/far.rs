//! A character's far model: its body as the console draws it from FAR units from the camera on, as Mario's medium
//! poly body is his (actors/mario/geo.inc.c's mario_geo_render_body), with its display lists' triangles made fewer by
//! meshoptimizer's simplifier. The players' characters are that far most of the time (in the fps test's views, 96%
//! of a player's own frames and 93% of the others'), and each triangle and vertex the RSP draws of them is time
//! taken from the frame. The app's own: the build makes none, so the packs the tests compare with its are without.

use super::super::dynos::{Ptr, Vertex};
use super::super::gbi::{Cmd, Pointer};
use super::{Converter, Slot, VERTEX_BUFFER, geo_dl_word, geo_length, vtx_at};
use indexmap::{IndexMap, IndexSet};
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};

/// From how far from the camera the far model is drawn, as Mario's medium poly body is; and the near model's
/// range's other end, and the far's, his.
const FAR: i16 = 600;
const NEAR_FROM: i16 = -2048;
const FAR_TO: i16 = 32767;
/// How many of a list's triangles the simplifier aims for (Mario's medium poly body has 27% of his).
const KEEP: f32 = 0.3;
/// How far it may move the surface, in the model's units: about a pixel from FAR units away (the console's 240
/// lines over its 45-degree view: 2.1 units there), a body drawn at a quarter of its units (its geo's scale, as
/// Mario's). Twice that (2% of the model's biggest part) made Brian's head a box with no ears.
const ERROR: f32 = 8.0;
/// A list with fewer triangles than this keeps them: a detail (eyes, a mouth, a logo), its texture mapped tightly on
/// a few vertices, which merged smeared it (Hatsune Miku's eyes went a white box), for a few points more of the
/// triangles kept.
const FEWEST: usize = 32;
/// A far model that would keep more of the triangles is none: its memory for little (one whose lists are mostly in
/// decal mode).
const WORTH: f32 = 0.8;
/// The attributes weighed besides the positions: a vertex's texture coordinates (a 64-texel texture's whole as 1),
/// and its color or normal.
const ATTRIBUTES: usize = 5;
const WEIGHTS: [f32; ATTRIBUTES] = [0.2, 0.2, 0.05, 0.05, 0.05];

fn far_name(name: &str) -> String {
    format!("{name}_far")
}

/// What a far copy of a list draws: the same commands, but its triangles' (a pointer to one with a copy, to the copy).
fn redirect(p: &Option<Ptr>, copied: &HashSet<String>) -> Option<Ptr> {
    match p {
        Some(Ptr::To(t, off)) if copied.contains(t) => Some(Ptr::To(far_name(t), *off)),
        _ => p.clone(),
    }
}

impl Converter {
    /// Whether list name draws triangles, or calls one that does.
    fn draws(&self, name: &str, memo: &mut HashMap<String, bool>, depth: usize) -> Result<bool, String> {
        if let Some(&d) = memo.get(name) {
            return Ok(d);
        }
        if depth > super::DEEPEST {
            return Err(format!("{name}: display lists calling one another in a loop"));
        }
        let mut d = false;
        for c in &self.cmds[name] {
            match c {
                Cmd::Tri(_) => d = true,
                Cmd::Dl { ptr: Pointer::Read(Some(Ptr::To(t, _))), .. } if self.cmds.contains_key(t) => d |= self.draws(t, memo, depth + 1)?,
                _ => {}
            }
        }
        memo.insert(name.to_string(), d);
        Ok(d)
    }

    /// The places in geo layout g drawn under each switch's first case (a Mario standing, his cap on, his eyes open:
    /// what's drawn most of the time), of its display lists and its branches, in marks (by layout); and those in the
    /// layouts it branches to, walked whatever case they're under, as a switch's cases are the nodes made under it.
    /// levels: each level opened, under a switch or not, and its nodes so far.
    fn first_places(&self, g: &str, levels: &mut Vec<(bool, u32)>, marks: &mut IndexMap<String, BTreeSet<usize>>, depth: usize) -> Result<(), String> {
        if depth > super::DEEPEST {
            return Err(format!("{g}: geo layouts branching to one another in a loop"));
        }
        marks.entry(g.to_string()).or_default();
        let words = &self.geos[g];
        let (mut i, mut opens) = (0, false);
        while i < words.len() {
            let (op, b) = (words[i].0 & 255, (words[i].0 >> 8) & 255);
            match op {
                0x04 => levels.push((std::mem::take(&mut opens), 0)),
                0x05 => {
                    levels.pop().ok_or_else(|| format!("{g}: a node closed that wasn't opened"))?;
                }
                0x01 | 0x03 => return Ok(()),
                0x00 | 0x02 => {
                    // the nodes it makes the next of this level's: a switch's first if it has none yet
                    let first = levels.iter().rev().enumerate().all(|(k, &(switch, n))| !switch || n == u32::from(k != 0));
                    if let Some((_, Some(Ptr::To(t, _)))) = words.get(i + 1)
                        && self.geos.contains_key(t)
                    {
                        if first {
                            marks[g].insert(i + 1);
                        }
                        self.first_places(t, levels, marks, depth + 1)?;
                    }
                    if op == 0x02 && b == 0 {
                        return Ok(());
                    }
                }
                _ => {
                    // all but a view's, a node's flags and no-ops are nodes
                    if !matches!(op, 0x06 | 0x07 | 0x1A | 0x1E | 0x1F) {
                        if let Some(level) = levels.last_mut() {
                            level.1 += 1;
                        }
                        opens = super::geo_switch(op);
                    }
                    if levels.iter().all(|&(switch, n)| !switch || n == 1)
                        && let Some(k) = geo_dl_word(op, b)
                        && matches!(words.get(i + k), Some((_, Some(Ptr::To(..)))))
                    {
                        marks[g].insert(i + k);
                    }
                }
            }
            i += geo_length(words, i)?;
        }
        Ok(())
    }

    /// The body's far model: a far copy of each list its geo layouts draw under their switches' first cases (or those
    /// call) that draws triangles, drawing fewer, but of those drawn on others in decal mode and those they lie on,
    /// which would no longer lie on them; far copies of the layouts branched to there, drawing the far lists there;
    /// and the top layout's contents drawn up close, or from FAR its far copy. A switch's other cases (eyes blinking,
    /// a metal cap) draw the near model's lists from afar too, as its lists are copied once a case: a mod's eyes'
    /// cases are often a whole head each. Its triangles, the copied lists' and their copies'.
    pub fn far_body(&mut self) -> Result<(usize, usize), String> {
        let top = self.tops.get_index(0).map(|(t, _)| t.clone()).ok_or("no geo layout")?;
        let mut marks: IndexMap<String, BTreeSet<usize>> = IndexMap::new();
        self.first_places(&top, &mut vec![], &mut marks, 0)?;
        // the lists drawn there, and the layouts branched to there
        let (mut lists, mut geos) = (IndexSet::new(), IndexSet::new());
        for (g, places) in &marks {
            for &i in places {
                if let Some((_, Some(Ptr::To(t, _)))) = self.geos[g].get(i) {
                    if self.cmds.contains_key(t) {
                        lists.insert(t.clone());
                    } else if self.geos.contains_key(t) {
                        geos.insert(t.clone());
                    }
                }
            }
        }
        let mut memo = HashMap::new();
        for l in &lists {
            self.draws(l, &mut memo, 0)?;
        }
        let copied: HashSet<String> =
            self.cmds.keys().filter(|n| memo.get(*n) == Some(&true) && !self.decal_lists.contains(*n)).cloned().collect();
        for name in copied.iter().chain(&geos) {
            let f = far_name(name);
            if self.cmds.contains_key(&f) || self.geos.contains_key(&f) || self.vertices.contains_key(&far_name(&format!("{name}_vtx"))) {
                return Err(format!("{name} has a far copy's name already"));
            }
        }
        let (mut near, mut far) = (0, 0);
        let mut made = vec![];
        for name in self.cmds.keys().filter(|n| copied.contains(*n)) {
            let (cmds, array, n, f) = self.far_list(name, &copied)?;
            (near, far) = (near + n, far + f);
            made.push((name.clone(), cmds, array));
        }
        // (those left as they are drawn by both)
        let whole: usize = self
            .cmds
            .iter()
            .filter(|(n, _)| memo.get(*n) == Some(&true) && !copied.contains(*n))
            .flat_map(|(_, cmds)| cmds.iter().map(|c| if let Cmd::Tri(t) = c { t.len() } else { 0 }))
            .sum();
        let (near, far) = (near + whole, far + whole);
        if far as f32 > near as f32 * WORTH {
            return Err(format!("it would keep {}% of its triangles", far * 100 / near.max(1)));
        }
        for (name, cmds, array) in made {
            let f = far_name(&name);
            self.inherited.insert(f.clone(), self.inherited[&name].clone());
            if let Some(&k) = self.keep.get(&name) {
                self.keep.insert(f.clone(), k);
            }
            if !array.is_empty() {
                self.vertices.insert(far_name(&format!("{name}_vtx")), array);
            }
            self.cmds.insert(f, cmds);
        }
        // a layout's far copy: its places under first cases drawing the far lists and layouts
        let all: HashSet<String> = copied.iter().chain(&geos).cloned().collect();
        let far_words = |g: &str, words: &[(u32, Option<Ptr>)], from: usize| -> Vec<(u32, Option<Ptr>)> {
            words
                .iter()
                .enumerate()
                .map(|(i, (w, p))| (*w, if marks[g].contains(&(from + i)) { redirect(p, &all) } else { p.clone() }))
                .collect()
        };
        for g in &geos {
            let words = far_words(g, &self.geos[g], 0);
            self.geos.insert(far_name(g), words);
        }
        // the top layout's contents (between its node's open and close) drawn in either range
        let words = self.geos[&top].clone();
        let n = words.len();
        let op = |w: &(u32, Option<Ptr>)| w.0 & 255;
        if n < 4 || op(&words[0]) != 0x0B || op(&words[1]) != 0x04 || op(&words[n - 2]) != 0x05 || op(&words[n - 1]) != 0x01 {
            return Err(format!("{top}: a top geo layout but a node's start, open and close and an end"));
        }
        let inner = &words[2..n - 2];
        let (mut depth, mut i) = (0, 0);
        while i < inner.len() {
            match op(&inner[i]) {
                0x04 => depth += 1,
                0x05 if depth == 0 => return Err(format!("{top}: its node closed before its end")),
                0x05 => depth -= 1,
                0x01 | 0x03 => return Err(format!("{top}: an end or return before its end")),
                _ => {}
            }
            i += geo_length(inner, i)?;
        }
        if depth != 0 {
            return Err(format!("{top}: nodes opened that aren't closed"));
        }
        let range = |from: i16, to: i16| [(0x0D, None), (u32::from(from as u16) | u32::from(to as u16) << 16, None), (0x04, None)];
        let mut wrapped = words[..2].to_vec();
        wrapped.extend(range(NEAR_FROM, FAR));
        wrapped.extend(inner.iter().cloned());
        wrapped.push((0x05, None));
        wrapped.extend(range(FAR, FAR_TO));
        wrapped.extend(far_words(&top, inner, 2));
        wrapped.push((0x05, None));
        wrapped.extend(words[n - 2..].iter().cloned());
        self.geos.insert(top, wrapped);
        Ok((near, far))
    }

    /// List name's far copy, and its triangles and the copy's: its commands, but each run of vertex loads and
    /// triangles (between two others) drawn with the run's simplified triangles, loaded in batches as many as the
    /// buffer holds; those that read slots a parent's list left (pinned) as they are, and the vertices they read
    /// where they are; its last vertices loaded again at its end, where a child's list reads them (keep); and its
    /// calls to lists with a far copy calling the copy.
    fn far_list(&self, name: &str, copied: &HashSet<String>) -> Result<(Vec<Cmd>, Vec<Vertex>, usize, usize), String> {
        let cmds = &self.cmds[name];
        let pinned = &self.inherited[name];
        let base = pinned.iter().max().map_or(0, |m| m + 1);
        if VERTEX_BUFFER - base < 3 {
            return Err(format!("{name}: its parent's vertices leave no room in the buffer"));
        }
        let mut slots: HashMap<i64, Slot> = pinned.iter().map(|&v| (v, Slot::Pinned(v))).collect();
        let mut last: BTreeMap<i64, (String, i64)> = BTreeMap::new();
        let (mut tris, mut run, mut in_run) = (vec![], 0, false);
        for c in cmds {
            match c {
                Cmd::Vtx { ptr, n, v0 } => {
                    let (a, i) = vtx_at(ptr).ok_or_else(|| format!("{name}: a vertex load of no vertex array"))?;
                    for k in 0..*n {
                        slots.insert(v0 + k, Slot::At(a.clone(), i + k));
                        last.insert(v0 + k, (a.clone(), i + k));
                    }
                    in_run = true;
                }
                Cmd::Tri(ts) => {
                    for t in ts {
                        let read = |v: &i64| slots.get(v).cloned().ok_or_else(|| format!("{name}: a triangle of slot {v}, which nothing loads"));
                        tris.push((run, [read(&t[0])?, read(&t[1])?, read(&t[2])?]));
                    }
                    in_run = true;
                }
                _ if in_run => (run, in_run) = (run + 1, false),
                _ => {}
            }
        }
        let near = tris.len();
        let (kept, free): (Vec<_>, Vec<_>) = tris.into_iter().partition(|(_, t)| t.iter().any(|s| matches!(s, Slot::Pinned(_))));
        // each run's vertices its own (a material's): one place in two runs' a seam, which the simplifier keeps; and in
        // a run, the copies of a vertex (a file has one for each load of it) one, as the triangles around it are joined
        let mut first: HashMap<(usize, Vertex), Slot> = HashMap::new();
        let mut one = |r: usize, s: &Slot| -> Result<(usize, Slot), String> {
            Ok(match s {
                Slot::At(a, i) => (r, first.entry((r, *self.vertex(a, *i)?)).or_insert_with(|| s.clone()).clone()),
                pinned => (r, pinned.clone()),
            })
        };
        let mut index: IndexMap<(usize, Slot), u32> = IndexMap::new();
        let mut indices = vec![];
        for (r, t) in &free {
            for s in t {
                let n = index.len() as u32;
                indices.push(*index.entry(one(*r, s)?).or_insert(n));
            }
        }
        let mut locked = HashSet::new();
        for (r, t) in &kept {
            for s in t {
                locked.insert(one(*r, s)?);
            }
        }
        let simplified = if free.len() < FEWEST {
            indices
        } else {
            let (mut positions, mut attributes) = (vec![], vec![]);
            for (_, s) in index.keys() {
                let Slot::At(a, i) = s else { unreachable!("a pinned vertex among those simplified") };
                let v = self.vertex(a, *i)?;
                positions.push(v.pos.map(|x| x as f32));
                attributes.extend(v.st.map(|x| f32::from(x) / 2048.0));
                attributes.extend(v.color[..3].iter().map(|&x| f32::from(x) / 255.0));
            }
            let locks: Vec<bool> = index.keys().map(|k| locked.contains(k)).collect();
            let target = ((free.len() as f32 * KEEP) as usize).max(1) * 3;
            meshopt::simplify_with_attributes_and_locks_decoder(
                &indices,
                &positions,
                &attributes,
                &WEIGHTS,
                ATTRIBUTES * 4,
                &locks,
                target,
                ERROR,
                meshopt::SimplifyOptions::ErrorAbsolute,
                None,
            )
        };
        let keys: Vec<&(usize, Slot)> = index.keys().collect();
        let mut runs: Vec<Vec<[Slot; 3]>> = vec![vec![]; run + 1];
        for (r, t) in kept {
            runs[r].push(t);
        }
        for t in simplified.chunks(3) {
            let (r, _) = keys[t[0] as usize];
            if t.iter().any(|&v| keys[v as usize].0 != *r) {
                return Err(format!("{name}: a simplified triangle of two runs' vertices"));
            }
            runs[*r].push(std::array::from_fn(|k| keys[t[k] as usize].1.clone()));
        }
        let far = runs.iter().map(Vec::len).sum();
        let (mut out, mut array, mut run, mut in_run, mut loaded) = (vec![], vec![], 0, false, false);
        for c in cmds {
            match c {
                Cmd::Vtx { .. } | Cmd::Tri(_) => in_run = true,
                _ => {
                    if in_run {
                        self.batches(&runs[run], &mut out, base, &far_name(&format!("{name}_vtx")), &mut array)?;
                        (run, in_run, loaded) = (run + 1, false, true);
                    }
                    match c {
                        Cmd::Dl { ptr: Pointer::Read(p @ Some(Ptr::To(t, _))), raw, branch } => {
                            // a list it calls reading what it loaded would read others, loaded anew
                            if loaded && self.inherited.get(t).is_some_and(|s| !s.is_empty()) {
                                return Err(format!("{name}: calls {t}, which reads vertices it loaded"));
                            }
                            out.push(Cmd::Dl { ptr: Pointer::Read(redirect(p, copied)), raw: *raw, branch: *branch });
                        }
                        Cmd::End => {
                            if let Some(&keep) = self.keep.get(name) {
                                out.extend(reload(&last, keep));
                            }
                            out.push(Cmd::End);
                        }
                        c => out.push(c.clone()),
                    }
                }
            }
        }
        if in_run {
            self.batches(&runs[run], &mut out, base, &far_name(&format!("{name}_vtx")), &mut array)?;
        }
        Ok((out, array, near, far))
    }

    /// A run's triangles drawn in batches, each of as many as the buffer holds the vertices of after the pinned
    /// slots (from base): each batch's vertices put in the list's own array (array, named name) in the order it
    /// loads them, so it loads them at once, as a far list's vertices are a few of many in the file's arrays.
    fn batches(&self, tris: &[[Slot; 3]], out: &mut Vec<Cmd>, base: i64, name: &str, array: &mut Vec<Vertex>) -> Result<(), String> {
        let room = (VERTEX_BUFFER - base) as usize;
        let mut i = 0;
        while i < tris.len() {
            let mut slot: IndexMap<&Slot, i64> = IndexMap::new();
            let mut j = i;
            while j < tris.len() {
                let new: HashSet<&Slot> = tris[j].iter().filter(|s| matches!(s, Slot::At(..)) && !slot.contains_key(s)).collect();
                if slot.len() + new.len() > room {
                    break;
                }
                for s in tris[j].iter().filter(|s| matches!(s, Slot::At(..))) {
                    let n = base + slot.len() as i64;
                    slot.entry(s).or_insert(n);
                }
                j += 1;
            }
            if !slot.is_empty() {
                out.push(Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(name.to_string(), array.len() as u32))), n: slot.len() as i64, v0: base });
                for s in slot.keys() {
                    let Slot::At(a, k) = s else { unreachable!() };
                    array.push(*self.vertex(a, *k)?);
                }
            }
            let ts: Vec<[i64; 3]> = tris[i..j]
                .iter()
                .map(|t| std::array::from_fn(|k| match &t[k] {
                    Slot::Pinned(p) => *p,
                    s => slot[s],
                }))
                .collect();
            out.extend(ts.chunks(2).map(|p| Cmd::Tri(p.to_vec())));
            i = j;
        }
        Ok(())
    }
}

/// The loads that put the vertices last loaded in slots 0 to keep there again (batch_vertices' at a list's end).
fn reload(last: &BTreeMap<i64, (String, i64)>, keep: i64) -> Vec<Cmd> {
    let mut runs: Vec<(String, i64, i64, i64)> = vec![];
    for (&v, (a, i)) in last.range(0..=keep) {
        match runs.last_mut() {
            Some(r) if r.0 == *a && r.1 + r.2 == *i && r.3 + r.2 == v => r.2 += 1,
            _ => runs.push((a.clone(), *i, 1, v)),
        }
    }
    runs.into_iter().map(|(a, i, k, at)| Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(a, i as u32))), n: k, v0: at }).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn vertex(x: i64, y: i64) -> Vertex {
        Vertex { pos: [x * 100, y * 100, 0], flag: 0, st: [(x * 256) as i16, (y * 256) as i16], color: [0, 0, 127, 255] }
    }

    fn load(array: &str, at: u32, n: i64, v0: i64) -> Cmd {
        Cmd::Vtx { ptr: Pointer::Read(Some(Ptr::To(array.into(), at))), n, v0 }
    }

    /// The slots each triangle of cmds reads, and the vertices it finds there (pinned: None), a slot not loaded or
    /// pinned an error; and the lowest slot it loads.
    fn drawn(c: &Converter, cmds: &[Cmd], pinned: &[i64]) -> (Vec<[Option<Vertex>; 3]>, i64) {
        let (mut slots, mut tris, mut lowest) = (HashMap::new(), vec![], i64::MAX);
        for cmd in cmds {
            match cmd {
                Cmd::Vtx { ptr, n, v0 } => {
                    let (a, i) = vtx_at(ptr).unwrap();
                    for k in 0..*n {
                        slots.insert(v0 + k, *c.vertex(&a, i + k).unwrap());
                    }
                    lowest = lowest.min(*v0);
                }
                Cmd::Tri(ts) => {
                    for t in ts {
                        tris.push(t.map(|v| if pinned.contains(&v) { None } else { Some(*slots.get(&v).expect("a slot not loaded")) }));
                    }
                }
                _ => {}
            }
        }
        (tris, lowest)
    }

    /// On a Mac's processor too, whose C++ isn't let fuse two steps of its math into one (netplay/.cargo/config.toml): some characters' far models
    /// were others there than on Intel's, and so their packs. Sloping sheets of 24 by 24 points, some of them bumps: where most of a sheet is as flat as
    /// the rest, it's the last digit that says what goes first.
    #[test]
    fn a_far_model_is_the_same_on_every_system() {
        const N: u32 = 24;
        let square = |i: u32| [i, i + 1, i + N + 1, i, i + N + 1, i + N];
        let indices: Vec<u32> = (0..N * (N - 1)).filter(|i| i % N != N - 1).flat_map(square).collect();
        let mut left = vec![];
        for sheet in 1..=16 {
            let slope = sheet as f32 * 0.37;
            let at = |i: u32| ((i % N) as f32 * 10.0, (i / N) as f32 * 10.0);
            let point = |i: u32| [at(i).0, at(i).1, at(i).0 * slope + at(i).1 * 0.21 + if i % 37 == 5 { 9.0 } else { 0.0 }];
            let positions: Vec<[f32; 3]> = (0..N * N).map(point).collect();
            let attributes: Vec<f32> = (0..N * N).flat_map(|i| [at(i).0 / 32.0, at(i).1 / 32.0, 0.3, 0.7, slope / 6.0]).collect();
            left.extend(meshopt::simplify_with_attributes_and_locks_decoder(
                &indices,
                &positions,
                &attributes,
                &WEIGHTS,
                ATTRIBUTES * 4,
                &vec![false; positions.len()],
                indices.len() / 4,
                ERROR,
                meshopt::SimplifyOptions::ErrorAbsolute,
                None,
            ));
        }
        let bytes: Vec<u8> = left.iter().flat_map(|i| i.to_be_bytes()).collect();
        assert_eq!(format!("{} of {}, {:08x}", left.len(), 16 * indices.len(), crate::packs::crc32(&[&bytes])), "12708 of 50784, 457b179d");
    }

    #[test]
    fn a_far_list_draws_fewer_triangles_and_leaves_what_its_parent_and_child_read() {
        // a flat grid of 6 by 6 squares, its points each twice in the array (a file's copy for each load of it): its
        // upper half drawn from the first copies, its lower from the second, after its parent's slots 0 and 1, which a
        // triangle reads; and its slots 2 and 3 read by a child
        let mut c = Converter::default();
        let points: Vec<Vertex> = (0..49).map(|p| vertex(p % 7, p / 7)).collect();
        c.vertices.insert("grid".into(), points.iter().chain(&points).copied().collect());
        let square = |x: i64, y: i64, at: i64| {
            let p = |x: i64, y: i64| 2 + (y - at) * 7 + x;
            vec![[p(x, y), p(x + 1, y), p(x + 1, y + 1)], [p(x, y), p(x + 1, y + 1), p(x, y + 1)]]
        };
        let mut cmds = vec![load("grid", 0, 28, 2), Cmd::Tri(vec![[0, 1, 2]])];
        for y in 0..3 {
            for x in 0..6 {
                cmds.push(Cmd::Tri(square(x, y, 0)));
            }
        }
        cmds.push(Cmd::PipeSync);
        cmds.push(load("grid", 49 + 21, 28, 2));
        for y in 3..6 {
            for x in 0..6 {
                cmds.push(Cmd::Tri(square(x, y, 3)));
            }
        }
        cmds.push(Cmd::End);
        c.cmds.insert("list".into(), cmds.clone());
        c.inherited.insert("list".into(), BTreeSet::from([0, 1]));
        c.keep.insert("list".into(), 3);

        let (out, array, near, far) = c.far_list("list", &HashSet::new()).unwrap();
        assert_eq!(near, 73);
        assert!(far < 30, "{far} triangles");
        c.vertices.insert(far_name("list_vtx"), array);
        let (tris, lowest) = drawn(&c, &out, &[0, 1]);
        assert_eq!(tris.len(), far);
        // the parent's slots read where they were, never loaded over
        assert!(tris.contains(&[None, None, Some(points[0])]));
        assert_eq!(lowest, 2);
        // the vertices the child reads loaded again at the end, as the near list leaves them
        let end = out.len() - 1;
        assert_eq!((&out[end - 1], &out[end]), (&load("grid", 70, 2, 2), &Cmd::End));
        assert!(out.contains(&Cmd::PipeSync));
    }

    #[test]
    fn a_body_is_drawn_up_close_or_far_its_switches_first_cases_from_their_far_copies() {
        // each case a flat grid of 6 by 6 squares, which the far model draws with fewer
        let mut c = Converter::default();
        c.vertices.insert("v".into(), (0..49).map(|p| vertex(p % 7, p / 7)).collect());
        let mut grid = vec![load("v", 0, 49, 0)];
        for p in (0..42).filter(|p| p % 7 != 6) {
            grid.push(Cmd::Tri(vec![[p, p + 1, p + 8], [p, p + 8, p + 7]]));
        }
        grid.push(Cmd::End);
        for list in ["a", "b"] {
            c.cmds.insert(list.into(), grid.clone());
            c.inherited.insert(list.into(), BTreeSet::new());
        }
        let dl = |list: &str| [(0x0115, None), (0, Some(Ptr::To(list.into(), 0)))];
        let (open, close) = ((0x04, None), (0x05, None));
        let mut top = vec![(0x0B, None), open.clone(), (0x0002_000E, Some(Ptr::Func(0))), (0, None), open.clone()];
        top.extend(dl("a"));
        top.extend(dl("b"));
        top.extend([close.clone(), close.clone(), (0x01, None)]);
        c.geos.insert("top".into(), top.clone());
        c.tops.insert("top".into(), "body".into());

        c.far_body().unwrap();
        // a GEO_RENDER_RANGE(-2048, 600) of the switch's lists, and a GEO_RENDER_RANGE(600, 32767) of its first case's
        // far copy and the rest as they were
        let range = |from: i16, to: i16| [(0x0D, None), (u32::from(from as u16) | u32::from(to as u16) << 16, None), open.clone()];
        let mut wrapped = top[..2].to_vec();
        wrapped.extend(range(-2048, 600));
        wrapped.extend(top[2..top.len() - 2].iter().cloned());
        wrapped.push(close.clone());
        wrapped.extend(range(600, 32767));
        wrapped.extend(top[2..5].iter().cloned());
        wrapped.extend(dl("a_far"));
        wrapped.extend(dl("b"));
        wrapped.push(close.clone());
        wrapped.push(close.clone());
        wrapped.extend(top[top.len() - 2..].iter().cloned());
        assert_eq!(c.geos["top"], wrapped);
        assert!(c.cmds.contains_key("a_far") && !c.cmds.contains_key("b_far"));
    }
}
