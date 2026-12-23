//! Which of a mod's functions only draw: all they do that's there after them is what they have the HUD's functions draw,
//! and they return nothing. The console needn't run one each frame for its picture: it draws what it drew again, for
//! a few frames (n64/src/draws.c), and nothing else of the game is any different. A scoreboard is one, and is most of
//! what some mods take of a frame.
//!
//! Each function is followed through all its paths, and into each function it calls, with what each of its values can be:
//! data (numbers, strings, what's read from the game's and the mod's tables), a table made since it was called, or a
//! function, a script's or the console's. One that writes to anything but those tables and its own variables doesn't only
//! draw, nor does one that calls what isn't known: whatever isn't sure is taken for not. What it takes for granted, that
//! the globals it calls are what the scripts or the console made them, the console looks at as it runs.

use super::luac::{Constant, Function, Instruction, Op, Rk, rk};
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet, VecDeque};

/// A function of the scripts': its script's number, and its own in it (depth first, as lua_c.rs has them).
pub type Id = (usize, usize);

/// A global (or its field: math.floor), which a function that only draws calls: the scripts' function it is, None: the
/// console's.
#[derive(Clone, Debug, PartialEq)]
pub struct Assumed {
    pub name: String,
    pub field: Option<String>,
    pub function: Option<Id>,
}

/// The functions of `scripts` (in the order they're loaded, coopdx's own first) that only draw, and are worth it, each
/// with what it takes for granted.
pub fn find(scripts: &[&Function]) -> HashMap<Id, Vec<Assumed>> {
    let program = Program::of(scripts);
    let mut found = HashMap::new();
    for (at, p) in program.protos.iter().enumerate() {
        let returns = p.f.code.iter().any(|i| i.op() == Op::TailCall || i.op() == Op::Return && i.b() != 1);
        if p.n == 0 || returns || p.f.vararg {
            continue; // (a script's own, or one whose caller has something of it)
        }
        if let Some(run) = Run::of(&program, at).ok().filter(|r| r.draws && r.weight() >= WORTH) {
            let assumed = run.assumed.into_iter().map(|((name, field), function)| Assumed { name, field, function }).collect();
            found.insert((p.script, p.n), assumed);
        }
    }
    found
}

/// One with fewer instructions than this, in all it calls, isn't: what's kept of it takes time too.
const WORTH: usize = 60;
/// Steps after which a function isn't followed any more, and calls inside calls.
const STEPS: usize = 200_000;
const DEPTH: usize = 24;

/// What a value can be: any of these.
type Value = BTreeSet<Atom>;

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
enum Atom {
    /// nil, a boolean, a number or a string
    Plain,
    /// anything that was there before: read, not written to or called (or data as above)
    Outside,
    /// an argument of the function looked at, the same
    Argument,
    /// a table made since, by its place in Run::tables
    Table(usize),
    /// a script's function, and the call that made it (NO_CALL: it was there before)
    Function(usize, usize),
    /// one of the console's
    Console(Does),
    /// a library's table: "math"
    Library(&'static str),
}

const NO_CALL: usize = usize::MAX;

/// What one of the console's functions does.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
enum Does {
    /// only returns something, data
    Reads,
    /// string.gsub, which calls a function it's given
    Replaces,
    /// draws, or sets what's drawn with next (n64/src/draws.c keeps each of these)
    Draws,
    /// writes to its first argument, and returns it: vec3f_copy
    Writes,
    /// table.insert, table.remove, table.sort, table.unpack, select, pairs, ipairs, and what those two go on with
    Inserts,
    Removes,
    Sorts,
    Unpacks,
    Selects,
    Pairs,
    Next,
    /// string.gmatch, which returns one that reads
    Matches,
}

/// The console's functions that only read, and those that draw (n64/tools/lua_functions.txt has all it has). One not here
/// is taken for one that does something.
const READS: &[&str] = &[
    "approach_f32", "approach_f32_asymptotic", "approach_f32_symmetric", "approach_s16_asymptotic", "atan2s", "audio_stream_get_volume",
    "calculate_pitch", "calculate_yaw", "camera_config_is_free_cam_enabled", "camera_config_is_mouse_look_enabled", "clock_elapsed_f64",
    "coss", "degrees_to_sm64", "dist_between_object_and_point", "dist_between_objects", "djui_attempting_to_open_playerlist",
    "djui_hud_get_color", "djui_hud_get_filter", "djui_hud_get_font", "djui_hud_get_raw_mouse_x", "djui_hud_get_raw_mouse_y",
    "djui_hud_get_resolution", "djui_hud_get_rotation", "djui_hud_get_screen_height", "djui_hud_get_screen_width",
    "djui_hud_measure_text", "djui_is_playerlist_open", "get_active_mod", "get_behavior_name_from_id",
    "get_current_background_music_default_volume", "get_date_and_time", "get_dialog_id", "get_global_timer", "get_level_course_num",
    "get_level_name", "get_level_name_ascii", "get_local_discord_id", "get_texture_info", "get_time", "get_uncolored_string",
    "get_volume_level", "get_water_level", "is_player_active", "nearest_mario_state_to_object", "network_get_player_text_color_string",
    "network_global_index_from_local", "network_is_moderator", "network_is_server", "network_local_index_from_global",
    "obj_check_hitbox_overlap", "obj_get_first", "obj_get_first_with_behavior_id", "obj_get_nearest_object_with_behavior_id",
    "obj_get_next", "obj_get_next_with_same_behavior_id", "obj_has_behavior_id", "save_file_get_flags", "sequence_player_get_tempo",
    "n64_font_get", "n64_font_measure", "sins", "sm64_to_radians", "smlua_level_util_get_info_from_short_name", "vec3f_dist", "vec3f_hdist",
    // Lua's own
    "rawequal", "rawlen", "tonumber", "tostring", "type",
];
const DRAWS: &[&str] = &[
    "djui_hud_print_text", "djui_hud_print_text_interpolated", "djui_hud_render_rect", "djui_hud_render_rect_interpolated",
    "djui_hud_render_texture", "djui_hud_render_texture_interpolated", "djui_hud_render_texture_tile",
    "djui_hud_render_texture_tile_interpolated", "djui_hud_reset_color", "djui_hud_set_color", "djui_hud_set_filter",
    "djui_hud_set_font", "djui_hud_set_resolution", "djui_hud_set_rotation", "djui_hud_set_rotation_interpolated", "n64_font_print",
    "n64_font_print_interpolated", "n64_font_set",
];
const LIBRARIES: &[(&str, &[&str])] = &[
    ("math", &["abs", "ceil", "cos", "deg", "exp", "floor", "fmod", "log", "max", "min", "modf", "pow", "rad", "sin", "sqrt", "tan", "tointeger", "type", "ult"]),
    ("string", &["byte", "char", "find", "format", "len", "lower", "match", "rep", "reverse", "sub", "upper"]),
    ("table", &["concat"]),
];

/// What a global of the console's does, or a library's field; None: something else.
fn console(name: &str) -> Option<Does> {
    match name {
        "vec3f_add" | "vec3f_copy" | "vec3f_sub" => Some(Does::Writes),
        "select" => Some(Does::Selects),
        "pairs" | "ipairs" => Some(Does::Pairs),
        "next" => Some(Does::Next),
        "unpack" => Some(Does::Unpacks),
        _ if READS.contains(&name) => Some(Does::Reads),
        _ if DRAWS.contains(&name) => Some(Does::Draws),
        _ => None,
    }
}
fn library(name: &str, field: &str) -> Option<Does> {
    match (name, field) {
        ("table", "insert") => Some(Does::Inserts),
        ("table", "remove") => Some(Does::Removes),
        ("table", "sort") => Some(Does::Sorts),
        ("table", "unpack") => Some(Does::Unpacks),
        ("string", "gmatch") => Some(Does::Matches),
        ("string", "gsub") => Some(Does::Replaces),
        _ => LIBRARIES.iter().find(|(l, fields)| *l == name && fields.contains(&field)).map(|_| Does::Reads),
    }
}

struct Proto<'a> {
    f: &'a Function,
    script: usize,
    n: usize,
    /// the one that makes it, and where
    maker: Option<(usize, usize)>,
    made: Vec<usize>,
    /// which of its upvalues is its script's _ENV
    env: Option<u32>,
}

/// All of the scripts' functions, and what they make of the globals.
struct Program<'a> {
    protos: Vec<Proto<'a>>,
    /// each global that's assigned: once each time, what it's given
    globals: HashMap<&'a [u8], Vec<Given<'a>>>,
    /// and each field of a global
    fields: HashMap<(&'a [u8], &'a [u8]), Vec<Given<'a>>>,
    /// the names by which any table is given a function
    methods: HashSet<&'a [u8]>,
    /// the variables a function other than their own assigns
    assigned: HashSet<(usize, u32)>,
}

#[derive(Clone, Copy)]
enum Given<'a> {
    Function(usize),
    /// what another global has
    Global(&'a [u8]),
    Something,
}

fn text(f: &Function, x: u32) -> Option<&[u8]> {
    match rk(x) {
        Rk::Constant(k) => match &f.constants[k as usize] {
            Constant::String(s) => Some(s),
            _ => None,
        },
        Rk::Register(_) => None,
    }
}

/// The registers an instruction writes: from, to (not included).
fn writes(i: Instruction, stack: u32) -> (u32, u32) {
    let (a, b, c) = (i.a(), i.b(), i.c());
    match i.op() {
        Op::SetTabUp | Op::SetUpval | Op::SetTable | Op::Jmp | Op::Eq | Op::Lt | Op::Le | Op::Test | Op::Return | Op::SetList | Op::ExtraArg => (0, 0),
        Op::LoadNil => (a, a + b + 1),
        Op::SelfOp => (a, a + 2),
        Op::Call | Op::TailCall => (a, stack), // (those after its results aren't anyone's then)
        Op::VarArg if b == 0 => (a, stack),
        Op::VarArg => (a, a + b - 1),
        Op::ForLoop => (a, a + 4),
        Op::TForCall => (a + 3, (a + 3 + c).max(a + 6).min(stack)),
        _ => (a, a + 1),
    }
}

impl<'a> Program<'a> {
    fn of(scripts: &[&'a Function]) -> Program<'a> {
        let mut p = Program { protos: vec![], globals: HashMap::new(), fields: HashMap::new(), methods: HashSet::new(), assigned: HashSet::new() };
        for (script, f) in scripts.iter().enumerate() {
            let first = p.protos.len();
            p.add(f, script, first, None, Some(0));
        }
        for at in 0..p.protos.len() {
            let Proto { f, env, .. } = p.protos[at];
            for (pc, i) in f.code.iter().enumerate() {
                // what's in a register, by the instruction before
                let given = |x: u32| match f.code[..pc].last().filter(|b| rk(x) == Rk::Register(b.a())) {
                    Some(b) if b.op() == Op::Closure => Given::Function(p.protos[at].made[b.bx() as usize]),
                    Some(b) if b.op() == Op::GetTabUp && Some(b.b()) == env => text(f, b.c()).map_or(Given::Something, Given::Global),
                    _ => Given::Something,
                };
                match i.op() {
                    Op::SetTabUp if Some(i.a()) == env => {
                        if let Some(name) = text(f, i.b()) {
                            let given = given(i.c());
                            p.globals.entry(name).or_default().push(given);
                        }
                    }
                    Op::SetTable | Op::SetTabUp => {
                        let Some(field) = text(f, i.b()) else { continue };
                        let given = given(i.c());
                        if matches!(given, Given::Function(_)) {
                            p.methods.insert(field);
                        }
                        // (its table's register, as it was last written, two back for a function's own)
                        let last = f.code[..pc].iter().rev().find(|b| (writes(**b, f.stack.into()).0..writes(**b, f.stack.into()).1).contains(&i.a()));
                        let table = last.filter(|b| i.op() == Op::SetTable && b.op() == Op::GetTabUp && Some(b.b()) == env).and_then(|b| text(f, b.c()));
                        if table == Some(b"_G") {
                            p.globals.entry(field).or_default().push(given);
                        } else if let Some(table) = table {
                            p.fields.entry((table, field)).or_default().push(given);
                        }
                    }
                    Op::SetUpval => {
                        if let Some(variable) = p.variable(at, i.b()) {
                            p.assigned.insert(variable);
                        }
                    }
                    _ => {}
                }
            }
        }
        p
    }

    fn add(&mut self, f: &'a Function, script: usize, first: usize, maker: Option<(usize, usize)>, env: Option<u32>) -> usize {
        let at = self.protos.len();
        self.protos.push(Proto { f, script, n: at - first, maker, made: vec![], env });
        for (k, g) in f.functions.iter().enumerate() {
            let pc = f.code.iter().position(|i| i.op() == Op::Closure && i.bx() as usize == k).unwrap_or(0);
            let its_env = g.upvalues.iter().position(|u| !u.in_stack && Some(u32::from(u.index)) == env).map(|i| i as u32);
            let made = self.add(g, script, first, Some((at, pc)), its_env);
            self.protos[at].made.push(made);
        }
        at
    }

    /// Whose variable an upvalue is: a function's register; None: the script's _ENV.
    fn variable(&self, at: usize, upvalue: u32) -> Option<(usize, u32)> {
        let u = &self.protos[at].f.upvalues[upvalue as usize];
        let (maker, _) = self.protos[at].maker?;
        if u.in_stack { Some((maker, u.index.into())) } else { self.variable(maker, u.index.into()) }
    }

    /// What the variable an upvalue of function `at` is has, if it was there before the call: known if it's a function (or a
    /// global's, a local for it) that nothing else is ever assigned to.
    fn before(&self, at: usize, upvalue: u32) -> Known<'a> {
        let u = &self.protos[at].f.upvalues[upvalue as usize];
        let Some((maker, pc)) = self.protos[at].maker else { return Known::Not };
        if !u.in_stack {
            return self.before(maker, u.index.into());
        }
        let (m, r) = (&self.protos[maker], u32::from(u.index));
        let has = |i: &Instruction| (writes(*i, m.f.stack.into()).0..writes(*i, m.f.stack.into()).1).contains(&r);
        let Some(last) = m.f.code[..=pc].iter().rposition(has) else { return Known::Not };
        if self.assigned.contains(&(maker, r)) || m.f.code[last + 1..].iter().any(has) {
            return Known::Not;
        }
        let i = m.f.code[last];
        let global = |i: Instruction| text(m.f, i.c()).filter(|_| i.op() == Op::GetTabUp && Some(i.b()) == m.env);
        match i.op() {
            Op::Closure => Known::Function(m.made[i.bx() as usize]),
            Op::GetTabUp => global(i).map_or(Known::Not, |name| Known::Global(name, None)),
            Op::GetTable if last > 0 && m.f.code[last - 1].a() == i.b() => match (global(m.f.code[last - 1]), text(m.f, i.c())) {
                (Some(name), Some(field)) => Known::Global(name, Some(field)),
                _ => Known::Not,
            },
            _ => Known::Not,
        }
    }
}

enum Known<'a> {
    Function(usize),
    Global(&'a [u8], Option<&'a [u8]>),
    Not,
}

/// Values, as a call's arguments and what it returns: each, then what any after them can be (nothing: none are).
#[derive(Clone, Debug, Default, PartialEq)]
struct List {
    each: Vec<Value>,
    more: Value,
}

impl List {
    fn at(&self, i: usize) -> Value {
        self.each.get(i).unwrap_or(&self.more).clone()
    }
    fn all(&self) -> impl Iterator<Item = &Atom> {
        self.each.iter().chain([&self.more]).flatten()
    }
    fn from(&self, i: usize) -> List {
        List { each: self.each.iter().skip(i).cloned().collect(), more: self.more.clone() }
    }
    /// It or another: whichever's returned.
    fn or(&mut self, other: &List) {
        for i in 0..self.each.len().max(other.each.len()) {
            let (mut mine, theirs) = (self.at(i), other.at(i));
            if i >= self.each.len() || i >= other.each.len() {
                mine.insert(Atom::Plain); // (nil, if it's the shorter)
            }
            mine.extend(theirs);
            if i < self.each.len() { self.each[i] = mine } else { self.each.push(mine) }
        }
        self.more.extend(&other.more);
    }
}

fn data() -> Value {
    [Atom::Plain, Atom::Outside].into()
}
fn plain() -> Value {
    [Atom::Plain].into()
}

/// A table made: what it has by each name, and by any other key; and those keys.
#[derive(Default)]
struct Table<'a> {
    named: BTreeMap<&'a [u8], Value>,
    others: Value,
    keys: Value,
}

/// It does something else than draw, or can't be followed: where (a function, by its place in Program::protos, and its
/// instruction), once that's known.
struct Not(Option<(usize, usize)>);
const NOT: Not = Not(None);

struct Call {
    proto: usize,
    maker: usize,
}

/// A function followed: what it has made, by where, whichever time it's there: so each of these only grows, and it's
/// followed again until none does.
struct Run<'p, 'a> {
    program: &'p Program<'a>,
    calls: Vec<Call>,
    call_at: HashMap<(usize, usize, usize, usize), usize>,
    tables: Vec<Table<'a>>,
    table_at: HashMap<(usize, usize), usize>,
    /// the calls' variables their functions have too
    variables: HashMap<(usize, u32), Value>,
    assumed: BTreeMap<(String, Option<String>), Option<Id>>,
    been: HashSet<(usize, usize)>,
    draws: bool,
    grew: bool,
    steps: usize,
}

/// A function's registers at one of its instructions, which of them are variables that functions made here have too (till
/// a JMP closes them), and the values from one of them on that a call returned, however many (Lua's "top").
#[derive(Clone, PartialEq)]
struct State {
    registers: Vec<Value>,
    shared: BTreeSet<u32>,
    open: Option<(u32, List)>,
}

impl<'p, 'a> Run<'p, 'a> {
    fn of(program: &'p Program<'a>, at: usize) -> Result<Run<'p, 'a>, Not> {
        let mut run = Run {
            program,
            calls: vec![],
            call_at: HashMap::new(),
            tables: vec![],
            table_at: HashMap::new(),
            variables: HashMap::new(),
            assumed: BTreeMap::new(),
            been: HashSet::new(),
            draws: false,
            grew: true,
            steps: 0,
        };
        let argument: Value = [Atom::Plain, Atom::Argument].into();
        while run.grew {
            run.grew = false;
            run.function(at, NO_CALL, &List { each: vec![], more: argument.clone() }, (NO_CALL, 0), 0)?;
        }
        Ok(run)
    }

    fn weight(&self) -> usize {
        self.been.len()
    }

    /// Function `at` called: what it returns.
    fn function(&mut self, at: usize, maker: usize, arguments: &List, from: (usize, usize), depth: usize) -> Result<List, Not> {
        if depth > DEPTH {
            return Err(NOT);
        }
        let new = self.calls.len();
        let me = *self.call_at.entry((from.0, from.1, at, maker)).or_insert(new);
        if me == new {
            self.calls.push(Call { proto: at, maker });
        }
        let f = self.program.protos[at].f;
        let nothing = Value::new();
        let mut first = State { registers: vec![nothing; f.stack as usize], shared: BTreeSet::new(), open: None };
        for i in 0..f.params as usize {
            let mut given = arguments.at(i);
            if i >= arguments.each.len() {
                given.insert(Atom::Plain);
            }
            self.set(me, &mut first, i as u32, given);
        }
        let rest = arguments.from(f.params as usize);
        let mut states: Vec<Option<State>> = vec![None; f.code.len()];
        states[0] = Some(first);
        let mut todo = VecDeque::from([0usize]);
        let mut returned: Option<List> = None;
        while let Some(pc) = todo.pop_front() {
            self.steps += 1;
            if self.steps > STEPS {
                return Err(NOT);
            }
            self.been.insert((me, pc));
            let mut s = states[pc].clone().unwrap();
            let next = self.step(me, pc, &mut s, &rest, &mut returned, depth).map_err(|not| Not(not.0.or(Some((at, pc)))))?;
            for (to, s) in next {
                let grew = match &mut states[to] {
                    Some(old) => {
                        let mut grew = false;
                        for (o, n) in old.registers.iter_mut().zip(&s.registers) {
                            let before = o.len();
                            o.extend(n);
                            grew |= o.len() != before;
                        }
                        let before = old.shared.len();
                        old.shared.extend(&s.shared);
                        grew |= old.shared.len() != before;
                        if old.open != s.open {
                            grew |= old.open.is_some();
                            old.open = None; // (Lua's compiler has them used right away)
                        }
                        grew
                    }
                    none => {
                        *none = Some(s);
                        true
                    }
                };
                if grew && !todo.contains(&to) {
                    todo.push_back(to);
                }
            }
        }
        Ok(returned.unwrap_or_default())
    }

    /// A register written, and the variable it is to functions made here.
    fn set(&mut self, me: usize, s: &mut State, r: u32, v: Value) {
        if s.shared.contains(&r) {
            self.share((me, r), &v);
        }
        s.registers[r as usize] = v;
    }

    fn share(&mut self, variable: (usize, u32), v: &Value) {
        let shared = self.variables.entry(variable).or_default();
        let before = shared.len();
        shared.extend(v);
        self.grew |= shared.len() != before;
    }

    fn register(&self, me: usize, s: &State, r: u32) -> Value {
        let mut v = s.registers[r as usize].clone();
        if s.shared.contains(&r) {
            v.extend(&self.variables[&(me, r)]);
        }
        v
    }

    /// The call of this run's whose variable an upvalue of call `me` is; else it was there before.
    fn variable(&self, me: usize, upvalue: u32) -> Option<(usize, u32)> {
        let Call { proto, maker } = self.calls[me];
        let u = &self.program.protos[proto].f.upvalues[upvalue as usize];
        match (maker, u.in_stack) {
            (NO_CALL, _) => None,
            (maker, true) => Some((maker, u.index.into())),
            (maker, false) => self.variable(maker, u.index.into()),
        }
    }

    /// The upvalue of the function made before the run that an upvalue of call `me` is.
    fn before(&self, me: usize, upvalue: u32) -> (usize, u32) {
        let Call { proto, maker } = self.calls[me];
        if maker == NO_CALL {
            return (proto, upvalue);
        }
        self.before(maker, self.program.protos[proto].f.upvalues[upvalue as usize].index.into())
    }

    fn upvalue(&mut self, me: usize, upvalue: u32) -> Value {
        if let Some(variable) = self.variable(me, upvalue) {
            return self.variables.get(&variable).cloned().unwrap_or_default();
        }
        let (at, upvalue) = self.before(me, upvalue);
        match self.program.before(at, upvalue) {
            Known::Function(p) => [Atom::Function(p, NO_CALL)].into(),
            Known::Global(name, None) => self.global(name),
            Known::Global(name, Some(field)) => self.field(name, field),
            Known::Not => data(),
        }
    }

    fn assume(&mut self, name: &[u8], field: Option<&[u8]>, function: Option<usize>) {
        let string = |s: &[u8]| String::from_utf8_lossy(s).into_owned();
        let id = function.map(|p| (self.program.protos[p].script, self.program.protos[p].n));
        self.assumed.insert((string(name), field.map(string)), id);
    }

    fn global(&mut self, name: &[u8]) -> Value {
        match self.program.globals.get(name).map(Vec::as_slice) {
            Some([Given::Function(p)]) => {
                self.assume(name, None, Some(*p));
                [Atom::Function(*p, NO_CALL)].into()
            }
            // (the console's by another name)
            Some([Given::Global(of)]) if !self.program.globals.contains_key(of) => match console(&String::from_utf8_lossy(of)) {
                Some(does) => {
                    self.assume(name, None, None);
                    [Atom::Console(does)].into()
                }
                None => data(),
            },
            Some(_) => data(),
            None => {
                let name = String::from_utf8_lossy(name);
                if let Some(does) = console(&name) {
                    self.assume(name.as_bytes(), None, None);
                    return [Atom::Console(does)].into();
                }
                match LIBRARIES.iter().find(|(l, _)| *l == name) {
                    Some((l, _)) => [Atom::Library(l)].into(),
                    None => data(),
                }
            }
        }
    }

    /// A global's field, if the global's a library.
    fn field(&mut self, name: &[u8], field: &[u8]) -> Value {
        if self.program.globals.contains_key(name) || !LIBRARIES.iter().any(|(l, _)| l.as_bytes() == name) {
            return data();
        }
        match self.program.fields.get(&(name, field)).map(Vec::as_slice) {
            Some([Given::Function(p)]) => {
                self.assume(name, Some(field), Some(*p));
                [Atom::Function(*p, NO_CALL)].into()
            }
            Some(_) => data(),
            None => match library(&String::from_utf8_lossy(name), &String::from_utf8_lossy(field)) {
                Some(does) => {
                    self.assume(name, Some(field), None);
                    [Atom::Console(does)].into()
                }
                None => data(),
            },
        }
    }

    /// t[key], `name` the key if it's a constant string.
    fn get(&mut self, table: &Value, name: Option<&'a [u8]>) -> Result<Value, Not> {
        let mut out = Value::new();
        for atom in table {
            match atom {
                Atom::Outside | Atom::Plain => out.extend(data()),
                Atom::Argument => return Err(NOT), // (a table it's given is another each time, mostly: nothing's kept of it)
                Atom::Table(t) => {
                    let t = &self.tables[*t];
                    out.insert(Atom::Plain);
                    out.extend(&t.others);
                    match name {
                        Some(name) => out.extend(t.named.get(name).into_iter().flatten()),
                        None => out.extend(t.named.values().flatten()),
                    }
                }
                Atom::Library(l) => match name {
                    Some(name) => out.extend(self.field(l.as_bytes(), name)),
                    None => return Err(NOT),
                },
                Atom::Function(..) | Atom::Console(_) => {} // (an error)
            }
        }
        Ok(out)
    }

    fn put(&mut self, table: &Value, key: (Option<&'a [u8]>, Value), v: &Value) -> Result<(), Not> {
        for atom in table {
            match atom {
                Atom::Table(t) => {
                    let t = &mut self.tables[*t];
                    let to = match key.0 {
                        Some(name) => t.named.entry(name).or_default(),
                        None => &mut t.others,
                    };
                    let before = to.len() + t.keys.len();
                    to.extend(v);
                    let has = to.len();
                    t.keys.extend(&key.1);
                    self.grew |= has + t.keys.len() != before;
                }
                Atom::Plain => {} // (an error)
                _ => return Err(NOT),
            }
        }
        Ok(())
    }

    /// All that the tables in a value have, data of any others.
    fn elements(&self, table: &Value) -> Result<Value, Not> {
        let mut out = plain();
        for atom in table {
            match atom {
                Atom::Table(t) => {
                    out.extend(&self.tables[*t].others);
                    out.extend(self.tables[*t].named.values().flatten());
                }
                Atom::Outside => out.extend(data()),
                Atom::Argument => return Err(NOT),
                _ => {}
            }
        }
        Ok(out)
    }

    fn call(&mut self, callee: &Value, arguments: &List, from: (usize, usize), depth: usize) -> Result<List, Not> {
        let mut out: Option<List> = None;
        for atom in callee {
            let returned = match atom {
                Atom::Function(p, maker) => self.function(*p, *maker, arguments, from, depth + 1)?,
                Atom::Console(does) => self.console(*does, arguments, from, depth)?,
                Atom::Plain | Atom::Library(_) => continue, // (an error: nil isn't called)
                Atom::Outside | Atom::Argument | Atom::Table(_) => return Err(NOT),
            };
            match &mut out {
                Some(out) => out.or(&returned),
                none => *none = Some(returned),
            }
        }
        Ok(out.unwrap_or_default())
    }

    fn console(&mut self, does: Does, arguments: &List, from: (usize, usize), depth: usize) -> Result<List, Not> {
        let first = arguments.at(0);
        let own = |v: &Value| v.iter().all(|a| matches!(a, Atom::Table(_) | Atom::Plain));
        let one = |v: Value| List { each: vec![v], more: Value::new() };
        Ok(match does {
            Does::Reads => List { each: vec![], more: data() },
            Does::Replaces if arguments.all().any(|a| *a != Atom::Plain) => return Err(NOT),
            Does::Replaces => List { each: vec![], more: plain() },
            Does::Matches => one([Atom::Console(Does::Reads)].into()),
            Does::Draws => {
                self.draws = true;
                List { each: vec![], more: data() }
            }
            Does::Writes if own(&first) => one(first),
            Does::Inserts if own(&first) => {
                for v in arguments.from(1).each.iter().chain([&arguments.more]) {
                    self.put(&first, (None, plain()), v)?;
                }
                List::default()
            }
            Does::Removes if own(&first) => one(self.elements(&first)?),
            Does::Sorts if own(&first) => {
                let v = self.elements(&first)?;
                let by = arguments.at(1);
                self.call(&by, &List { each: vec![v.clone(), v], more: Value::new() }, from, depth)?;
                List::default()
            }
            Does::Writes | Does::Inserts | Does::Removes | Does::Sorts => return Err(NOT),
            Does::Unpacks => List { each: vec![], more: self.elements(&first)? },
            Does::Selects => List { each: vec![], more: arguments.all().copied().chain([Atom::Plain]).collect() },
            Does::Pairs => List { each: vec![[Atom::Console(Does::Next)].into(), first, plain()], more: Value::new() },
            Does::Next => {
                let mut keys = data();
                for atom in &first {
                    if let Atom::Table(t) = atom {
                        keys.extend(&self.tables[*t].keys);
                    }
                }
                List { each: vec![keys, self.elements(&first)?], more: Value::new() }
            }
        })
    }

    /// An instruction done to `s`: the instructions that can be next, each with its state.
    fn step(&mut self, me: usize, pc: usize, s: &mut State, rest: &List, returned: &mut Option<List>, depth: usize) -> Result<Vec<(usize, State)>, Not> {
        let at = self.calls[me].proto;
        let Proto { f, env, .. } = self.program.protos[at];
        let i = f.code[pc];
        let (a, b, c) = (i.a(), i.b(), i.c());
        let to = (pc as i64 + 1 + i.sbx() as i64) as usize;
        let key = |run: &Self, s: &State, x: u32| match rk(x) {
            Rk::Constant(_) => (text(f, x), plain()),
            Rk::Register(r) => (None, run.register(me, s, r)),
        };
        let operand = |run: &Self, s: &State, x: u32| match rk(x) {
            Rk::Constant(_) => plain(),
            Rk::Register(r) => run.register(me, s, r),
        };
        // registers from `from` on: `n` less one of them, or as many as a call returned (0)
        let values = |run: &Self, s: &mut State, from: u32, n: u32| match (n, s.open.take()) {
            (0, Some((start, open))) => {
                let mut each: Vec<Value> = (from..start).map(|r| run.register(me, s, r)).collect();
                each.extend(open.each);
                Ok(List { each, more: open.more })
            }
            (0, None) => Err(NOT),
            (n, _) => Ok(List { each: (from..from + n - 1).map(|r| run.register(me, s, r)).collect(), more: Value::new() }),
        };
        let mut next = vec![pc + 1];
        match i.op() {
            Op::Move => {
                let v = self.register(me, s, b);
                self.set(me, s, a, v);
            }
            Op::LoadK | Op::LoadKx => self.set(me, s, a, plain()),
            Op::LoadBool => {
                self.set(me, s, a, plain());
                if c != 0 {
                    next = vec![pc + 2];
                }
            }
            Op::LoadNil => (a..=a + b).for_each(|r| self.set(me, s, r, plain())),
            Op::GetUpval => {
                let v = if Some(b) == env { data() } else { self.upvalue(me, b) };
                self.set(me, s, a, v);
            }
            Op::GetTabUp => {
                let (name, _) = key(self, s, c);
                let v = match (Some(b) == env, name) {
                    (true, Some(name)) => self.global(name),
                    (true, None) => data(),
                    (false, _) => {
                        let table = self.upvalue(me, b);
                        self.get(&table, name)?
                    }
                };
                self.set(me, s, a, v);
            }
            Op::GetTable => {
                let (table, (name, _)) = (self.register(me, s, b), key(self, s, c));
                let v = self.get(&table, name)?;
                self.set(me, s, a, v);
            }
            Op::SetTabUp => {
                if Some(a) == env {
                    return Err(NOT);
                }
                let (table, k, v) = (self.upvalue(me, a), key(self, s, b), operand(self, s, c));
                self.put(&table, k, &v)?;
            }
            Op::SetUpval => {
                let variable = self.variable(me, b).ok_or(NOT)?;
                let v = self.register(me, s, a);
                self.share(variable, &v);
            }
            Op::SetTable => {
                let (table, k, v) = (self.register(me, s, a), key(self, s, b), operand(self, s, c));
                self.put(&table, k, &v)?;
            }
            Op::NewTable => {
                let new = self.tables.len();
                let t = *self.table_at.entry((me, pc)).or_insert(new);
                if t == new {
                    self.tables.push(Table::default());
                }
                self.set(me, s, a, [Atom::Table(t)].into());
            }
            Op::SelfOp => {
                let (object, (name, _)) = (self.register(me, s, b), key(self, s, c));
                let name = name.ok_or(NOT)?;
                // (a string's, as no table of the scripts' has a function by that name)
                let string = library("string", &String::from_utf8_lossy(name)).filter(|_| !self.program.methods.contains(name));
                let method = match string {
                    Some(does) if object.iter().all(|a| matches!(a, Atom::Plain | Atom::Outside | Atom::Argument)) => {
                        self.assume(b"string", Some(name), None);
                        [Atom::Console(does)].into()
                    }
                    _ => self.get(&object, Some(name))?,
                };
                self.set(me, s, a + 1, object);
                self.set(me, s, a, method);
            }
            Op::Add | Op::Sub | Op::Mul | Op::Mod | Op::Pow | Op::Div | Op::IDiv | Op::BAnd | Op::BOr | Op::BXor | Op::Shl | Op::Shr => {
                let known = [b, c].into_iter().all(|x| operand(self, s, x).iter().all(|a| *a == Atom::Plain));
                self.set(me, s, a, if known { plain() } else { data() });
            }
            Op::Unm | Op::BNot | Op::Len | Op::Concat => self.set(me, s, a, data()),
            Op::Not => self.set(me, s, a, plain()),
            Op::Jmp => {
                if a != 0 {
                    s.shared.retain(|r| *r < a - 1);
                }
                next = vec![to];
            }
            Op::Eq | Op::Lt | Op::Le | Op::Test => next = vec![pc + 1, pc + 2],
            Op::TestSet => {
                let not = s.clone();
                let v = self.register(me, s, b);
                self.set(me, s, a, v);
                return Ok(vec![(pc + 1, s.clone()), (pc + 2, not)]);
            }
            Op::Call | Op::TailCall => {
                let callee = self.register(me, s, a);
                let arguments = values(self, s, a + 1, b)?;
                let results = self.call(&callee, &arguments, (me, pc), depth)?;
                if i.op() == Op::Call && c != 0 {
                    for k in 0..c - 1 {
                        let mut v = results.at(k as usize);
                        if k as usize >= results.each.len() {
                            v.insert(Atom::Plain);
                        }
                        self.set(me, s, a + k, v);
                    }
                } else {
                    s.open = Some((a, results));
                }
            }
            Op::Return => {
                let list = values(self, s, a, b)?;
                match returned {
                    Some(r) => r.or(&list),
                    none => *none = Some(list),
                }
                next = vec![];
            }
            Op::ForPrep => {
                (a..a + 3).for_each(|r| self.set(me, s, r, plain()));
                next = vec![to];
            }
            Op::ForLoop => {
                self.set(me, s, a + 3, plain());
                next = vec![pc + 1, to];
            }
            Op::TForCall => {
                let iterator = self.register(me, s, a);
                let arguments = List { each: vec![self.register(me, s, a + 1), self.register(me, s, a + 2)], more: Value::new() };
                let results = self.call(&iterator, &arguments, (me, pc), depth)?;
                for k in 0..c {
                    let mut v = results.at(k as usize);
                    v.insert(Atom::Plain);
                    self.set(me, s, a + 3 + k, v);
                }
            }
            Op::TForLoop => {
                let v = self.register(me, s, a + 1);
                self.set(me, s, a, v);
                next = vec![pc + 1, to];
            }
            Op::SetList => {
                let table = self.register(me, s, a);
                let list = values(self, s, a + 1, if b == 0 { 0 } else { b + 1 })?;
                for v in list.each.iter().chain([&list.more]) {
                    self.put(&table, (None, plain()), v)?;
                }
                if c == 0 {
                    next = vec![pc + 2]; // (its EXTRAARG)
                }
            }
            Op::Closure => {
                let made = self.program.protos[at].made[i.bx() as usize];
                self.set(me, s, a, [Atom::Function(made, me)].into());
                for u in self.program.protos[made].f.upvalues.iter().filter(|u| u.in_stack) {
                    let r = u32::from(u.index);
                    let v = s.registers[r as usize].clone();
                    self.share((me, r), &v);
                    s.shared.insert(r);
                }
            }
            Op::VarArg if b == 0 => s.open = Some((a, rest.clone())),
            Op::VarArg => {
                for k in 0..b - 1 {
                    let mut v = rest.at(k as usize);
                    v.insert(Atom::Plain);
                    self.set(me, s, a + k, v);
                }
            }
            Op::ExtraArg => {}
        }
        Ok(next.into_iter().map(|n| (n, s.clone())).collect())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::convert::luac;

    fn read(source: &str) -> Function {
        luac::read(&mlua::Lua::new().load(source).into_function().unwrap().dump(false)).unwrap()
    }

    /// Whether global function `name` of `source` only draws, and what it takes for granted.
    fn only_draws(source: &str, name: &str) -> Option<Vec<(String, Option<String>, bool)>> {
        let main = read(source);
        let program = Program::of(&[&main]);
        let Given::Function(at) = program.globals[name.as_bytes()][0] else { panic!("{name} isn't a function") };
        let run = Run::of(&program, at).inspect_err(|not| println!("{}", why(&program, not))).ok().filter(|r| r.draws)?;
        Some(run.assumed.into_iter().map(|((name, field), function)| (name, field, function.is_some())).collect())
    }

    /// Where one was found to do more.
    fn why(program: &Program, not: &Not) -> String {
        let Some((at, pc)) = not.0 else { return "too deep".into() };
        let Proto { f, script, .. } = program.protos[at];
        format!("script {script} ({}), function at line {}, instruction {pc}: {:?}", program.protos.iter().find(|p| p.script == script).unwrap().f.source.as_deref().unwrap_or("?"), f.line_defined, f.code[pc])
    }

    const BOARD: &str = r#"
        local function short(s, n)
            local i, k = 1, 0
            while i <= #s do
                local c = s:sub(i, i)
                if c ~= "\\" then
                    k = k + 1
                    if k == n then return s:sub(1, i) end
                end
                i = i + 1
            end
            return s
        end
        local floor = math.floor
        function colored(text, x, y, font)
            djui_hud_set_font(font)
            local color, parts, width = { 255, 255, 255 }, {}, 0
            local add = function(part, color)
                local w = djui_hud_measure_text(part)
                table.insert(parts, { text = part, color = color, width = w })
                width = width + w
            end
            while #text > 0 do
                local part, code, rest = string.match(text, "(.-)\\#(%x%x)\\(.*)")
                if code then
                    add(part, color)
                    color = { tonumber(code:sub(1, 2), 16), 0, 0 }
                    text = rest
                else
                    add(text, color)
                    break
                end
            end
            for _, p in ipairs(parts) do
                djui_hud_set_color(p.color[1], p.color[2], p.color[3], 255)
                djui_hud_print_text(p.text, x, y, 1)
                x = x + p.width
            end
        end
        local function board(config)
            if config.condition and not config.condition() then return end
            local players = {}
            for i = 0, 15 do
                if gNetworkPlayers[i].connected and (not config.filter or config.filter(i)) then
                    table.insert(players, config.map(i))
                end
            end
            if config.sort then table.sort(players, config.sort) end
            colored(config.header or "Board", 0, 0, FONT)
            for i = 1, #players do colored(config.row(players, i), 4, 8 * i, FONT) end
        end
        local function normal()
            local goal = gLevels[1].goal
            board({
                header = "Left",
                filter = function(i) return not gPlayers[i].finished end,
                map = function(i)
                    return { name = short(gNetworkPlayers[i].name, 16), far = vec3f_dist(goal, gMarioStates[i].pos), index = i }
                end,
                sort = function(a, b) return a.far < b.far end,
                row = function(players, i) return players[i].name .. ": " .. string.format("%d", floor(players[i].far / 37)) end,
            })
        end
        local function times()
            board({ filter = function(i) return gPlayers[i].finished end, map = function(i) return { name = "?" } end,
                row = function(players, i) return players[i].name end })
        end
        function hud()
            local boards = { [ACTIVE] = normal, [OVER] = times }
            local which = boards[gGlobals.state]
            if which then which() end
        end"#;

    #[test]
    fn a_scoreboard_only_draws() {
        let assumed = only_draws(BOARD, "hud").expect("it only draws");
        let has = |name: &str, field: Option<&str>, script: bool| assumed.contains(&(name.to_string(), field.map(str::to_string), script));
        assert!(has("colored", None, true) && has("djui_hud_print_text", None, false) && has("math", Some("floor"), false), "{assumed:?}");
        assert!(has("string", Some("sub"), false) && has("table", Some("sort"), false) && has("vec3f_dist", None, false), "{assumed:?}");
        assert!(only_draws(BOARD, "colored").is_some());
        assert_eq!(find(&[&read(BOARD)]).len(), 4); // (it, `board`'s two callers and `colored`: not `board`, given a table)
    }

    #[test]
    fn what_does_more_than_draw() {
        let hud = |body: &str| only_draws(&format!("local kept, times = {{}}, 0\nfunction other(x) times = x end\nfunction hud(a)\n{body}\ndjui_hud_print_text('a', 1, 2, 3)\nend"), "hud").is_some();
        for only in [
            "", "local t = {} t.x = 1 t[a] = t", "if gGlobals.a then djui_hud_set_font(kept.font) end", "local x = 0 local f = function() x = x + 1 end f() f()",
            "local x = type(other)", "string.gsub('a', 'a', 'b')", "for k, v in pairs(gPlayers) do djui_hud_print_text(v.name, k, 0, 1) end", "local a, b = table.unpack({ 1, 2 })",
            "local v = { x = 1 } vec3f_copy(v, gMarioStates[0].pos)", "for w in string.gmatch('a b', '%a') do djui_hud_print_text(w, 0, 0, 1) end",
        ] {
            assert!(hud(only), "{only}");
        }
        for more in [
            "score = 1", "times = times + 1", "kept.x = 1", "kept[a] = 1", "local k = kept k.x = 1", "gGlobals.x = 1", "gMarioStates[0].health = 0",
            "play_sound(1, gGlobals.at)", "local x = math.random(3)", "other(1)", "kept.draw()", "unknown()", "a()", "local x = a.x",
            "table.insert(kept, 1)", "vec3f_copy(kept, gMarioStates[0].pos)", "table.sort(kept)", "local t = { kept } t[1].x = 1",
            "local t = { f = other } t.f(2)", "local f = function() times = 2 end f()", "gGlobals:reset()", "_G[a] = 1", "string.gsub('a', 'a', other)",
            "for k, v in pairs(gPlayers) do v.x = 1 end", "local x = 0 local f = function(t) t.x = x end f(kept)", "local function f() f() end f()",
            "gGlobals.sub('a')", "error('a')", "setmetatable({}, kept)",
        ] {
            assert!(!hud(more), "{more}");
        }
    }

    #[test]
    fn what_a_name_is() {
        // assigned more than once, or something else, or a function of the mod's own by a name of the console's
        let hud = "function hud() draw() end";
        assert!(only_draws(&format!("function draw() djui_hud_render_rect(0, 0, 1, 1) end {hud}"), "hud").is_some());
        assert!(only_draws(&format!("function draw() djui_hud_render_rect(0, 0, 1, 1) end {hud} function draw() play_sound() end"), "hud").is_none());
        assert!(only_draws(&format!("function draw() djui_hud_render_rect(0, 0, 1, 1) end {hud} draw = other"), "hud").is_none());
        assert!(only_draws(&format!("function draw() djui_hud_render_rect(0, 0, 1, 1) end {hud} _G.draw = other"), "hud").is_none());
        assert!(only_draws(&format!("function djui_hud_render_rect() score = 1 end function draw() djui_hud_render_rect() end {hud}"), "hud").is_none());
        // by another name
        let named = "djui_hud_render_rect = n64_font_print function hud() djui_hud_render_rect('a', 0, 0, 1) end";
        assert!(only_draws(named, "hud").is_some());
        assert!(only_draws(&named.replace("n64_font_print", "play_sound"), "hud").is_none());
        assert!(only_draws(&format!("function n64_font_print() score = 1 end {named}"), "hud").is_none());
        // a local for one, unless it's ever another
        let of = |rest: &str| format!("local draw = djui_hud_render_rect\nlocal function mine() djui_hud_render_rect(0, 0, 1, 1) end\nfunction hud() draw(0, 0, 1, 1) mine() end\n{rest}");
        assert!(only_draws(&of(""), "hud").is_some());
        assert!(only_draws(&of("draw = play_sound"), "hud").is_none());
        assert!(only_draws(&of("function set() mine = play_sound end"), "hud").is_none());
        // another local that was where it is before
        assert!(only_draws("do local f = play_sound function hud() f() end end local function f() end", "hud").is_none());
        // a string's functions, unless a table of the mod's has one by that name
        let method = "function hud(s) djui_hud_print_text(s:sub(1, 2), 0, 0, 1) end";
        assert!(only_draws(method, "hud").is_some());
        assert!(only_draws(&format!("local class = {{}} function class:sub() score = 1 end {method}"), "hud").is_none());
        // what a library has of the mod's
        assert!(only_draws("function math.twice(x) return 2 * x end function hud() djui_hud_render_rect(math.twice(2), 0, 1, 1) end", "hud").is_some());
        assert!(only_draws("function math.twice(x) score = x end function hud() djui_hud_render_rect(math.twice(2), 0, 1, 1) end", "hud").is_none());
    }

    /// Those of a mod's (MOD its folder), and what they take for granted; and why the others of its script WHY aren't.
    #[test]
    #[ignore]
    fn of_a_mod() {
        let folder = std::env::var("MOD").expect("MOD: a mod's folder");
        let source = crate::convert::source::Source::open(std::path::Path::new(&folder)).unwrap();
        let mut scripts = vec![("coopdx".to_string(), read(&crate::convert::lua_c::prelude()))];
        for (file, raw) in source.scripts().unwrap() {
            let raw = crate::convert::lua_c::as_the_console_has_it(raw);
            let main = if file.ends_with(".luac") { luac::read(&raw).unwrap() } else { read(&String::from_utf8_lossy(&raw)) };
            scripts.push((file, main));
        }
        if let Ok(script) = std::env::var("WHY") {
            let program = Program::of(&scripts.iter().map(|(_, main)| main).collect::<Vec<_>>());
            for (at, p) in program.protos.iter().enumerate().filter(|(_, p)| scripts[p.script].0 == script) {
                let is = Run::of(&program, at).map_or_else(|not| why(&program, &not), |r| format!("{} instructions, draws: {}", r.weight(), r.draws));
                println!("{}-{}: {is}", p.f.line_defined, p.f.last_line_defined);
            }
        }
        let start = std::time::Instant::now();
        let found: BTreeMap<_, _> = find(&scripts.iter().map(|(_, main)| main).collect::<Vec<_>>()).into_iter().collect();
        println!("{} functions, {} ms", found.len(), start.elapsed().as_millis());
        for ((script, n), assumed) in found {
            fn at<'a>(f: &'a Function, n: &mut usize) -> Option<&'a Function> {
                if *n == 0 {
                    return Some(f);
                }
                *n -= 1;
                f.functions.iter().find_map(|g| at(g, n))
            }
            let f = at(&scripts[script].1, &mut { n }).unwrap();
            println!("{}:{}-{} ({n}), by {}", scripts[script].0, f.line_defined, f.last_line_defined, assumed.len());
        }
    }
}
