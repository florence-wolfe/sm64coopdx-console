//! A second C form of a script's functions, quicker than the one that does what Lua's interpreter did an instruction at a
//! time (lua_c.rs): each value it can tell the type of is a C variable (a number, the address of one of the game's
//! objects), what the console's game has is taken from where it is (its objects' fields, its constants, its functions,
//! called as C's: n64/tools/lua_known.txt), and what no one looks at isn't written to Lua's stack.
//!
//! What it takes for granted it looks at as it goes, before anything's done: when it's otherwise, it puts what Lua's stack
//! should have there and goes on in the first form, at that very instruction (luaV_aotbail). So a function does what
//! Lua's would, whatever it's given. Its globals that are the console's functions and constants, or set once and for all
//! by its scripts, are looked at once they're loaded (luaV_aotready), and it isn't run if one is another, then or since.
//!
//! A function is gone through once, from its first instruction to its last, with what's known of each of its registers
//! then (`Reg`). Where two ways meet, what both know stays; what they don't goes to Lua's stack, by code put in each way
//! once the place is come to (`Edge`). A loop's start keeps what the loop doesn't write.

use super::literals::Tables;
use super::luac::{Constant, Function, Instruction, Op, Rk, rk};
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::fmt::Write;

/// What the console's game has (n64/tools/lua_known.txt), and coopdx's constants.
#[derive(Default)]
pub struct Known {
    /// each kind of object's fields: None for one only coopdx's own way reads
    fields: HashMap<u32, HashMap<String, Option<Field>>>,
    /// by Lua's name (a library's: "math.sin"), each way it can be called
    functions: HashMap<String, Vec<Native>>,
    /// the game's flags that some of them are for Lua to call with
    flags: HashMap<String, usize>,
    /// the kind of object a vector is
    vector: u32,
    /// what coopdx gives most of a mod's functions: a player's Mario, or an object
    given: Vec<u32>,
    arrays: HashMap<String, Array>,
    /// the game's own objects: their place among its functions, and their kind
    ones: HashMap<String, (usize, u32)>,
    constants: HashMap<String, Constant>,
    /// coopdx's functions the console hasn't, which do nothing there
    missing: HashSet<String>,
    /// the number of all this, which the console's must be
    pub stamp: u32,
}

#[derive(Clone, Copy, Debug, PartialEq)]
enum Kind {
    Void,
    Bool,
    U8,
    S8,
    U16,
    S16,
    U32,
    S32,
    F32,
    /// a number Lua has as a float and the console as an s16
    F32S16,
    F64,
    /// a string's characters
    Str,
    /// what coopdx's functions take for a texture: a table with one
    Texture,
    /// a vector's three numbers, a table's or an object's; true: which it writes to
    Vector(bool),
    /// an object in another, or an address of one: its kind
    In(u32),
    To(u32),
}

#[derive(Clone, Copy, Debug)]
struct Field {
    kind: Kind,
    at: u32,
    immutable: bool,
}

struct Native {
    at: usize,
    gives: Kind,
    /// Lua's gives more after that
    more: bool,
    takes: Vec<Kind>,
    /// it's for Lua to call while this flag is set
    unless: Option<String>,
}

struct Array {
    at: usize,
    of: u32,
    count: i64,
    size: i64,
}

/// The kinds of objects the game frees while scripts have them (src/pc/lua/smlua_utils.h's smlua_free_lot and
/// smlua_invalidate_lot): what's of them after a call is Lua's to say.
const FREED: &[&str] = &["SURFACE", "STATICOBJECTCOLLISION"];

impl Known {
    /// Read from the text of n64/tools/lua_known.txt.
    pub fn read(text: &str, constants: HashMap<String, Constant>, missing: HashSet<String>, stamp: u32) -> Known {
        let mut k = Known { constants, missing, stamp, ..Default::default() };
        let kind = |w: &str| match w {
            "void" => Kind::Void,
            "bool" => Kind::Bool,
            "u8" => Kind::U8,
            "s8" => Kind::S8,
            "u16" => Kind::U16,
            "s16" => Kind::S16,
            "u32" => Kind::U32,
            "s32" => Kind::S32,
            "f32" => Kind::F32,
            "f32s16" => Kind::F32S16,
            "f64" => Kind::F64,
            "str" => Kind::Str,
            "texture" => Kind::Texture,
            "vec" => Kind::Vector(false),
            "vec&" => Kind::Vector(true),
            lot => Kind::To(lot.parse().unwrap()),
        };
        let (mut object, mut natives) = (0, 0);
        for line in text.lines().filter(|l| !l.starts_with('#') && !l.is_empty()) {
            let w: Vec<&str> = line.split_whitespace().collect();
            let number = |i: usize| w[i].parse::<u32>().unwrap();
            if line.starts_with(' ') {
                let field = (w.len() > 1).then(|| Field {
                    kind: match w[1] {
                        "in" => Kind::In(number(3)),
                        "to" => Kind::To(number(3)),
                        w => kind(w),
                    },
                    at: number(2),
                    immutable: w.last() == Some(&"!"),
                });
                k.fields.get_mut(&object).unwrap().insert(w[0].to_string(), field);
                continue;
            }
            match w[0] {
                "object" => {
                    object = number(1);
                    match w[2] {
                        "VEC3F" => k.vector = object,
                        "MARIOSTATE" => k.given.insert(0, object),
                        "OBJECT" => k.given.push(object),
                        _ => {}
                    }
                    if FREED.contains(&w[2]) {
                        k.fields.entry(FREED_KINDS).or_default().insert(object.to_string(), None);
                    }
                    k.fields.insert(object, HashMap::new());
                    continue;
                }
                "function" => {
                    let unless = w.iter().position(|w| *w == "unless");
                    let native = Native {
                        at: natives,
                        gives: kind(w[2].trim_end_matches('+')),
                        more: w[2].ends_with('+'),
                        takes: w[3..unless.unwrap_or(w.len())].iter().map(|w| kind(w)).collect(),
                        unless: unless.map(|at| w[at + 1].to_string()),
                    };
                    k.functions.entry(w[1].into()).or_default().push(native);
                }
                "flag" => {
                    k.flags.insert(w[1].into(), natives);
                }
                "array" => {
                    k.arrays.insert(w[1].into(), Array { at: natives, of: number(2), count: number(3).into(), size: number(4).into() });
                }
                "one" => {
                    k.ones.insert(w[1].into(), (natives, number(2)));
                }
                "own" => {
                    k.constants.insert(w[1].into(), Constant::Integer(number(2).into()));
                    continue;
                }
                w => panic!("lua_known.txt: {w}"),
            }
            natives += 1;
        }
        k
    }

    fn freed(&self, lot: u32) -> bool {
        self.fields.get(&FREED_KINDS).is_some_and(|f| f.contains_key(&lot.to_string()))
    }
}

/// where Known::fields has the kinds that are freed (no object's number)
const FREED_KINDS: u32 = u32::MAX;

/// What a mod's scripts (coopdx's own among them) do to the globals: the names they assign, and those they set but once,
/// as they load, to a constant or to another global's.
#[derive(Default)]
pub struct Globals {
    assigned: HashSet<Vec<u8>>,
    constants: HashMap<Vec<u8>, Constant>,
    others: HashMap<Vec<u8>, Vec<u8>>,
    /// what they put in the libraries: a library's name, and its own (none: they put in one they take from elsewhere)
    libraries: HashSet<(Vec<u8>, Vec<u8>)>,
}

/// What a global is given.
enum Given {
    Constant(Constant),
    Global(Vec<u8>),
    Something,
}

/// The libraries whose functions are looked at, and those of them that are done here.
const LIBRARIES: &[&str] = &["math", "table"];
const OURS: &[&str] = &["math.floor", "math.ceil", "math.abs", "math.max", "math.min", "table.insert"];

/// The string a constant operand is.
fn text(f: &Function, x: u32) -> Option<&[u8]> {
    match rk(x) {
        Rk::Constant(k) => match &f.constants[k as usize] {
            Constant::String(s) => Some(s),
            _ => None,
        },
        Rk::Register(_) => None,
    }
}

impl Globals {
    /// Whether it's the scripts' own, set once to a constant.
    pub fn sets(&self, name: &[u8]) -> bool {
        self.constants.contains_key(name) || self.others.contains_key(name)
    }

    pub fn of(scripts: &[&Function]) -> Globals {
        let mut g = Globals::default();
        let mut times: HashMap<Vec<u8>, Vec<Given>> = HashMap::new();
        for main in scripts {
            g.look(main, Some(0), true, &mut times);
        }
        for (name, mut given) in times {
            match (given.len(), given.pop()) {
                (1, Some(Given::Constant(c))) => {
                    g.constants.insert(name.clone(), c);
                }
                (1, Some(Given::Global(of))) => {
                    g.others.insert(name.clone(), of);
                }
                _ => {}
            }
            g.assigned.insert(name);
        }
        g
    }

    fn look(&mut self, f: &Function, env: Option<u32>, main: bool, times: &mut HashMap<Vec<u8>, Vec<Given>>) {
        for (pc, i) in f.code.iter().enumerate() {
            let set = match i.op() {
                Op::SetTabUp if Some(i.a()) == env => true,
                // one of _G's, or of a table it may be
                Op::SetTable => false,
                _ => continue,
            };
            if !set {
                // (the last to write its table's register, two back for a function's own)
                let last = f.code[..pc].iter().rev().find(|j| uses(f, **j).1.has(i.a()));
                if let Some(library) = last.and_then(|j| super::lua_c::global(f, env, *j)) {
                    self.libraries.insert((library.to_vec(), text(f, i.b()).unwrap_or_default().to_vec()));
                }
            }
            let Some(name) = text(f, i.b()) else { continue };
            // what it's given, if that's a constant and the instruction is run once, if the script goes on to it at all (one
            // that isn't, nothing's there: luaV_aotready waits for it)
            let once = main && set && f.code.iter().enumerate().all(|(from, j)| match j.op() {
                Op::Jmp | Op::ForLoop | Op::ForPrep | Op::TForLoop => {
                    let to = (from as i64 + 1 + i64::from(j.sbx())) as usize;
                    !(from < pc && to > pc || to <= pc && from >= pc)
                }
                _ => true,
            });
            let constant = |k: u32| match &f.constants[k as usize] {
                Constant::Float(x) if !x.is_finite() => Given::Something,
                c @ (Constant::Boolean(_) | Constant::Integer(_) | Constant::Float(_)) => Given::Constant(c.clone()),
                _ => Given::Something,
            };
            let given = match (rk(i.c()), f.code[..pc].last()) {
                _ if !once => Given::Something,
                (Rk::Constant(k), _) => constant(k),
                (Rk::Register(r), Some(j)) if j.a() == r => match j.op() {
                    Op::LoadK => constant(j.bx()),
                    Op::LoadBool if j.c() == 0 => Given::Constant(Constant::Boolean(j.b() != 0)),
                    Op::GetTabUp => super::lua_c::global(f, env, *j).map_or(Given::Something, |of| Given::Global(of.to_vec())),
                    _ => Given::Something,
                },
                _ => Given::Something,
            };
            times.entry(name.to_vec()).or_default().push(given);
        }
        for g in &f.functions {
            self.look(g, super::lua_c::env_of(g, env), false, times);
        }
    }
}

/// What a script's typed functions take for granted of a global.
#[derive(Clone, Debug, PartialEq)]
pub enum Granted {
    Constant(Constant),
    /// the console's function, array or object, by its place among them, and coopdx's name for it if it's another
    Native(usize, Option<Vec<u8>>),
    /// one of coopdx's functions that the console hasn't
    Missing,
    /// a library that has its own function by this name, or this number
    Library(Vec<u8>, Option<f64>),
}

/// What a script's typed functions share.
pub struct Script<'a> {
    pub known: &'a Known,
    pub globals: &'a Globals,
    /// where its strings are among those the console has
    pub strings: &'a dyn Fn(&[u8]) -> usize,
    /// the console's functions, arrays and objects they use, in the order their code has them
    pub links: Vec<usize>,
    /// the globals they take for granted (each with what of it, if it's a library)
    pub granted: BTreeMap<(Vec<u8>, Vec<u8>), Granted>,
    /// the kind of object each of the function's upvalues is, as far as its makers' code says (`objects`)
    pub objects: Vec<Option<u32>>,
}

/// The kind of object each upvalue of `g`, a function `f` makes, is, `f`'s own being `own`: `local m = gMarioStates[0]`.
pub fn objects(f: &Function, env: Option<u32>, own: &[Option<u32>], g: &Function, known: &Known) -> Vec<Option<u32>> {
    let global = |i: &Instruction| super::lua_c::global(f, env, *i).and_then(|name| std::str::from_utf8(name).ok());
    let local = |r: u32| {
        f.code.iter().enumerate().find_map(|(pc, i)| match i.op() {
            Op::GetTabUp if i.a() == r => known.ones.get(global(i)?).map(|(_, lot)| *lot),
            Op::GetTable if i.a() == r => {
                let table = f.code[..pc].iter().rev().find(|j| uses(f, **j).1.has(i.b()))?;
                known.arrays.get(global(table)?).map(|a| a.of)
            }
            _ => None,
        })
    };
    g.upvalues.iter().map(|u| if u.in_stack { local(u.index.into()) } else { own.get(usize::from(u.index)).copied().flatten() }).collect()
}

/// Registers.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub(super) struct Set([u64; 4]);

impl Set {
    fn add(&mut self, r: u32) {
        self.0[r as usize / 64] |= 1 << (r % 64);
    }
    fn remove(&mut self, r: u32) {
        self.0[r as usize / 64] &= !(1 << (r % 64));
    }
    pub(super) fn has(&self, r: u32) -> bool {
        self.0[r as usize / 64] >> (r % 64) & 1 != 0
    }
    fn range(from: u32, to: u32) -> Set {
        let mut s = Set::default();
        (from..to).for_each(|r| s.add(r));
        s
    }
    fn and(mut self, o: Set) -> Set {
        (0..4).for_each(|i| self.0[i] |= o.0[i]);
        self
    }
    fn less(mut self, o: Set) -> Set {
        (0..4).for_each(|i| self.0[i] &= !o.0[i]);
        self
    }
}

/// The registers an instruction reads, and those that are another's (or no one's) after it.
pub(super) fn uses(f: &Function, i: Instruction) -> (Set, Set) {
    let (a, b, c, stack) = (i.a(), i.b(), i.c(), u32::from(f.stack));
    let mut read = Set::default();
    let mut rks = |xs: &[u32]| {
        for x in xs {
            if let Rk::Register(r) = rk(*x) {
                read.add(r);
            }
        }
    };
    let one = |r: u32| Set::range(r, r + 1);
    let none = Set::default();
    let after = |r: u32| Set::range(r.min(stack), stack);
    match i.op() {
        Op::Move | Op::Unm | Op::BNot | Op::Not | Op::Len => (one(b), one(a)),
        Op::LoadK | Op::LoadKx | Op::LoadBool | Op::GetUpval | Op::NewTable => (none, one(a)),
        Op::LoadNil => (none, Set::range(a, a + b + 1)),
        Op::GetTabUp => {
            rks(&[c]);
            (read, one(a))
        }
        Op::GetTable => {
            rks(&[c]);
            (read.and(one(b)), one(a))
        }
        Op::SetTabUp | Op::Eq | Op::Lt | Op::Le => {
            rks(&[b, c]);
            (read, none)
        }
        Op::SetUpval | Op::Test => (one(a), none),
        Op::SetTable => {
            rks(&[b, c]);
            (read.and(one(a)), none)
        }
        Op::SelfOp => {
            rks(&[c]);
            (read.and(one(b)), Set::range(a, a + 2))
        }
        Op::Add | Op::Sub | Op::Mul | Op::Mod | Op::Pow | Op::Div | Op::IDiv | Op::BAnd | Op::BOr | Op::BXor | Op::Shl | Op::Shr => {
            rks(&[b, c]);
            (read, one(a))
        }
        // (its operands are made strings where they are)
        Op::Concat => (Set::range(b, c + 1), Set::range(b, c + 1).and(one(a))),
        Op::Jmp | Op::ExtraArg => (none, none),
        // (R[A] only if it jumps)
        Op::TestSet => (one(b), none),
        Op::Call | Op::TailCall => (if b == 0 { after(a) } else { Set::range(a, a + b) }, after(a)),
        Op::Return => (if b == 0 { after(a) } else { Set::range(a, a + b - 1) }, none),
        Op::ForLoop => (Set::range(a, a + 3), none),
        Op::ForPrep => (Set::range(a, a + 3), Set::range(a, a + 3)),
        Op::TForCall => (Set::range(a, a + 3), after(a + 3)),
        Op::TForLoop => (one(a + 1), none),
        Op::SetList => (if b == 0 { after(a) } else { Set::range(a, a + b + 1) }, none),
        Op::Closure => {
            let mut captured = none;
            f.functions[i.bx() as usize].upvalues.iter().filter(|u| u.in_stack).for_each(|u| captured.add(u.index.into()));
            (captured, one(a))
        }
        Op::VarArg => (none, after(a)),
    }
}

/// Those it writes on one of its ways only.
fn sometimes(i: Instruction) -> Set {
    let a = i.a();
    match i.op() {
        Op::TestSet | Op::TForLoop => Set::range(a, a + 1),
        Op::ForLoop => Set::range(a, a + 1).and(Set::range(a + 3, a + 4)),
        _ => Set::default(),
    }
}

/// Where an instruction goes on, and the jump after a test with it.
fn next(f: &Function, pc: usize) -> Vec<usize> {
    let i = f.code[pc];
    let jump = || (pc as i64 + 1 + i64::from(i.sbx())) as usize;
    match i.op() {
        Op::Jmp | Op::ForPrep => vec![jump()],
        Op::ForLoop | Op::TForLoop => vec![jump(), pc + 1],
        Op::Eq | Op::Lt | Op::Le | Op::Test | Op::TestSet => vec![pc + 1, pc + 2],
        Op::LoadBool if i.c() != 0 => vec![pc + 2],
        Op::Return => vec![],
        _ => vec![pc + 1],
    }
}

/// What's known of a register's value.
#[derive(Clone, Debug, PartialEq)]
enum Val {
    /// Lua's stack has it, no more
    Slot,
    /// one of the function's arguments, not looked at yet
    Argument,
    Constant(Constant),
    /// an integer from .0 to .1, in `iN`, or in `uN` if it can be past an int's
    Int(i64, i64),
    /// a float: in `fN` if it's one of the console's, 32 bits, else in `dN`
    Float(bool),
    /// in `bN`, 0 or 1
    Bool,
    /// the address of an object of kind `lot`, in `pN`; `null`: or nil, if it's 0; `twin`: a register whose slot has it too
    Object { lot: u32, null: bool, twin: Option<u32> },
    /// what's at `vN`, in a table or an upvalue, till anything's done to those
    There,
    /// a function of the console's: the global it's in (and, that a library, its name there), and which of Known's it is
    Function(Vec<u8>, Option<Vec<u8>>, String),
    /// a global that's coopdx's: a function the console hasn't, an array, a library
    Missing(Vec<u8>),
    Array(Vec<u8>),
    Library(Vec<u8>),
}

#[derive(Clone, Debug, PartialEq)]
struct Reg {
    /// Lua's stack has it
    slot: bool,
    val: Val,
}

type State = Vec<Reg>;

/// A way to a place: what's known at its end, and where in the code what the place needs of it goes.
struct Edge {
    state: State,
    hole: usize,
}

/// An operand's value in C.
#[derive(Clone, Debug)]
enum Number {
    Int(String, i64, i64),
    Float(String),
}

enum Cond {
    Known(bool),
    Is(String),
}

struct Gen<'a, 'b> {
    f: &'a Function,
    env: Option<u32>,
    script: &'a mut Script<'b>,
    name: &'a str,
    tables: &'a Tables,
    /// before each instruction
    live: Vec<Set>,
    /// a function it makes has them for its own: always in Lua's stack
    captured: Set,
    out: Vec<String>,
    regs: State,
    /// registers with the same value, one copied from the other, since the last way here: what's found of one is so of both
    same: Vec<(u32, u32)>,
    vars: BTreeSet<(char, u32)>,
    edges: HashMap<usize, Vec<Edge>>,
    /// a loop's start's state, once it's come to (or its loop's instruction before it is)
    starts: HashMap<usize, State>,
    /// the `for` loops whose variable is `iN`, by their last instructions: its least and its most in a turn
    turns: HashMap<usize, (i64, i64)>,
    bails: Vec<(String, usize, bool)>,
    links: bool,
    pc: usize,
    temporaries: u32,
}

/// `f` in C as `name`, and the instructions it can go on in its other form at; None: it's one this can't do.
pub fn function(f: &Function, env: Option<u32>, tables: &Tables, script: &mut Script, name: &str) -> Option<(String, BTreeSet<usize>)> {
    if f.vararg || f.code.iter().any(|i| i.op() == Op::VarArg) {
        return None;
    }
    let mut captured = Set::default();
    for g in &f.functions {
        g.upvalues.iter().filter(|u| u.in_stack).for_each(|u| captured.add(u.index.into()));
    }
    // the script's _ENV another table
    if f.code.iter().any(|i| i.op() == Op::SetUpval && Some(i.b()) == env) {
        return None;
    }
    let live = live(f);
    let regs = (0..u32::from(f.stack)).map(|r| Reg { slot: r < f.params.into(), val: if r < f.params.into() { Val::Argument } else { Val::Slot } }).collect();
    let mut g = Gen {
        f,
        env,
        script,
        name,
        tables,
        live,
        captured,
        out: vec![],
        regs,
        same: vec![],
        vars: BTreeSet::new(),
        edges: HashMap::new(),
        starts: HashMap::new(),
        turns: HashMap::new(),
        bails: vec![],
        links: false,
        pc: 0,
        temporaries: 0,
    };
    g.all()?;
    Some(g.finish(name))
}

fn live(f: &Function) -> Vec<Set> {
    let n = f.code.len();
    let mut live = vec![Set::default(); n + 2];
    loop {
        let mut same = true;
        for pc in (0..n).rev() {
            let (read, gone) = uses(f, f.code[pc]);
            let after = next(f, pc).into_iter().fold(Set::default(), |s, to| s.and(live[to.min(n)]));
            let now = after.less(gone).and(read);
            same &= now == live[pc];
            live[pc] = now;
        }
        if same {
            return live;
        }
    }
}

/// More than any table or string of the console's is long.
const LONGEST: i64 = 1 << 28;

const INT: (i64, i64) = (i32::MIN as i64, i32::MAX as i64);
const UINT: (i64, i64) = (0, u32::MAX as i64);

fn within(lo: i64, hi: i64, of: (i64, i64)) -> bool {
    lo >= of.0 && hi <= of.1
}

fn c_int(x: i64) -> String {
    match x {
        _ if x == INT.0 => "(-2147483647-1)".into(),
        _ if x > INT.1 => format!("{x}u"),
        _ => format!("{x}"),
    }
}

fn c_float(x: f64) -> String {
    if x.is_finite() { format!("{x:?}") } else { format!("luaV_aotfloat({:#018x}ULL)", x.to_bits()) }
}

impl<'b> Gen<'_, 'b> {
    fn emit(&mut self, s: impl Into<String>) {
        self.out.push(format!("  {}\n", s.into()));
    }

    fn var(&mut self, kind: char, r: u32) -> String {
        self.vars.insert((kind, r));
        format!("{kind}{r}")
    }

    fn temporary(&mut self, kind: char) -> String {
        self.temporaries += 1;
        self.var(kind, 1000 + self.temporaries)
    }

    /// Live once the instruction at `pc` has been.
    fn after(&self) -> Set {
        let (_, gone) = uses(self.f, self.f.code[self.pc]);
        let mut to = next(self.f, self.pc);
        // (a test goes on past its jump, or where that goes)
        if matches!(self.f.code[self.pc].op(), Op::Eq | Op::Lt | Op::Le | Op::Test | Op::TestSet) {
            to = vec![self.pc + 2];
            to.extend(next(self.f, self.pc + 1));
        }
        to.into_iter().fold(Set::default(), |s, to| s.and(self.live[to])).less(gone)
    }

    // ---- registers ----

    /// `r`'s value put on Lua's stack: its code, by what `state` has of it
    fn stored(&mut self, state: &State, r: u32) -> String {
        let at = format!("base+{r}");
        match &state[r as usize].val {
            Val::Slot | Val::Argument => String::new(),
            Val::Constant(c) => self.constant(&at, &c.clone()),
            Val::Int(_, hi) if *hi > INT.1 => format!("setivalue({at}, (lua_Integer)u{r});"),
            Val::Int(..) => format!("setivalue({at}, i{r});"),
            Val::Float(single) => format!("setfltvalue({at}, {}{r});", if *single { 'f' } else { 'd' }),
            Val::Bool => format!("setbvalue({at}, b{r});"),
            Val::Object { twin: Some(t), .. } => format!("setobjs2s(L, {at}, base+{t});"),
            Val::Object { lot, .. } => format!("luaV_aotpushobject(L, {at}, p{r}, {lot}); base = ci->u.l.base;"),
            Val::There => format!("setobj2s(L, {at}, v{r});"),
            Val::Function(name, ..) | Val::Missing(name) | Val::Array(name) | Val::Library(name) => {
                let mut code = format!("Protect(luaV_aotglobal(L, cl->upvals[{}]->v, strs + {}, {at}));", self.env.unwrap(), (self.script.strings)(name));
                if let Val::Function(_, Some(field), _) = &state[r as usize].val {
                    write!(code, " Protect(luaV_aotgetstr(L, {at}, strs[{}], {at}));", (self.script.strings)(field)).unwrap();
                }
                code
            }
        }
    }

    /// Whether putting it there can run what else Lua has, or its collector.
    fn stirs(val: &Val) -> bool {
        matches!(val, Val::Object { twin: None, .. } | Val::Function(..) | Val::Missing(_) | Val::Array(_) | Val::Library(_))
    }

    /// The code that puts those of `which` that Lua's stack hasn't there, by what `state` has: first what's in Lua's
    /// tables, which the rest may move.
    fn store_all(&mut self, state: &State, which: Set) -> String {
        let mut rs: Vec<u32> = (0..state.len() as u32).filter(|r| which.has(*r) && !state[*r as usize].slot).collect();
        rs.sort_by_key(|r| (Self::stirs(&state[*r as usize].val), state[*r as usize].val != Val::There));
        rs.into_iter().map(|r| self.stored(state, r)).filter(|s| !s.is_empty()).collect::<Vec<_>>().join(" ")
    }

    /// `which` on Lua's stack from now on.
    fn store(&mut self, which: Set) {
        let stirs = (0..self.regs.len() as u32).any(|r| which.has(r) && !self.regs[r as usize].slot && Self::stirs(&self.regs[r as usize].val));
        let which = if stirs { which.and(self.theres()) } else { which };
        let state = self.regs.clone();
        let code = self.store_all(&state, which);
        if !code.is_empty() {
            self.emit(code);
        }
        for r in (0..self.regs.len() as u32).filter(|r| which.has(*r)) {
            let reg = &mut self.regs[r as usize];
            reg.slot = true;
            if matches!(reg.val, Val::There | Val::Function(..) | Val::Missing(_) | Val::Array(_) | Val::Library(_)) {
                reg.val = Val::Slot;
            }
        }
    }

    /// Those that are where Lua's tables have them, and will be looked at again
    fn theres(&self) -> Set {
        let mut s = Set::default();
        let live = self.live[self.pc].and(self.after());
        (0..self.regs.len() as u32).filter(|r| live.has(*r) && self.regs[*r as usize].val == Val::There).for_each(|r| s.add(r));
        s
    }

    /// Before what can change Lua's tables, or free one of the game's objects: what's there, and is looked at after it, is
    /// Lua's stack's from now on. (Before the code for its operands is made, as this can move those.)
    fn stir(&mut self) {
        let after = self.after();
        let mut s = Set::default();
        for r in 0..self.regs.len() as u32 {
            let there = match self.regs[r as usize].val {
                Val::There => true,
                Val::Object { lot, .. } => self.script.known.freed(lot),
                _ => false,
            };
            if there && after.has(r) {
                s.add(r);
            }
        }
        self.store(s);
        for r in (0..self.regs.len() as u32).filter(|r| s.has(*r)) {
            self.regs[r as usize].val = Val::Slot;
        }
    }

    /// `r` has this from now on (its C variable set already).
    fn set(&mut self, r: u32, val: Val) {
        self.has(r, false, val);
    }
    fn set_slot(&mut self, r: u32) {
        self.has(r, true, Val::Slot);
    }
    fn has(&mut self, r: u32, slot: bool, val: Val) {
        for reg in &mut self.regs {
            if let Val::Object { twin, .. } = &mut reg.val
                && *twin == Some(r)
            {
                *twin = None;
            }
        }
        self.same.retain(|&(a, b)| a != r && b != r);
        self.regs[r as usize] = Reg { slot, val };
        if self.captured.has(r) {
            self.store(Set::range(r, r + 1));
            self.regs[r as usize].val = Val::Slot;
        }
    }

    /// The C that puts constant `c` at `to`.
    fn constant(&self, to: &str, c: &Constant) -> String {
        match c {
            Constant::Nil => format!("setnilvalue({to});"),
            Constant::Boolean(b) => format!("setbvalue({to}, {});", *b as u8),
            Constant::Integer(x) => format!("setivalue({to}, {});", super::lua_c::c_integer(*x)),
            Constant::Float(x) => format!("setfltvalue({to}, luaV_aotfloat({:#018x}ULL));", x.to_bits()),
            Constant::String(s) => format!("setsvalue2s(L, {to}, strs[{}]);", (self.script.strings)(s)),
        }
    }

    // ---- going on in the other form ----

    /// Where to go when something isn't as it should be: `mistaken` if it's what's been taken for granted of a value.
    fn bail(&mut self, mistaken: bool) -> String {
        let state = self.regs.clone();
        let code = self.store_all(&state, self.live[self.pc]);
        let pc = self.pc;
        let at = self.bails.iter().position(|b| *b == (code.clone(), pc, mistaken)).unwrap_or_else(|| {
            self.bails.push((code, pc, mistaken));
            self.bails.len() - 1
        });
        format!("goto B{at}")
    }
    fn bail_if(&mut self, cond: &str) {
        let bail = self.bail(true);
        self.emit(format!("if (laot_rarely({cond})) {bail};"));
    }

    // ---- operands ----

    fn operand(&self, x: u32) -> Val {
        match rk(x) {
            Rk::Constant(k) => Val::Constant(self.f.constants[k as usize].clone()),
            Rk::Register(r) => self.regs[r as usize].val.clone(),
        }
    }

    /// Operands that Lua has nowhere put on its stack: before any of them is a `value`, as that can move the others.
    fn place(&mut self, xs: &[u32]) {
        let mut which = Set::default();
        for x in xs {
            if let Rk::Register(r) = rk(*x)
                && let Reg { slot: false, val } = &self.regs[r as usize]
                && !matches!(val, Val::There | Val::Constant(_))
            {
                which.add(r);
            }
        }
        self.store(which);
    }

    /// R[r] where Lua can look for it as a table: one that's a constant isn't (nil, what a function the console hasn't gives),
    /// and is put in its place, for Lua's error to name it.
    fn table(&mut self, r: u32) {
        if matches!(self.regs[r as usize], Reg { slot: false, val: Val::Constant(_) }) {
            self.store(Set::range(r, r + 1));
        }
        self.place(&[r]);
    }

    /// An operand's TValue: what to declare for it, and its address.
    fn value(&self, x: u32, name: &str) -> (String, String) {
        let constant = |g: &Self, c: &Constant| (format!("TValue {name}; {} ", g.constant(&format!("&{name}"), c)), format!("&{name}"));
        match rk(x) {
            Rk::Constant(k) => constant(self, &self.f.constants[k as usize].clone()),
            Rk::Register(r) => match &self.regs[r as usize] {
                Reg { slot: true, .. } => (String::new(), format!("base+{r}")),
                Reg { val: Val::There, .. } => (String::new(), format!("v{r}")),
                Reg { val: Val::Constant(c), .. } => constant(self, &c.clone()),
                Reg { val, .. } => unreachable!("{val:?} isn't anywhere"),
            },
        }
    }

    /// Where Lua has a value nothing's known of: a slot's or a table's.
    fn there(&self, x: u32) -> Option<String> {
        match rk(x) {
            Rk::Register(r) => match &self.regs[r as usize] {
                Reg { val: Val::There, .. } => Some(format!("v{r}")),
                Reg { val: Val::Slot | Val::Argument, .. } => Some(format!("base+{r}")),
                _ => None,
            },
            _ => None,
        }
    }

    /// An operand that's a number, by what's known of it.
    fn number(&self, x: u32) -> Option<Number> {
        let r = if let Rk::Register(r) = rk(x) { r } else { 0 };
        match self.operand(x) {
            Val::Constant(Constant::Integer(i)) if within(i, i, (INT.0, UINT.1)) => Some(Number::Int(c_int(i), i, i)),
            Val::Constant(Constant::Float(n)) => Some(Number::Float(c_float(n))),
            Val::Int(lo, hi) => Some(Number::Int(format!("{}{r}", if hi > INT.1 { 'u' } else { 'i' }), lo, hi)),
            Val::Float(true) => Some(Number::Float(format!("(lua_Number)f{r}"))),
            Val::Float(false) => Some(Number::Float(format!("d{r}"))),
            _ => None,
        }
    }

    /// An operand as a double: one nothing's known of looked at.
    fn double(&mut self, x: u32) -> Option<String> {
        if let Some(n) = self.number(x) {
            return Some(as_double(&n));
        }
        let at = self.there(x)?;
        let n = self.temporary('d');
        self.bail_if(&format!("!luaV_aotnumber({at}, &{n})"));
        Some(n)
    }

    /// An operand as coopdx's functions take one for an integer of theirs (smlua_to_integer), its low 32 bits.
    fn integer(&mut self, x: u32) -> Option<String> {
        match self.operand(x) {
            Val::Constant(Constant::Boolean(b)) => return Some((b as u8).to_string()),
            Val::Constant(Constant::Float(n)) => return (n > INT.0 as f64 && n < INT.1 as f64).then(|| c_int(n as i64)),
            Val::Bool => return Some(format!("b{x}")),
            _ => {}
        }
        match self.number(x) {
            Some(Number::Int(e, ..)) => Some(e),
            Some(Number::Float(e)) => {
                let n = self.temporary('d');
                self.emit(format!("{n} = {e};"));
                self.bail_if(&format!("!({n} > -2147483648.0 && {n} < 2147483648.0)"));
                Some(format!("(int){n}"))
            }
            None => {
                let at = self.there(x)?;
                let i = self.temporary('i');
                self.bail_if(&format!("!luaV_aotinteger({at}, &{i})"));
                Some(i)
            }
        }
    }

    /// An operand as a float of theirs (smlua_to_number).
    fn single(&mut self, x: u32) -> Option<String> {
        match self.operand(x) {
            Val::Constant(Constant::Boolean(b)) => Some(format!("{}.0f", b as u8)),
            Val::Bool => Some(format!("(float)b{x}")),
            Val::Float(true) => Some(format!("f{x}")),
            _ => self.double(x).map(|n| format!("(float)({n})")),
        }
    }

    /// The address of the object of kind `lot` that an operand is; one nothing's known of looked at, and known from now on.
    fn object(&mut self, r: u32, lot: u32) -> Option<String> {
        match self.regs[r as usize].val.clone() {
            Val::Object { lot: l, null, twin } if l == lot => {
                if null {
                    self.bail_if(&format!("p{r} == 0"));
                    self.regs[r as usize].val = Val::Object { lot, null: false, twin };
                }
                Some(format!("p{r}"))
            }
            Val::Slot | Val::Argument | Val::There => {
                let at = self.there(r).unwrap();
                let p = self.temporary('p');
                self.emit(format!("{p} = luaV_aotobject({at}, {lot});"));
                self.bail_if(&format!("{p} == 0"));
                if !self.captured.has(r) {
                    let others: Vec<u32> = self.same.iter().filter(|(a, b)| *a == r || *b == r).map(|(a, b)| a + b - r).collect();
                    for other in others {
                        let reg = &self.regs[other as usize];
                        if reg.val == Val::There || (reg.slot && matches!(reg.val, Val::Slot | Val::Argument)) {
                            let own = self.var('p', other);
                            self.emit(format!("{own} = {p};"));
                            self.regs[other as usize].val = Val::Object { lot, null: false, twin: None };
                        }
                    }
                    let own = self.var('p', r);
                    self.emit(format!("{own} = {p};"));
                    self.regs[r as usize].val = Val::Object { lot, null: false, twin: None };
                    return Some(own);
                }
                Some(p)
            }
            _ => None,
        }
    }

    /// The kind of object an argument is, by the names of the fields looked for in it till it's another's.
    fn guess(&self, r: u32) -> Option<u32> {
        if self.regs[r as usize].val != Val::Argument {
            return None;
        }
        let mut names = BTreeSet::new();
        for i in &self.f.code[self.pc..] {
            let name = match i.op() {
                Op::GetTable if i.b() == r => text(self.f, i.c()),
                Op::SetTable if i.a() == r => text(self.f, i.b()),
                _ => None,
            };
            if let Some(name) = name {
                names.insert(String::from_utf8_lossy(name).into_owned());
            }
            if uses(self.f, *i).1.has(r) {
                break;
            }
        }
        let known = self.script.known;
        let kinds: Vec<u32> = known.fields.iter().filter(|(k, f)| **k != FREED_KINDS && names.iter().all(|n| f.contains_key(n))).map(|(k, _)| *k).collect();
        match kinds[..] {
            [kind] => Some(kind),
            _ if names.is_empty() => None,
            _ => known.given.iter().copied().find(|k| kinds.contains(k)),
        }
    }

    /// The object of the game's an operand is (or, by its fields, should be), and its kind.
    fn object_known(&mut self, r: u32) -> Option<(String, u32)> {
        let lot = match self.regs[r as usize].val {
            Val::Object { lot, .. } => lot,
            _ => self.guess(r)?,
        };
        Some((self.object(r, lot)?, lot))
    }

    /// Where the code has the address of one of the console's functions, arrays or objects.
    fn link(&mut self, at: usize) -> String {
        self.links = true;
        let i = self.script.links.iter().position(|l| *l == at).unwrap_or_else(|| {
            self.script.links.push(at);
            self.script.links.len() - 1
        });
        format!("links[{i}]")
    }

    // ---- ways ----

    fn edge(&mut self, to: usize) -> usize {
        self.out.push(String::new());
        let hole = self.out.len() - 1;
        let state = self.regs.clone();
        self.edges.entry(to).or_default().push(Edge { state, hole });
        hole
    }

    /// Go to `to` with what's known now.
    fn go(&mut self, to: usize) {
        if to <= self.pc {
            let start = self.starts[&to].clone();
            self.settle(to, &start);
        } else {
            self.edge(to);
        }
        self.emit(format!("goto L{to};"));
    }

    /// What a loop's start, `start`, takes for granted made so.
    fn settle(&mut self, to: usize, start: &State) {
        let mut which = Set::default();
        for r in (0..self.regs.len() as u32).filter(|r| self.live[to].has(*r)) {
            if start[r as usize].slot && !self.regs[r as usize].slot {
                which.add(r);
            }
            if !start[r as usize].slot {
                debug_assert!(std::mem::discriminant(&start[r as usize].val) == std::mem::discriminant(&self.regs[r as usize].val), "{:?} {:?}", start[r as usize], self.regs[r as usize]);
            }
        }
        let state = self.regs.clone();
        let code = self.store_all(&state, which);
        if !code.is_empty() {
            self.emit(code);
        }
    }

    /// What's known where these ways meet, at `to`: what isn't the same in all of them is put on Lua's stack in each. `stays`:
    /// whether what's known of a register can stay (a loop's start's).
    fn meet(&mut self, to: usize, edges: Vec<Edge>, stays: &dyn Fn(u32) -> bool) -> State {
        let n = self.regs.len();
        let mut state = vec![Reg { slot: false, val: Val::Slot }; n];
        let mut stored: Vec<Set> = vec![Set::default(); edges.len()];
        let mut given = vec![String::new(); edges.len()];
        let live = self.live[to];
        for r in (0..n as u32).filter(|r| live.has(*r)) {
            let regs: Vec<&Reg> = edges.iter().map(|e| &e.state[r as usize]).collect();
            let slot = regs.iter().all(|x| x.slot);
            let val = if stays(r) { self.same(r, &regs) } else { None };
            match val {
                Some((val, codes)) => {
                    codes.into_iter().zip(&mut given).for_each(|(c, g)| *g += &c);
                    state[r as usize] = Reg { slot, val };
                }
                None => {
                    stored.iter_mut().for_each(|s| s.add(r));
                    state[r as usize] = Reg { slot: true, val: if stays(r) && regs.iter().all(|x| x.val == Val::Argument) { Val::Argument } else { Val::Slot } };
                }
            }
        }
        for ((e, which), given) in edges.into_iter().zip(stored).zip(given) {
            let code = self.store_all(&e.state, which);
            // (a twin's own slot may be another's by then)
            self.out[e.hole] = [code, given].into_iter().filter(|s| !s.is_empty()).map(|s| format!("  {s}\n")).collect();
        }
        for reg in &mut state {
            if let Val::Object { twin, .. } = &mut reg.val {
                *twin = None;
            }
        }
        state
    }

    /// What `regs`, a register's on each way, have in common that needs no slot, and what each way has to do for it.
    fn same(&mut self, r: u32, regs: &[&Reg]) -> Option<(Val, Vec<String>)> {
        let none = || vec![String::new(); regs.len()];
        if self.captured.has(r) || regs.iter().any(|x| matches!(x.val, Val::Slot | Val::Argument | Val::There)) {
            return None;
        }
        if regs.iter().all(|x| x.val == regs[0].val) {
            return Some((regs[0].val.clone(), none()));
        }
        // integers: in one variable
        let ranges: Option<Vec<(i64, i64)>> = regs
            .iter()
            .map(|x| match &x.val {
                Val::Constant(Constant::Integer(i)) => Some((*i, *i)),
                Val::Int(lo, hi) => Some((*lo, *hi)),
                _ => None,
            })
            .collect();
        if let Some(ranges) = ranges {
            let (lo, hi) = ranges.iter().fold((i64::MAX, i64::MIN), |(a, b), (lo, hi)| (a.min(*lo), b.max(*hi)));
            let kind = if within(lo, hi, INT) {
                'i'
            } else if within(lo, hi, UINT) {
                'u'
            } else {
                return None;
            };
            let var = self.var(kind, r);
            let codes = regs.iter().map(|x| match &x.val {
                Val::Constant(Constant::Integer(i)) => format!("{var} = {};", c_int(*i)),
                Val::Int(_, hi) if (*hi > INT.1) != (kind == 'u') => format!("{var} = i{r};"),
                _ => String::new(),
            });
            return Some((Val::Int(lo, hi), codes.collect()));
        }
        // floats
        if regs.iter().all(|x| matches!(x.val, Val::Float(_) | Val::Constant(Constant::Float(_)))) {
            let var = self.var('d', r);
            let codes = regs.iter().map(|x| match &x.val {
                Val::Constant(Constant::Float(n)) => format!("{var} = {};", c_float(*n)),
                Val::Float(true) => format!("{var} = f{r};"),
                _ => String::new(),
            });
            return Some((Val::Float(false), codes.collect()));
        }
        if regs.iter().all(|x| matches!(x.val, Val::Bool | Val::Constant(Constant::Boolean(_)))) {
            let var = self.var('b', r);
            let codes = regs.iter().map(|x| match &x.val {
                Val::Constant(Constant::Boolean(b)) => format!("{var} = {};", *b as u8),
                _ => String::new(),
            });
            return Some((Val::Bool, codes.collect()));
        }
        // one of the game's objects, or nil
        let lots: BTreeSet<u32> = regs.iter().filter_map(|x| if let Val::Object { lot, .. } = x.val { Some(lot) } else { None }).collect();
        if lots.len() == 1 && regs.iter().all(|x| matches!(x.val, Val::Object { .. } | Val::Constant(Constant::Nil))) {
            let lot = *lots.first().unwrap();
            let null = regs.iter().any(|x| !matches!(x.val, Val::Object { null: false, .. }));
            let codes = regs.iter().map(|x| if x.val == Val::Constant(Constant::Nil) { format!("p{r} = 0;") } else { String::new() });
            return Some((Val::Object { lot, null, twin: None }, codes.collect()));
        }
        None
    }

    /// What stays known at the start of a loop, from its first instruction to its last: the registers none of them writes,
    /// but for what a call may free.
    fn unwritten(&self, from: usize, to: usize) -> Set {
        let mut written = Set::default();
        for i in &self.f.code[from..=to] {
            written = written.and(uses(self.f, *i).1).and(sometimes(*i));
        }
        Set::range(0, self.regs.len() as u32).less(written)
    }

    fn steady(&self, val: &Val) -> bool {
        match val {
            Val::Object { lot, .. } => !self.script.known.freed(*lot),
            _ => true,
        }
    }

    /// The state at the start of a loop that's come to at its end first (a `for`'s), from that before it.
    fn start(&mut self, from: usize, to: usize) {
        let unwritten = self.unwritten(from, to);
        // (all else on Lua's stack before it: its end is one way there)
        let mut which = Set::default();
        for r in (0..self.regs.len() as u32).filter(|r| self.live[from].has(*r)) {
            if !unwritten.has(r) || !self.steady(&self.regs[r as usize].val) || matches!(self.regs[r as usize].val, Val::There | Val::Slot | Val::Argument) {
                which.add(r);
            }
        }
        // (what isn't written, and isn't on Lua's stack, is known at both ends; the rest is on it at the end of each turn)
        let mut keep = which;
        for r in 0..self.regs.len() as u32 {
            if !unwritten.has(r) {
                keep.remove(r);
            }
        }
        self.store(keep);
        let mut state = self.regs.clone();
        for r in 0..state.len() as u32 {
            let reg = &mut state[r as usize];
            if which.has(r) {
                *reg = Reg { slot: true, val: if reg.val == Val::Argument && unwritten.has(r) { Val::Argument } else { Val::Slot } };
            } else if !self.live[from].has(r) {
                *reg = Reg { slot: false, val: Val::Slot };
            } else if let Val::Object { twin, .. } = &mut reg.val {
                *twin = None;
            }
        }
        self.starts.insert(from, state);
    }

    // ---- the function ----

    fn all(&mut self) -> Option<()> {
        let code = &self.f.code;
        let n = code.len();
        // where loops start, and their last instructions; and those come to at their end first: from what
        let mut loops: HashMap<usize, usize> = HashMap::new();
        let mut ends: HashMap<usize, (usize, usize)> = HashMap::new();
        for (pc, i) in code.iter().enumerate() {
            if matches!(i.op(), Op::Jmp | Op::ForLoop | Op::TForLoop) && i.sbx() < 0 {
                let to = (pc as i64 + 1 + i64::from(i.sbx())) as usize;
                let last = loops.entry(to).or_insert(pc);
                *last = pc.max(*last);
                if i.op() != Op::Jmp {
                    // a `for`'s first instruction comes after the one that goes to its end
                    let before = code[to.checked_sub(1)?];
                    let goes = next(self.f, to - 1);
                    let (op, end) = if i.op() == Op::ForLoop { (Op::ForPrep, pc) } else { (Op::Jmp, pc - 1) };
                    if before.op() != op || goes != [end] {
                        return None;
                    }
                    ends.insert(to - 1, (to, pc));
                }
            }
        }
        let mut on = true;
        for pc in 0..n {
            if self.tables.has(pc) {
                continue;
            }
            let ways = self.edges.remove(&pc).unwrap_or_default();
            self.pc = pc;
            if !on || !ways.is_empty() || self.starts.contains_key(&pc) || loops.contains_key(&pc) {
                self.same.clear();
            }
            if let Some(state) = self.starts.get(&pc) {
                // a `for`'s first instruction: only its end goes there
                if on || !ways.is_empty() {
                    return None;
                }
                self.regs = state.clone();
                self.out.push(format!(" L{pc}:;\n"));
            } else if let Some(last) = loops.get(&pc) {
                let mut ways = ways;
                if on {
                    self.edge(pc);
                    ways.extend(self.edges.remove(&pc).unwrap());
                }
                if ways.is_empty() {
                    continue; // (never come to)
                }
                let unwritten = self.unwritten(pc, *last);
                let steady: Vec<bool> = (0..self.regs.len()).map(|r| ways.iter().all(|w| self.steady(&w.state[r].val))).collect();
                self.regs = self.meet(pc, ways, &|r| unwritten.has(r) && steady[r as usize]);
                self.starts.insert(pc, self.regs.clone());
                self.out.push(format!(" L{pc}:;\n"));
            } else if !ways.is_empty() {
                let mut ways = ways;
                if on {
                    self.edge(pc);
                    ways.extend(self.edges.remove(&pc).unwrap());
                }
                if ways.len() == 1 {
                    self.regs = ways.pop().unwrap().state;
                } else {
                    self.regs = self.meet(pc, ways, &|_| true);
                }
                self.out.push(format!(" L{pc}:;\n"));
            } else if !on {
                continue; // (never come to)
            }
            // (those no one looks at any more)
            for r in 0..self.regs.len() as u32 {
                if !self.live[pc].has(r) {
                    self.regs[r as usize] = Reg { slot: false, val: Val::Slot };
                }
            }
            self.out.push(format!("  /* {pc}: {:?} */\n", code[pc]));
            if let Some((from, to)) = ends.get(&pc) {
                on = self.loop_starts(code[pc], *from, *to);
            } else {
                on = self.instruction(code[pc])?;
            }
        }
        if on || !self.edges.is_empty() {
            return None;
        }
        Some(())
    }

    /// The instruction before a `for`'s first, which goes to its end.
    fn loop_starts(&mut self, i: Instruction, from: usize, to: usize) -> bool {
        let a = i.a();
        if i.op() == Op::Jmp {
            self.start(from, to);
            self.go(to - 1);
            return false;
        }
        // of integers, its step known: its variable an int, that no turn takes past one
        if let (Some(Number::Int(init, lo, hi)), Some(Number::Int(_, least, most)), Some(Number::Int(_, step, _))) = (self.number(a), self.number(a + 1), self.number(a + 2))
            && step != 0
            && self.regs[a as usize + 2].val == Val::Constant(Constant::Integer(step))
            && [lo, hi, least, most, lo - step, hi - step, least + step, most + step].iter().all(|x| within(*x, *x, INT))
        {
            let var = self.var('i', a);
            self.emit(format!("{var} = {init} - {};", c_int(step)));
            let turns = if step > 0 { (lo, most.max(lo)) } else { (least.min(hi), hi) };
            // (what's known at the end: before the first turn, and after each)
            let range = Val::Int(turns.0.min(lo - step).min(hi - step), turns.1.max(lo - step).max(hi - step));
            self.set(a, range.clone());
            self.start(from, to);
            let start = self.starts.get_mut(&from).unwrap();
            start[a as usize] = Reg { slot: false, val: range.clone() };
            start[a as usize + 1] = Reg { slot: false, val: self.regs[a as usize + 1].val.clone() };
            start[a as usize + 2] = Reg { slot: false, val: self.regs[a as usize + 2].val.clone() };
            start[a as usize + 3] = if self.captured.has(a + 3) { Reg { slot: true, val: Val::Slot } } else { Reg { slot: false, val: Val::Int(turns.0, turns.1) } };
            self.turns.insert(to, turns);
            self.go(to);
            return false;
        }
        let whole = matches!((self.number(a), self.number(a + 2)), (Some(Number::Int(..)), Some(Number::Int(_, step, _))) if step.abs() <= 16 && step != 0);
        self.store(Set::range(a, a + 3));
        self.emit(format!("luaV_forprep(L, base+{a});"));
        (a..a + 3).for_each(|r| self.set_slot(r));
        self.start(from, to);
        let start = self.starts.get_mut(&from).unwrap();
        (a..a + 4).for_each(|r| start[r as usize] = Reg { slot: true, val: Val::Slot });
        if whole && !self.captured.has(a + 3) {
            // (an integer, as its first is; and it can't be past an int's: there's no time for as many turns)
            start[a as usize + 3].val = Val::Int(INT.0, INT.1);
        }
        self.go(to);
        false
    }

    /// One instruction: its C, and what's known after it. Whether it goes on to the next.
    fn instruction(&mut self, i: Instruction) -> Option<bool> {
        let (a, b, c) = (i.a(), i.b(), i.c());
        let pc = self.pc;
        let jump = |pc: usize, i: Instruction| (pc as i64 + 1 + i64::from(i.sbx())) as usize;
        match i.op() {
            Op::Move => self.copy(a, b),
            Op::LoadK => self.set(a, Val::Constant(self.f.constants[i.bx() as usize].clone())),
            Op::LoadKx => self.set(a, Val::Constant(self.f.constants[self.f.code[pc + 1].ax() as usize].clone())),
            Op::LoadBool => {
                self.set(a, Val::Constant(Constant::Boolean(b != 0)));
                if c != 0 {
                    self.go(pc + 2);
                    return Some(false);
                }
            }
            Op::LoadNil => (a..=a + b).for_each(|r| self.set(r, Val::Constant(Constant::Nil))),
            Op::GetUpval => {
                let v = self.var('v', a);
                self.emit(format!("{v} = cl->upvals[{b}]->v;"));
                self.set(a, Val::There);
            }
            Op::GetTabUp => match super::lua_c::global(self.f, self.env, i) {
                Some(name) => self.global(a, &name.to_vec()),
                None => match self.captured_field(b, c) {
                    Some((p, field)) => self.load(a, &p, field),
                    None => self.index(a, Err(format!("cl->upvals[{b}]->v")), c),
                },
            },
            Op::GetTable => self.get(a, b, c),
            Op::SetTabUp => {
                if !matches!(self.captured_field(a, b), Some((p, field)) if !field.immutable && self.save(&p, field, c)) {
                    self.put(Err(format!("cl->upvals[{a}]->v")), b, c);
                }
            }
            Op::SetUpval => self.set_upvalue(a, b),
            Op::SetTable => self.set_field(a, b, c),
            Op::NewTable => {
                self.stir();
                self.emit(match self.tables.written.contains_key(&pc) || self.tables.records.contains_key(&pc) {
                    true => super::lua_c::new_table(self.tables, pc, &format!("base+{a}"), self.name),
                    false => format!("Protect(luaV_aotnewtable(L, base+{a}, {}, {}));", super::lua_c::fb2int(b), super::lua_c::fb2int(c)),
                });
                self.set_slot(a);
            }
            Op::SelfOp => {
                self.store(Set::range(b, b + 1));
                self.place(&[c]);
                self.stir();
                let (declare, key) = match text(self.f, c) {
                    Some(s) => (String::new(), format!("strs[{}]", (self.script.strings)(s))),
                    None => {
                        let (declare, at) = self.value(c, "kc");
                        (declare, format!("tsvalue({at})"))
                    }
                };
                self.emit(format!("{{ {declare}Protect(luaV_aotself(L, base+{a}, base+{b}, {key})); }}"));
                self.set_slot(a);
                self.set_slot(a + 1);
            }
            Op::Add | Op::Sub | Op::Mul | Op::Div | Op::Mod | Op::IDiv | Op::Pow | Op::BAnd | Op::BOr | Op::BXor | Op::Shl | Op::Shr => self.binary(i.op(), a, b, c),
            Op::Unm => match self.number(b) {
                Some(Number::Int(e, lo, hi)) if within(-hi, -lo, INT) => self.int(a, &format!("-{e}"), -hi, -lo),
                Some(Number::Float(e)) => self.float(a, &format!("-({e})")),
                _ => self.unary("luaV_aotunm", a, b),
            },
            Op::BNot => match self.number(b) {
                Some(Number::Int(e, lo, hi)) if within(lo, hi, INT) => self.int(a, &format!("~{e}"), !hi, !lo),
                _ => self.unary("luaV_aotbnot", a, b),
            },
            Op::Not => match self.truth(b) {
                Cond::Known(t) => self.set(a, Val::Constant(Constant::Boolean(!t))),
                Cond::Is(e) => {
                    let var = self.var('b', a);
                    self.emit(format!("{var} = !({e});"));
                    self.set(a, Val::Bool);
                }
            },
            Op::Len => match (self.operand(b), self.there(b)) {
                (Val::Constant(Constant::String(s)), _) => self.set(a, Val::Constant(Constant::Integer(s.len() as i64))),
                (_, Some(at)) => {
                    let n = self.temporary('i');
                    self.emit(format!("{n} = luaV_aotlength({at});"));
                    self.bail_if(&format!("{n} < 0"));
                    self.int(a, &n, 0, LONGEST);
                }
                _ => self.unary("luaV_objlen", a, b),
            },
            Op::Concat => {
                self.store(Set::range(b, c + 1));
                self.stir();
                self.emit(format!("Protect(luaV_aotconcat(L, {a}, {b}, {c}));"));
                (b..=c).for_each(|r| self.has(r, false, Val::Slot));
                self.set_slot(a);
            }
            Op::Jmp => {
                if a != 0 {
                    self.emit(format!("luaF_close(L, base+{});", a - 1));
                }
                self.go(jump(pc, i));
                return Some(false);
            }
            Op::Eq | Op::Lt | Op::Le | Op::Test | Op::TestSet => {
                // as many turns as it's true, the jump after it; else past that
                let after = self.f.code[pc + 1];
                let cond = match i.op() {
                    Op::Eq => self.equal(b, c),
                    Op::Lt | Op::Le => self.less(i.op(), b, c),
                    Op::Test => self.truth(a),
                    _ => self.truth(b),
                };
                let wanted = if matches!(i.op(), Op::Test | Op::TestSet) { c != 0 } else { a != 0 };
                let cond = match cond {
                    Cond::Known(t) => Cond::Known(t == wanted),
                    Cond::Is(e) if wanted => Cond::Is(e),
                    Cond::Is(e) => Cond::Is(format!("!({e})")),
                };
                let to = if after.a() == 0 { jump(pc + 1, after) } else { pc + 1 };
                let on = match cond {
                    Cond::Known(false) => true,
                    Cond::Known(true) => {
                        if i.op() == Op::TestSet {
                            self.copy(a, b);
                        }
                        self.go(to);
                        false
                    }
                    Cond::Is(e) => {
                        self.emit(format!("if ({e}) {{"));
                        let state = self.regs.clone();
                        if i.op() == Op::TestSet {
                            self.copy(a, b);
                        }
                        self.go(to);
                        self.regs = state;
                        self.same.clear();
                        self.emit("}");
                        true
                    }
                };
                if on {
                    self.go(pc + 2);
                }
                return Some(false);
            }
            Op::Call | Op::TailCall => self.call(i),
            Op::Return => {
                if b != 0 {
                    self.store(Set::range(a, a + b - 1));
                }
                let close = if self.f.functions.is_empty() { "" } else { " luaF_close(L, base);" };
                let n = if b != 0 { format!("{}", b - 1) } else { "cast_int(L->top - ra)".into() };
                self.emit(format!("{{ StkId ra = base+{a};{close} luaD_poscall(L, ci, ra, {n}); return; }}"));
                return Some(false);
            }
            Op::ForLoop => {
                let to = jump(pc, i);
                let state;
                if let Some(turns) = self.turns.get(&pc).copied() {
                    let (Val::Constant(Constant::Integer(step)), Some(Number::Int(limit, ..))) = (self.regs[a as usize + 2].val.clone(), self.number(a + 1)) else { return None };
                    let var = self.var('i', a + 3);
                    self.emit(format!("i{a} += {}; if (i{a} {} {limit}) {{ {var} = i{a};", c_int(step), if step > 0 { "<=" } else { ">=" }));
                    state = self.regs.clone();
                    self.set(a + 3, Val::Int(turns.0, turns.1));
                } else {
                    self.emit(format!("if (luaV_aotforloop(L, base+{a})) {{"));
                    state = self.regs.clone();
                    self.set_slot(a + 3);
                    if let Val::Int(..) = self.starts[&to][a as usize + 3].val {
                        let var = self.var('i', a + 3);
                        self.emit(format!("{var} = (int)ivalue(base+{});", a + 3));
                    }
                }
                self.go(to);
                self.regs = state;
                self.emit("}");
            }
            Op::ForPrep => return None,
            Op::TForCall => {
                self.store(Set::range(a, a + 3));
                self.stir();
                self.emit(format!("Protect(luaV_aottforcall(L, base+{a}, {c}));"));
                (a + 3..self.regs.len() as u32).for_each(|r| self.has(r, r < a + 3 + c, Val::Slot));
            }
            Op::TForLoop => {
                let cond = self.equal_nil(a + 1);
                let cond = match cond {
                    Cond::Known(t) => Cond::Known(!t),
                    Cond::Is(e) => Cond::Is(format!("!({e})")),
                };
                let to = jump(pc, i);
                let Cond::Is(e) = cond else { return None };
                self.emit(format!("if ({e}) {{"));
                let state = self.regs.clone();
                self.copy(a, a + 1);
                self.go(to);
                self.regs = state;
                self.same.clear();
                self.emit("}");
            }
            Op::SetList => {
                if b != 0 {
                    self.store(Set::range(a, a + b + 1));
                } else {
                    self.store(Set::range(a, a + 1));
                }
                self.stir();
                let c = if c != 0 { c } else { self.f.code[pc + 1].ax() };
                self.emit(format!("luaV_setlist(L, ci, base+{a}, {b}, {c});"));
            }
            Op::Closure => {
                self.stir();
                self.emit(format!("Protect(luaV_closure(L, cl, {}, base, base+{a}));", i.bx()));
                self.set_slot(a);
            }
            Op::VarArg => return None,
            Op::ExtraArg => {}
        }
        Some(true)
    }

    fn int(&mut self, r: u32, e: &str, lo: i64, hi: i64) {
        if lo == hi {
            return self.set(r, Val::Constant(Constant::Integer(lo)));
        }
        let var = self.var(if hi > INT.1 { 'u' } else { 'i' }, r);
        self.emit(format!("{var} = {e};"));
        self.set(r, Val::Int(lo, hi));
    }

    fn float(&mut self, r: u32, e: &str) {
        let var = self.var('d', r);
        self.emit(format!("{var} = {e};"));
        self.set(r, Val::Float(false));
    }

    /// R[a] = R[b]
    fn copy(&mut self, a: u32, b: u32) {
        let from = self.regs[b as usize].clone();
        let kind = match &from.val {
            Val::Slot | Val::Argument => {
                self.emit(format!("setobjs2s(L, base+{a}, base+{b});"));
                self.has(a, true, from.val);
                return self.alike(a, b);
            }
            Val::Int(_, hi) => Some(if *hi > INT.1 { 'u' } else { 'i' }),
            Val::Float(single) => Some(if *single { 'f' } else { 'd' }),
            Val::Bool => Some('b'),
            Val::Object { .. } => Some('p'),
            Val::There => Some('v'),
            _ => None,
        };
        if let Some(kind) = kind {
            let var = self.var(kind, a);
            self.emit(format!("{var} = {kind}{b};"));
        }
        let val = match from.val {
            Val::Object { lot, null, twin } => Val::Object { lot, null, twin: if from.slot { Some(b) } else { twin } },
            val => val,
        };
        self.set(a, val);
        self.alike(a, b);
    }
    fn alike(&mut self, a: u32, b: u32) {
        if a != b && !self.captured.has(a) && !self.captured.has(b) {
            self.same.push((a, b));
        }
    }

    /// Whether R[r] is neither nil nor false.
    fn truth(&mut self, r: u32) -> Cond {
        match &self.regs[r as usize].val {
            Val::Constant(c) => Cond::Known(!matches!(c, Constant::Nil | Constant::Boolean(false))),
            Val::Bool => Cond::Is(format!("b{r}")),
            Val::Object { null: true, .. } => Cond::Is(format!("p{r} != 0")),
            Val::Slot | Val::Argument | Val::There => Cond::Is(format!("!l_isfalse({})", self.there(r).unwrap())),
            _ => Cond::Known(true),
        }
    }

    fn equal_nil(&mut self, r: u32) -> Cond {
        match &self.regs[r as usize].val {
            Val::Constant(c) => Cond::Known(*c == Constant::Nil),
            Val::Object { null: true, .. } => Cond::Is(format!("p{r} == 0")),
            Val::Slot | Val::Argument | Val::There => Cond::Is(format!("ttisnil({})", self.there(r).unwrap())),
            _ => Cond::Known(false),
        }
    }

    fn equal(&mut self, b: u32, c: u32) -> Cond {
        if let (Some(x), Some(y)) = (self.number(b), self.number(c)) {
            return compare("==", &x, &y);
        }
        for (x, y) in [(b, c), (c, b)] {
            let known = self.operand(y);
            match (&known, rk(x)) {
                (Val::Constant(Constant::Nil), Rk::Register(r)) => return self.equal_nil(r),
                _ => {}
            }
            let Some(at) = self.there(x) else { continue };
            if let Some(n) = self.number(y) {
                return Cond::Is(match n {
                    Number::Int(e, lo, hi) if within(lo, hi, INT) => format!("luaV_aoteqint({at}, {e})"),
                    n => format!("luaV_aoteqnum({at}, {})", as_double(&n)),
                });
            }
            match &known {
                Val::Constant(Constant::Boolean(t)) => return Cond::Is(format!("(ttisboolean({at}) && bvalue({at}) == {})", *t as u8)),
                Val::Bool => return Cond::Is(format!("(ttisboolean({at}) && bvalue({at}) == b{y})")),
                Val::Constant(Constant::String(s)) if s.len() <= super::lua_c::MAX_SHORT => {
                    return Cond::Is(format!("(ttisshrstring({at}) && tsvalue({at}) == strs[{}])", (self.script.strings)(s)));
                }
                _ => {}
            }
        }
        match (self.operand(b), self.operand(c)) {
            (Val::Object { lot, .. }, Val::Object { lot: l, .. }) if lot == l => Cond::Is(format!("p{b} == p{c}")),
            (Val::Bool, Val::Bool) => Cond::Is(format!("b{b} == b{c}")),
            (Val::Bool, Val::Constant(Constant::Boolean(t))) => Cond::Is(format!("b{b} == {}", t as u8)),
            (Val::Constant(Constant::Boolean(t)), Val::Bool) => Cond::Is(format!("b{c} == {}", t as u8)),
            (Val::Constant(x), Val::Constant(y)) if !matches!((&x, &y), (Constant::Integer(_), Constant::Float(_)) | (Constant::Float(_), Constant::Integer(_))) => Cond::Known(x == y),
            _ => self.compared("luaV_equalobj", b, c),
        }
    }

    fn less(&mut self, op: Op, b: u32, c: u32) -> Cond {
        let sign = if op == Op::Lt { "<" } else { "<=" };
        let known = (self.number(b), self.number(c));
        if let (Some(x), Some(y)) = &known {
            return compare(sign, x, y);
        }
        // a number and what must be one
        if (known.0.is_some() || known.1.is_some())
            && let (Some(x), Some(y)) = (self.double(b), self.double(c))
        {
            return Cond::Is(format!("{x} {sign} {y}"));
        }
        self.compared(if op == Op::Lt { "luaV_lessthan" } else { "luaV_lessequal" }, b, c)
    }

    /// Compared as the other form does.
    fn compared(&mut self, function: &str, b: u32, c: u32) -> Cond {
        self.place(&[b, c]);
        self.stir();
        let ((db, vb), (dc, vc)) = (self.value(b, "kb"), self.value(c, "kc"));
        let t = self.temporary('b');
        self.emit(format!("{{ {db}{dc}Protect({t} = {function}(L, {vb}, {vc})); }}"));
        Cond::Is(t)
    }

    fn unary(&mut self, function: &str, a: u32, b: u32) {
        self.place(&[b]);
        self.stir();
        let (declare, at) = self.value(b, "kb");
        self.emit(format!("{{ {declare}Protect({function}(L, base+{a}, {at})); }}"));
        self.set_slot(a);
    }

    fn binary(&mut self, op: Op, a: u32, b: u32, c: u32) {
        let known = (self.number(b), self.number(c));
        if let (Some(Number::Int(x, xl, xh)), Some(Number::Int(y, yl, yh))) = &known {
            if self.integers(op, a, (x, *xl, *xh), (y, *yl, *yh)) {
                return;
            }
        }
        // of floats, whatever the other number is
        let float = |n: &Option<Number>| matches!(n, Some(Number::Float(_)));
        let sign = match op {
            Op::Add => "+",
            Op::Sub => "-",
            Op::Mul => "*",
            Op::Div => "/",
            _ => "",
        };
        if !sign.is_empty()
            && (float(&known.0) || float(&known.1) || op == Op::Div && known.0.is_some() && known.1.is_some())
            && let (Some(x), Some(y)) = (self.double(b), self.double(c))
        {
            return self.float(a, &format!("{x} {sign} {y}"));
        }
        let name = match op {
            Op::Add => "add",
            Op::Sub => "sub",
            Op::Mul => "mul",
            Op::Div => "div",
            Op::Mod => "mod",
            Op::IDiv => "idiv",
            Op::Pow => "pow",
            Op::BAnd => "band",
            Op::BOr => "bor",
            Op::BXor => "bxor",
            Op::Shl => "shl",
            _ => "shr",
        };
        self.place(&[b, c]);
        if known.0.is_none() || known.1.is_none() {
            self.stir(); // (a metamethod's)
        }
        let ((db, vb), (dc, vc)) = (self.value(b, "kb"), self.value(c, "kc"));
        self.emit(format!("{{ {db}{dc}Protect(luaV_aot{name}(L, base+{a}, {vb}, {vc})); }}"));
        self.set_slot(a);
    }

    /// Two integers', if it's one an int or an unsigned int has: FALSE, it's for the other way.
    fn integers(&mut self, op: Op, a: u32, (x, xl, xh): (&str, i64, i64), (y, yl, yh): (&str, i64, i64)) -> bool {
        let corners = |f: &dyn Fn(i64, i64) -> i64| {
            let all = [f(xl, yl), f(xl, yh), f(xh, yl), f(xh, yh)];
            (*all.iter().min().unwrap(), *all.iter().max().unwrap())
        };
        match op {
            Op::Add | Op::Sub | Op::Mul => {
                let (sign, builtin, (lo, hi)) = match op {
                    Op::Add => ("+", "add", (xl + yl, xh + yh)),
                    Op::Sub => ("-", "sub", (xl - yh, xh - yl)),
                    // (of 33 bits each, at most)
                    _ if [xl, xh, yl, yh].iter().any(|v| v.abs() > 1 << 31) => return false,
                    _ => ("*", "mul", corners(&|x, y| x * y)),
                };
                if within(lo, hi, INT) {
                    // (an unsigned one of the two makes the sum so, the same bits)
                    self.int(a, &format!("(int)({x} {sign} {y})"), lo, hi);
                } else if within(lo, hi, UINT) {
                    self.int(a, &format!("(unsigned){x} {sign} (unsigned){y}"), lo, hi);
                } else {
                    let t = self.temporary('i');
                    self.bail_if(&format!("__builtin_{builtin}_overflow({x}, {y}, &{t})"));
                    self.int(a, &t, lo.max(INT.0), hi.min(INT.1));
                }
                true
            }
            Op::BAnd if xl >= 0 || yl >= 0 => {
                // (one that isn't negative has none of the other's bits past its own)
                let most = [(xl, xh), (yl, yh)].iter().filter(|(lo, _)| *lo >= 0).map(|(_, hi)| *hi).min().unwrap();
                if xl == xh && yl == yh {
                    self.set(a, Val::Constant(Constant::Integer(xl & yl)));
                } else {
                    self.int(a, &format!("(unsigned){x} & (unsigned){y}"), 0, most);
                }
                true
            }
            Op::BAnd | Op::BOr | Op::BXor if xl == xh && yl == yh => {
                let v = match op {
                    Op::BAnd => xl & yl,
                    Op::BOr => xl | yl,
                    _ => xl ^ yl,
                };
                self.set(a, Val::Constant(Constant::Integer(v)));
                true
            }
            Op::BOr | Op::BXor if xl >= 0 && yl >= 0 => {
                let bits = 64 - (xh.max(yh) as u64).leading_zeros();
                self.int(a, &format!("(unsigned){x} {} (unsigned){y}", if op == Op::BOr { '|' } else { '^' }), 0, (1i64 << bits) - 1);
                true
            }
            Op::BAnd | Op::BOr | Op::BXor if within(xl, xh, INT) && within(yl, yh, INT) => {
                let sign = match op {
                    Op::BAnd => '&',
                    Op::BOr => '|',
                    _ => '^',
                };
                self.int(a, &format!("{x} {sign} {y}"), INT.0, INT.1);
                true
            }
            Op::Shr if xl >= 0 && yl == yh && (0..32).contains(&yl) => {
                self.int(a, &format!("(unsigned){x} >> {yl}"), xl >> yl, xh >> yl);
                true
            }
            Op::Shl if xl >= 0 && yl == yh && (0..32).contains(&yl) && xh << yl <= UINT.1 => {
                self.int(a, &format!("(unsigned){x} << {yl}"), xl << yl, xh << yl);
                true
            }
            Op::Mod if yl == yh && yl > 0 && xl >= 0 => {
                self.int(a, &format!("(unsigned){x} % {yl}u"), 0, (yl - 1).min(xh));
                true
            }
            Op::IDiv if yl == yh && yl > 0 && xl >= 0 => {
                self.int(a, &format!("(unsigned){x} / {yl}u"), xl / yl, xh / yl);
                true
            }
            _ => false,
        }
    }

    // ---- globals and tables ----

    fn grant(&mut self, name: &[u8], what: Granted) {
        let of = if let Granted::Library(of, _) = &what { of.clone() } else { vec![] };
        self.script.granted.insert((name.to_vec(), of), what);
    }

    fn global(&mut self, a: u32, name: &[u8]) {
        let known = self.script.known;
        let word = std::str::from_utf8(name).unwrap_or("");
        if let Some(c) = self.script.globals.constants.get(name).cloned() {
            self.grant(name, Granted::Constant(c.clone()));
            return self.set(a, Val::Constant(c));
        }
        // (one of the console's by another name: a library's, for its own)
        if let Some(of) = self.script.globals.others.get(name).filter(|of| !self.script.globals.assigned.contains(*of))
            && let Some(n) = std::str::from_utf8(of).ok().and_then(|of| known.functions.get(of))
        {
            let of = of.clone();
            self.grant(name, Granted::Native(n[0].at, Some(of.clone())));
            return self.set(a, Val::Function(name.to_vec(), None, String::from_utf8(of).unwrap()));
        }
        if !self.script.globals.assigned.contains(name) {
            if LIBRARIES.contains(&word) && !self.script.globals.libraries.contains(&(name.to_vec(), vec![])) {
                return self.set(a, Val::Library(name.to_vec()));
            }
            if let Some(n) = known.functions.get(word) {
                self.grant(name, Granted::Native(n[0].at, None));
                return self.set(a, Val::Function(name.to_vec(), None, word.into()));
            }
            if let Some(n) = known.arrays.get(word) {
                self.grant(name, Granted::Native(n.at, None));
                return self.set(a, Val::Array(name.to_vec()));
            }
            if let Some((at, lot)) = known.ones.get(word) {
                self.grant(name, Granted::Native(*at, None));
                let (link, var) = (self.link(*at), self.var('p', a));
                self.emit(format!("{var} = (char *){link};"));
                return self.set(a, Val::Object { lot: *lot, null: false, twin: None });
            }
            if known.missing.contains(word) {
                self.grant(name, Granted::Missing);
                return self.set(a, Val::Missing(name.to_vec()));
            }
            if let Some(c) = known.constants.get(word).filter(|c| matches!(c, Constant::Integer(_) | Constant::Float(_))) {
                let c = c.clone();
                self.grant(name, Granted::Constant(c.clone()));
                return self.set(a, Val::Constant(c));
            }
        }
        // where it was found last (lua_c.rs's Strings, lvm.c's aotfind)
        let v = self.temporary('v');
        self.emit(format!("{v} = (const TValue *)strs[{}];", (self.script.strings)(name) + 2));
        let bail = self.bail(false);
        self.emit(format!("if (laot_rarely(ttisaotnone({v}))) {bail};"));
        let var = self.var('v', a);
        self.emit(format!("{var} = {v};"));
        self.set(a, Val::There);
    }

    /// R[a] = t[RK(key)] as any table's: `t` a register, or where an upvalue is
    fn index(&mut self, a: u32, t: Result<u32, String>, key: u32) {
        let known = self.operand(key);
        let int = self.number(key).filter(|n| matches!(n, Number::Int(_, lo, hi) if within(*lo, *hi, INT)));
        if let Ok(r) = t {
            self.table(r);
        }
        if int.is_none() {
            self.place(&[key]);
        }
        self.stir();
        let t = t.map_or_else(|at| at, |r| self.value(r, "").1);
        let (declare, call) = match (&known, int) {
            (Val::Constant(Constant::String(s)), _) if s.len() <= super::lua_c::MAX_SHORT => (String::new(), format!("luaV_aotindex(L, {t}, strs[{}], base+{a})", (self.script.strings)(s))),
            (_, Some(Number::Int(e, ..))) => (String::new(), format!("luaV_aotindexint(L, {t}, {e}, base+{a})")),
            _ => {
                let (declare, k) = self.value(key, "kc");
                (declare, format!("luaV_aotindexkey(L, {t}, {k}, base+{a})"))
            }
        };
        let var = self.var('v', a);
        self.emit(format!("{{ {declare}Protect({var} = {call}); }}"));
        self.set(a, Val::There);
    }

    fn get(&mut self, a: u32, b: u32, c: u32) {
        let known = self.script.known;
        if let Val::Library(library) = self.regs[b as usize].val.clone()
            && let Some(field) = text(self.f, c).map(<[u8]>::to_vec)
            && !self.script.globals.libraries.contains(&(library.clone(), field.clone()))
        {
            let name = format!("{}.{}", String::from_utf8_lossy(&library), String::from_utf8_lossy(&field));
            if name == "math.pi" {
                self.grant(&library, Granted::Library(field, Some(std::f64::consts::PI)));
                return self.set(a, Val::Constant(Constant::Float(std::f64::consts::PI)));
            }
            if OURS.contains(&name.as_str()) || known.functions.contains_key(&name) {
                self.grant(&library, Granted::Library(field.clone(), None));
                return self.set(a, Val::Function(library, Some(field), name));
            }
        }
        if let Val::Array(name) = self.regs[b as usize].val.clone() {
            let array = &known.arrays[std::str::from_utf8(&name).unwrap()];
            let (at, of, count, size) = (array.at, array.of, array.count, array.size);
            let index = match self.number(c) {
                Some(Number::Int(e, lo, hi)) => {
                    if !within(lo, hi, (0, count - 1)) {
                        self.bail_if(&format!("(unsigned){e} >= {count}"));
                    }
                    Some(e)
                }
                Some(Number::Float(_)) => None,
                None => self.there(c).map(|at| {
                    let i = self.temporary('i');
                    self.bail_if(&format!("!ttisinteger({at}) || l_castS2U(ivalue({at})) >= {count}"));
                    self.emit(format!("{i} = (int)ivalue({at});"));
                    i
                }),
            };
            if let Some(index) = index {
                let (link, var) = (self.link(at), self.var('p', a));
                self.emit(format!("{var} = (char *){link} + ({index}) * {size};"));
                return self.set(a, Val::Object { lot: of, null: false, twin: None });
            }
        }
        if let Some(name) = text(self.f, c).and_then(|s| std::str::from_utf8(s).ok())
            && let Some((p, lot)) = self.object_known(b)
            && let Some(Some(field)) = known.fields[&lot].get(name)
        {
            return self.load(a, &p, field);
        }
        self.index(a, Ok(b), c);
    }

    /// R[a] = a field of the object at `p`
    fn load(&mut self, a: u32, p: &str, field: &Field) {
        let at = |t: &str| format!("*(const {t} *)({p} + {})", field.at);
        let (kind, e, val) = match field.kind {
            Kind::Bool => ('b', format!("{} != 0", at("laot_u8")), Val::Bool),
            Kind::U8 => ('i', at("laot_u8"), Val::Int(0, 0xFF)),
            Kind::S8 => ('i', at("laot_s8"), Val::Int(-0x80, 0x7F)),
            Kind::U16 => ('i', at("laot_u16"), Val::Int(0, 0xFFFF)),
            Kind::S16 => ('i', at("laot_s16"), Val::Int(-0x8000, 0x7FFF)),
            Kind::U32 => ('u', at("laot_u32"), Val::Int(UINT.0, UINT.1)),
            Kind::S32 => ('i', at("laot_s32"), Val::Int(INT.0, INT.1)),
            Kind::F32 => ('f', at("laot_f32"), Val::Float(true)),
            Kind::F32S16 => ('f', at("laot_s16"), Val::Float(true)),
            Kind::In(of) => ('p', format!("{p} + {}", field.at), Val::Object { lot: of, null: false, twin: None }),
            Kind::To(of) => ('p', at("laot_p"), Val::Object { lot: of, null: true, twin: None }),
            _ => unreachable!(), // (no field's)
        };
        let var = self.var(kind, a);
        self.emit(format!("{var} = {e};"));
        self.set(a, val);
    }

    /// The field `key` of upvalue `up`, and the address of its object, if it's known to be one of the game's: `m.action`,
    /// with a script's own `local m = gMarioStates[0]`.
    fn captured_field(&mut self, up: u32, key: u32) -> Option<(String, &'b Field)> {
        let lot = self.script.objects.get(up as usize).copied().flatten()?;
        let field = self.script.known.fields[&lot].get(std::str::from_utf8(text(self.f, key)?).ok()?)?.as_ref()?;
        let p = self.temporary('p');
        self.emit(format!("{p} = luaV_aotobject(cl->upvals[{up}]->v, {lot});"));
        self.bail_if(&format!("{p} == 0"));
        Some((p, field))
    }

    /// t[RK(key)] = RK(value) as any table's: `t` a register, or where an upvalue is
    fn put(&mut self, t: Result<u32, String>, key: u32, value: u32) {
        let node = self.tables.puts.get(&self.pc).copied();
        let short = match self.operand(key) {
            Val::Constant(Constant::String(s)) if s.len() <= super::lua_c::MAX_SHORT => Some((self.script.strings)(&s)),
            _ => None,
        };
        let int = self.number(key).and_then(|n| if let Number::Int(e, lo, hi) = n { within(lo, hi, INT).then_some(e) } else { None });
        if let Ok(r) = t {
            self.table(r);
        }
        let mut placed = vec![value];
        if short.is_none() && int.is_none() {
            placed.push(key);
        }
        self.place(&placed);
        // (one in a table: it may be this one, which may grow before it's written)
        for x in [value, key] {
            if let Rk::Register(r) = rk(x)
                && self.regs[r as usize].val == Val::There
            {
                self.store(Set::range(r, r + 1));
            }
        }
        self.stir();
        let t = t.map_or_else(|at| at, |r| self.value(r, "").1);
        let (dv, v) = self.value(value, "kv");
        let (dk, call) = match (short, int) {
            (Some(s), _) if node.is_some() => (String::new(), format!("luaV_aotput(L, {t}, {}, strs[{s}], {v})", node.unwrap())),
            (Some(s), _) => (String::new(), format!("luaV_aotsetstr(L, {t}, strs[{s}], {v})")),
            (_, Some(e)) => (String::new(), format!("luaV_aotsetint(L, {t}, {e}, {v})")),
            _ => {
                let (dk, k) = self.value(key, "kk");
                (dk, format!("luaV_aotset(L, {t}, {k}, {v})"))
            }
        };
        self.emit(format!("{{ {dv}{dk}Protect({call}); }}"));
    }

    fn set_field(&mut self, a: u32, b: u32, c: u32) {
        let known = self.script.known;
        if let Some(name) = text(self.f, b).and_then(|s| std::str::from_utf8(s).ok())
            && let Some((p, lot)) = self.object_known(a)
            && let Some(Some(field)) = known.fields[&lot].get(name)
            && !field.immutable
        {
            if self.save(&p, field, c) {
                return;
            }
        }
        self.put(Ok(a), b, c);
    }

    /// A field of the object at `p` = RK(c); false: not here
    fn save(&mut self, p: &str, field: &Field, c: u32) -> bool {
        let value = match field.kind {
            Kind::F32 => self.single(c).map(|e| ("laot_f32", e)),
            Kind::Bool => self.boolean(c).map(|e| ("laot_u8", e)),
            Kind::U8 | Kind::S8 => self.integer(c).map(|e| ("laot_u8", e)),
            Kind::U16 | Kind::S16 | Kind::F32S16 => self.integer(c).map(|e| ("laot_u16", e)),
            Kind::U32 | Kind::S32 => self.integer(c).map(|e| ("laot_u32", e)),
            _ => None,
        };
        if let Some((t, e)) = &value {
            self.emit(format!("*({t} *)({p} + {}) = ({t})({e});", field.at));
        }
        value.is_some()
    }

    /// An operand that's a boolean.
    fn boolean(&mut self, x: u32) -> Option<String> {
        match self.operand(x) {
            Val::Constant(Constant::Boolean(b)) => Some((b as u8).to_string()),
            Val::Bool => Some(format!("b{x}")),
            _ => {
                let at = self.there(x)?;
                self.bail_if(&format!("!ttisboolean({at})"));
                Some(format!("bvalue({at})"))
            }
        }
    }

    fn set_upvalue(&mut self, a: u32, b: u32) {
        // (what else is where this one was, as it was)
        let mut others = self.theres();
        others.remove(a);
        self.store(others);
        let at = format!("cl->upvals[{b}]->v");
        match self.regs[a as usize].val.clone() {
            Val::Constant(c) if !matches!(c, Constant::String(_)) => {
                let code = self.constant(&at, &c);
                self.emit(code);
            }
            Val::Int(_, hi) => self.emit(format!("setivalue({at}, {}{a});", if hi > INT.1 { "(lua_Integer)u" } else { "i" })),
            Val::Float(single) => self.emit(format!("setfltvalue({at}, {}{a});", if single { 'f' } else { 'd' })),
            Val::Bool => self.emit(format!("setbvalue({at}, b{a});")),
            _ => {
                self.place(&[a]);
                let (declare, v) = self.value(a, "kv");
                self.emit(format!("{{ {declare}UpVal *uv = cl->upvals[{b}]; setobj(L, uv->v, {v}); luaC_upvalbarrier(L, uv); }}"));
            }
        }
        // (its own, if it's looked at again, is there still)
        if self.regs[a as usize].val == Val::There && self.after().has(a) {
            self.store(Set::range(a, a + 1));
        }
    }

    // ---- calls ----

    fn call(&mut self, i: Instruction) {
        let (a, b, c) = (i.a(), i.b(), i.c());
        let tail = i.op() == Op::TailCall;
        if !tail && b != 0 && c != 0 && self.native(a, b - 1, c - 1) {
            return;
        }
        // all it's given on Lua's stack; and, what it gives not known how many, all that's looked at after it
        let mut which = if b != 0 { Set::range(a, a + b) } else { Set::range(a, a + 1) };
        if c == 0 || tail {
            which = which.and(self.after());
        }
        if b == 0 {
            // (those before the ones whose number isn't known: they're there already, and those are)
            which = Set::default();
        }
        self.store(which);
        self.stir();
        let results = if tail { -1 } else { c as i32 - 1 };
        self.emit(format!("base = luaV_aotcall(L, base+{a}, {b}, {results});"));
        let n = self.regs.len() as u32;
        for r in a..n {
            let given = results >= 0 && r < a + results as u32;
            self.has(r, given || results < 0, Val::Slot);
        }
    }

    /// A call of one of the console's functions as C's, `args` given it and `results` wanted; FALSE: it's for Lua to do.
    fn native(&mut self, a: u32, args: u32, results: u32) -> bool {
        let known = self.script.known;
        let n = self.regs.len() as u32;
        let name = match &self.regs[a as usize].val {
            Val::Function(.., name) => name.clone(),
            Val::Missing(_) => {
                (a..n).for_each(|r| self.regs[r as usize] = Reg { slot: false, val: Val::Slot });
                (a..a + results).for_each(|r| self.set(r, Val::Constant(Constant::Nil)));
                return true;
            }
            _ => return false,
        };
        if OURS.contains(&name.as_str()) {
            return self.ours(&name, a, args, results);
        }
        let fits = |n: &&Native| n.takes.len() == args as usize && !(n.gives == Kind::Void && results > 0) && !(n.more && results > 1);
        let Some(native) = known.functions[&name].iter().find(fits) else { return false };
        // whether each is what it takes, or can be, before any is looked at
        for (k, takes) in native.takes.iter().enumerate() {
            let val = &self.regs[a as usize + 1 + k].val;
            let unknown = matches!(val, Val::Slot | Val::Argument | Val::There);
            let ok = match (takes, val) {
                _ if unknown => true,
                (Kind::Str, Val::Constant(Constant::String(_))) => true,
                (Kind::To(_), Val::Constant(Constant::Nil)) => true,
                (Kind::To(of), Val::Object { lot, .. }) => lot == of,
                (Kind::Vector(_), Val::Object { lot, .. }) => *lot == known.vector,
                (Kind::Bool, Val::Bool | Val::Constant(Constant::Boolean(_))) => true,
                (Kind::Str | Kind::To(_) | Kind::Bool | Kind::Texture | Kind::Vector(_), _) => false,
                (Kind::F64, Val::Constant(Constant::Boolean(_)) | Val::Bool) => false,
                (_, Val::Constant(Constant::Integer(i))) => within(*i, *i, (INT.0, UINT.1)),
                (Kind::F32 | Kind::F64, Val::Constant(Constant::Float(_))) => true,
                (_, Val::Constant(Constant::Float(x))) => *x > INT.0 as f64 && *x < INT.1 as f64,
                (_, Val::Constant(Constant::Boolean(_)) | Val::Bool | Val::Int(..) | Val::Float(_)) => true,
                _ => false,
            };
            if !ok {
                return false;
            }
        }
        let c_type = |k: &Kind| match k {
            Kind::Void => "void",
            Kind::Bool => "laot_bool",
            Kind::U8 => "laot_u8",
            Kind::S8 => "laot_s8",
            Kind::U16 => "laot_u16",
            Kind::S16 => "laot_s16",
            Kind::U32 => "laot_u32",
            Kind::S32 => "laot_s32",
            Kind::F32 | Kind::F32S16 => "laot_f32",
            Kind::F64 => "double",
            Kind::Str => "const char *",
            Kind::Vector(_) => "float *",
            Kind::In(_) | Kind::To(_) | Kind::Texture => "void *",
        };
        if let Some(flag) = &native.unless {
            let link = self.link(known.flags[flag]);
            self.bail_if(&format!("*(const laot_u8 *){link}"));
        }
        let mut given = vec![];
        let mut back = String::new();
        for (k, takes) in native.takes.iter().enumerate() {
            let r = a + 1 + k as u32;
            let e = match takes {
                Kind::F32 => self.single(r),
                Kind::F64 => self.double(r),
                Kind::Bool => self.boolean(r),
                Kind::Texture => {
                    let (at, t) = (self.there(r).unwrap(), self.temporary('p'));
                    self.emit(format!("{t} = luaV_aottexture({at});"));
                    self.bail_if(&format!("{t} == 0"));
                    Some(t)
                }
                Kind::Vector(written) => {
                    let v = self.temporary('w');
                    if let Val::Object { .. } = self.regs[r as usize].val {
                        // (its own memory, but where it writes: it may be what it reads, which Lua's has a copy of)
                        let p = self.object(r, known.vector).unwrap();
                        if *written {
                            self.emit(format!("{{ int i; for (i = 0; i < 3; i++) {v}[i] = ((laot_f32 *){p})[i]; }}"));
                            write!(back, " {{ int i; for (i = 0; i < 3; i++) ((laot_f32 *){p})[i] = {v}[i]; }}").unwrap();
                            Some(v)
                        } else {
                            Some(format!("(float *){p}"))
                        }
                    } else {
                        let at = self.there(r).unwrap();
                        self.bail_if(&format!("!luaV_aotvec({at}, {v})"));
                        if *written {
                            write!(back, " luaV_aotvecback({at}, {v});").unwrap();
                        }
                        Some(v)
                    }
                }
                Kind::Str => match self.regs[r as usize].val.clone() {
                    Val::Constant(Constant::String(s)) => Some(format!("getstr(strs[{}])", (self.script.strings)(&s))),
                    _ => self.there(r).map(|at| {
                        self.bail_if(&format!("!ttisstring({at})"));
                        format!("svalue({at})")
                    }),
                },
                Kind::To(lot) => match self.regs[r as usize].val {
                    Val::Constant(Constant::Nil) => Some("0".into()),
                    Val::Object { .. } => Some(format!("p{r}")),
                    _ => self.object(r, *lot),
                },
                _ => self.integer(r),
            };
            given.push(e.unwrap());
        }
        let (at, gives) = (native.at, native.gives);
        let types = if native.takes.is_empty() { "void".into() } else { native.takes.iter().map(c_type).collect::<Vec<_>>().join(", ") };
        let link = self.link(at);
        let call = format!("(({} (*)({types})){link})({})", c_type(&gives), given.join(", "));
        (a..n).for_each(|r| self.regs[r as usize] = Reg { slot: false, val: Val::Slot });
        if results == 0 {
            self.emit(format!("{call};{back}"));
            return true;
        }
        let (kind, val) = match gives {
            Kind::Bool => ('b', Val::Bool),
            Kind::U8 => ('i', Val::Int(0, 0xFF)),
            Kind::S8 => ('i', Val::Int(-0x80, 0x7F)),
            Kind::U16 => ('i', Val::Int(0, 0xFFFF)),
            Kind::S16 => ('i', Val::Int(-0x8000, 0x7FFF)),
            Kind::U32 => ('u', Val::Int(UINT.0, UINT.1)),
            Kind::S32 => ('i', Val::Int(INT.0, INT.1)),
            Kind::F32 => ('f', Val::Float(true)),
            Kind::F64 => ('d', Val::Float(false)),
            Kind::To(lot) => ('p', Val::Object { lot, null: true, twin: None }),
            _ => unreachable!(),
        };
        let var = self.var(kind, a);
        self.emit(format!("{var} = {call};{back}"));
        self.set(a, val);
        (a + 1..a + results).for_each(|r| self.set(r, Val::Constant(Constant::Nil)));
        true
    }

    /// A call of one of a library's functions that's done here (OURS).
    fn ours(&mut self, name: &str, a: u32, args: u32, results: u32) -> bool {
        let n = self.regs.len() as u32;
        let (x, y) = (a + 1, a + 2);
        let known = |g: &Self, r: u32| if r < a + 1 + args { g.number(r) } else { None };
        let done = |g: &mut Self| (a..n).for_each(|r| g.regs[r as usize] = Reg { slot: false, val: Val::Slot });
        match (name, args, results) {
            ("math.floor" | "math.ceil", 1, 1) => {
                if let Some(Number::Int(e, lo, hi)) = known(self, x) {
                    done(self);
                    self.int(a, &e, lo, hi);
                    return true;
                }
                let Some(e) = self.double(x) else { return false };
                let (d, i) = (self.temporary('d'), self.temporary('i'));
                self.emit(format!("{d} = {e};"));
                self.bail_if(&format!("!({d} >= -2147483648.0 && {d} <= 2147483647.0)"));
                self.emit(format!("{i} = (int){d};"));
                self.emit(if name == "math.floor" { format!("if ({i} > {d}) {i}--;") } else { format!("if ({i} < {d}) {i}++;") });
                done(self);
                self.int(a, &i, INT.0, INT.1);
                true
            }
            ("math.abs", 1, 1) => match known(self, x) {
                Some(Number::Int(e, lo, hi)) if lo > INT.0 => {
                    done(self);
                    self.int(a, &if lo >= 0 { e } else { format!("{e} < 0 ? -{e} : {e}") }, if lo >= 0 { lo } else { 0 }, hi.max(-lo));
                    true
                }
                Some(Number::Float(e)) => {
                    done(self);
                    self.float(a, &format!("__builtin_fabs({e})"));
                    true
                }
                _ => false,
            },
            ("math.max" | "math.min", 2, 1) => match (known(self, x), known(self, y)) {
                (Some(Number::Int(p, pl, ph)), Some(Number::Int(q, ql, qh))) if within(pl, ph, INT) && within(ql, qh, INT) => {
                    done(self);
                    if name == "math.max" {
                        self.int(a, &format!("{p} < {q} ? {q} : {p}"), pl.max(ql), ph.max(qh));
                    } else {
                        self.int(a, &format!("{q} < {p} ? {q} : {p}"), pl.min(ql), ph.min(qh));
                    }
                    true
                }
                (Some(Number::Float(p)), Some(Number::Float(q))) => {
                    done(self);
                    self.float(a, &if name == "math.max" { format!("{p} < {q} ? {q} : {p}") } else { format!("{q} < {p} ? {q} : {p}") });
                    true
                }
                _ => false,
            },
            ("table.insert", 2, 0) => {
                self.place(&[x, y]);
                self.stir();
                let ((_, t), (declare, v)) = (self.value(x, "kt"), self.value(y, "kv"));
                let bail = self.bail(true);
                self.emit(format!("{{ {declare}if (laot_rarely(!luaV_aotinsert(L, {t}, {v}))) {bail}; }}"));
                done(self);
                true
            }
            _ => false,
        }
    }

    /// The function whole: its variables, its code, and its ways to its other form.
    fn finish(self, name: &str) -> (String, BTreeSet<usize>) {
        let mut out = format!(
            "\n/* lines {}-{}, typed */\nvoid {name} (lua_State *L, CallInfo *ci) {{\n  LClosure *cl = clLvalue(ci->func);\n  \
             StkId base = ci->u.l.base;\n  TString **strs = (TString **)cl->p->k;\n",
            self.f.line_defined, self.f.last_line_defined
        );
        if self.links {
            out += "  const void *const *links = laot_links(strs);\n";
        }
        for (kind, r) in &self.vars {
            let t = match kind {
                'i' | 'b' => "int ",
                'u' => "unsigned ",
                'd' => "lua_Number ",
                'f' => "float ",
                'p' => "char *",
                'w' => "float ",
                _ => "const TValue *",
            };
            writeln!(out, "  {t}{kind}{r}{};", if *kind == 'w' { "[3]" } else { "" }).unwrap();
        }
        out += "  int pc = 0;\n  if (laot_rarely(!laot_ready(strs))) goto unready;\n";
        out.extend(self.out);
        for (n, (code, pc, mistaken)) in self.bails.iter().enumerate() {
            writeln!(out, " B{n}: {code}{}pc = {pc}; goto {};", if code.is_empty() { "" } else { " " }, if *mistaken { "bail" } else { "unready" }).unwrap();
        }
        if self.bails.iter().any(|b| b.2) {
            out += " bail:\n  luaV_aotbail(L, ci, pc);\n  return;\n";
        }
        out += " unready:\n  luaV_aotunready(L, ci, pc);\n}\n";
        (out, self.bails.iter().map(|b| b.1).chain([0]).collect())
    }
}

fn as_double(n: &Number) -> String {
    match n {
        Number::Int(e, ..) => format!("(lua_Number){e}"),
        Number::Float(e) => e.clone(),
    }
}

fn compare(sign: &str, x: &Number, y: &Number) -> Cond {
    if let (Number::Int(a, al, ah), Number::Int(b, bl, bh)) = (x, y) {
        if al == ah && bl == bh {
            return Cond::Known(match sign {
                "==" => al == bl,
                "<" => al < bl,
                _ => al <= bl,
            });
        }
        let apart = ah < bl || bh < al;
        return if sign == "==" && apart {
            Cond::Known(false)
        } else if within(*al, *ah, INT) && within(*bl, *bh, INT) {
            Cond::Is(format!("{a} {sign} {b}"))
        } else if *al >= 0 && *bl >= 0 {
            Cond::Is(format!("(unsigned){a} {sign} (unsigned){b}"))
        } else {
            Cond::Is(format!("(long long){a} {sign} (long long){b}"))
        };
    }
    Cond::Is(format!("{} {sign} {}", as_double(x), as_double(y)))
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use crate::convert::lua_c::{self, tests as host};

    /// A small game for the tests, as n64/tools/lua_known.txt has the console's: its structures as this machine has them.
    const KNOWN: &str = "object 1 MARIOSTATE
 index s32 0 !
 action u32 4
 flags u32 8
 health s16 12
 timer u16 14
 lives s8 16
 bits u8 17
 alive bool 18
 speed f32 20
 pos in 24 2
 target to 40 1
 floor to 48 3
 angle s16 56
 place f32s16 58
 odd
object 2 VEC3F
 x f32 0
 y f32 4
 z f32 8
object 3 SURFACE
 type s16 0
 force s16 2
 owner to 8 1
object 4 WORLD
 time u32 0
 gravity f32 4
 who to 8 1
function add s32 s32 s32
function scale f32 f32 f32
function is_alive bool 1
function nearest 1 1 f32
function set_flags void 1 u32
function narrow u8 u8
function signed8 s8 s8
function short_ s16 s16
function ushort u16 u16
function wide u32 u32
function length s32 str
function turn void 1 bool
function floor_of 3 1
function tick void
function world_time u32
function measure f32+ str
function quiet s32 s32 unless gLoud
function tile s32 texture s32
function vec_length f32 vec
function vec_double bool vec vec&
function math.sin f64 f64
array gPlayers 1 4 64
one gWorld 4
flag gLoud
own COUNT 4
";

    /// The game in C, and what coopdx's own ways do of its objects and functions (src/pc/lua/smlua_cobject.c,
    /// smlua_utils.c, and its generator's functions).
    const GAME: &str = r#"
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "laot.h"
#include "lauxlib.h"
struct Vec { float x, y, z; };
struct Player;
struct Floor { short type, force; struct Player *owner; };
struct Player { int index; unsigned action, flags; short health; unsigned short timer; signed char lives; unsigned char bits; _Bool alive;
  float speed; struct Vec pos; struct Player *target; struct Floor *floor; short angle, place; };
struct World { unsigned time; float gravity; struct Player *who; };
_Static_assert(sizeof(struct Player) == 64 && offsetof(struct Player, target) == 40 && offsetof(struct Player, place) == 58, "KNOWN's");
static struct Player gPlayers[4];
static struct Floor gFloors[4];
static struct World gWorld;

typedef struct { void *pointer; unsigned short lot; _Bool freed; void *info; } Object;
static Table *sMeta;
static lua_State *sState;
enum { BOOL, U8, S8, U16, S16, U32, S32, F32, F32S16, IN, TO, ODD };
static const struct Field { int lot; const char *name; int kind, at, of, immutable; } sFields[] = { FIELDS { 0 } };

static void push (lua_State *L, int lot, void *p) {
  lua_Integer key = (lua_Integer)(size_t)p * 8 + lot;
  Object *o;
  if (p == NULL) { lua_pushnil(L); return; }
  lua_getfield(L, LUA_REGISTRYINDEX, "OBJECTS");
  if (lua_rawgeti(L, -1, key) == LUA_TUSERDATA) { lua_remove(L, -2); return; }
  lua_pop(L, 1);
  o = (Object *)lua_newuserdata(L, sizeof(Object));
  *o = (Object) { p, lot, 0, NULL };
  luaL_setmetatable(L, "OBJECT");
  lua_pushvalue(L, -1);
  lua_rawseti(L, -3, key);
  lua_remove(L, -2);
}
void *luaV_aotobject (const TValue *v, int lot) {
  Object *o;
  if (!ttisfulluserdata(v) || uvalue(v)->metatable != sMeta) return NULL;
  o = (Object *)getudatamem(uvalue(v));
  return (o->lot == lot && !o->freed) ? o->pointer : NULL;
}
void luaV_aotpushobject (lua_State *L, StkId to, void *p, int lot) {
  ptrdiff_t at = savestack(L, to);
  luaD_checkstack(L, LUA_MINSTACK);
  push(L, lot, p);
  to = restorestack(L, at);
  setobjs2s(L, to, L->top - 1);
  L->top--;
}
static const struct Field *field (const Object *o, const char *key) {
  const struct Field *f;
  for (f = sFields; key != NULL && f->lot != 0; f++)
    if (f->lot == o->lot && strcmp(f->name, key) == 0) return f;
  return NULL;
}
static int get (lua_State *L) {
  Object *o = (Object *)lua_touserdata(L, 1);
  const struct Field *f = field(o, lua_tostring(L, 2));
  char *p;
  if (o->freed || f == NULL) return 0;
  p = (char *)o->pointer + f->at;
  switch (f->kind) {
    case BOOL: lua_pushboolean(L, *(_Bool *)p); break;
    case U8: lua_pushinteger(L, *(unsigned char *)p); break;
    case S8: lua_pushinteger(L, *(signed char *)p); break;
    case U16: lua_pushinteger(L, *(unsigned short *)p); break;
    case S16: lua_pushinteger(L, *(short *)p); break;
    case U32: lua_pushinteger(L, *(unsigned *)p); break;
    case S32: lua_pushinteger(L, *(int *)p); break;
    case F32: lua_pushnumber(L, *(float *)p); break;
    case F32S16: lua_pushnumber(L, *(short *)p); break;
    case IN: push(L, f->of, p); break;
    case TO: push(L, f->of, *(void **)p); break;
    default: lua_pushstring(L, "odd"); break;
  }
  return 1;
}
/* what's taken for a number: 0 if it isn't one */
static int integer (lua_State *L, int i, lua_Integer *n) {
  if (lua_type(L, i) == LUA_TBOOLEAN) { *n = lua_toboolean(L, i); return 1; }
  if (lua_type(L, i) != LUA_TNUMBER) return 0;
  *n = lua_tointeger(L, i);
  if (*n == 0) {
    lua_Number x = lua_tonumber(L, i);
    if (!(x > -2147483648.0 && x < 2147483648.0)) return 0;
    *n = (lua_Integer)x;
  }
  return 1;
}
static int number (lua_State *L, int i, lua_Number *n) {
  if (lua_type(L, i) == LUA_TBOOLEAN) { *n = lua_toboolean(L, i); return 1; }
  if (lua_type(L, i) != LUA_TNUMBER) return 0;
  *n = lua_tonumber(L, i);
  return 1;
}
static int object (lua_State *L, int i, int lot, void **p) {
  *p = NULL;
  if (lua_type(L, i) == LUA_TNIL) return 1;
  *p = lua_type(L, i) == LUA_TUSERDATA ? luaV_aotobject(L->ci->func + i, lot) : NULL;
  return *p != NULL;
}
static int say (lua_State *L, const char *what, const char *of) {
  lua_getglobal(L, "print");
  lua_pushstring(L, what);
  lua_pushstring(L, of);
  lua_call(L, 2, 0);
  return 0;
}
static int set (lua_State *L) {
  Object *o = (Object *)lua_touserdata(L, 1);
  const char *key = lua_tostring(L, 2);
  const struct Field *f = field(o, key);
  lua_Integer i = 0;
  lua_Number n = 0;
  void *to;
  char *p;
  int ok;
  if (o->freed) return 0;
  if (f == NULL || f->immutable || f->kind == ODD || f->kind == IN) return say(L, "not set", key);
  p = (char *)o->pointer + f->at;
  switch (f->kind) {
    case BOOL: ok = lua_type(L, 3) == LUA_TBOOLEAN; if (ok) *(_Bool *)p = lua_toboolean(L, 3); break;
    case F32: ok = number(L, 3, &n); if (ok) *(float *)p = n; break;
    case TO: ok = object(L, 3, f->of, &to); if (ok) *(void **)p = to; break;
    case U8: case S8: ok = integer(L, 3, &i); if (ok) *(unsigned char *)p = i; break;
    case U16: case S16: case F32S16: ok = integer(L, 3, &i); if (ok) *(unsigned short *)p = i; break;
    default: ok = integer(L, 3, &i); if (ok) *(unsigned *)p = i; break;
  }
  return ok ? 0 : say(L, "not set", key);
}
static int same (lua_State *L) {
  Object *a = (Object *)lua_touserdata(L, 1), *b = (Object *)lua_touserdata(L, 2);
  lua_pushboolean(L, a && b && a->lot == b->lot && a->pointer == b->pointer);
  return 1;
}

static int add (int a, int b) { return (int)((unsigned)a + (unsigned)b); }
static float scale (float x, float by) { return x * by; }
static _Bool is_alive (struct Player *p) { return p != NULL && p->alive; }
static struct Player *nearest (struct Player *p, float x) { return p != NULL && p->speed > x ? &gPlayers[(p->index + 1) % 4] : NULL; }
static void set_flags (struct Player *p, unsigned flags) { if (p != NULL) p->flags = flags; }
static unsigned char narrow (unsigned char x) { return x; }
static signed char signed8 (signed char x) { return x; }
static short short_ (short x) { return x; }
static unsigned short ushort (unsigned short x) { return x; }
static unsigned wide (unsigned x) { return x; }
static int length (const char *s) { return strlen(s); }
static void turn (struct Player *p, _Bool on) { if (p != NULL) p->alive = on; }
static struct Floor *floor_of (struct Player *p) { return p != NULL ? p->floor : NULL; }
static void tick (void) { gWorld.time++; }
static unsigned world_time (void) { return gWorld.time; }
static _Bool gLoud;
static float measure (const char *s) { return strlen(s) * 1.5f; }
static int quiet (int x) { return x / 2; }
static int tile (int *texture, int x) { return *texture * 100 + x % 100; }
static float vec_length (float *v) { return v[0] + v[1] * 2 + v[2] * 4; }
static _Bool vec_double (float *from, float *to) { int i; for (i = 0; i < 3; i++) to[i] += from[i] * 2; return from[0] > 1; }
/* a table's or an object's x, y and z */
int luaV_aotvec (const TValue *o, float *v) {
  static const char *const names[3] = { "x", "y", "z" };
  int i;
  if (ttisfulluserdata(o)) {
    float *p = (float *)luaV_aotobject(o, 2);
    if (p != NULL) memcpy(v, p, 12);
    return p != NULL;
  }
  if (!ttistable(o) || hvalue(o)->metatable != NULL) return 0;
  for (i = 0; i < 3; i++) {
    lua_Number n;
    if (!luaV_aotnumber(luaH_getstr(hvalue(o), luaS_new(sState, names[i])), &n)) return 0;
    v[i] = n;
  }
  return 1;
}
void luaV_aotvecback (const TValue *o, const float *v) {
  static const char *const names[3] = { "x", "y", "z" };
  int i;
  if (ttisfulluserdata(o)) { memcpy(luaV_aotobject(o, 2), v, 12); return; }
  for (i = 0; i < 3; i++) {
    TValue *slot = (TValue *)luaH_getstr(hvalue(o), luaS_new(sState, names[i]));
    setfltvalue(slot, v[i]);
  }
}
void *luaV_aottexture (const TValue *o) {
  static int texture;
  const TValue *v;
  if (!ttistable(o)) return NULL;
  v = luaH_getstr(hvalue(o), luaS_new(sState, "texture"));
  if (!ttisinteger(v)) return NULL;
  texture = (int)ivalue(v);
  return &texture;
}
const void *const gN64LuaNatives[] = { (void *)add, (void *)scale, (void *)is_alive, (void *)nearest, (void *)set_flags, (void *)narrow, (void *)signed8,
  (void *)short_, (void *)ushort, (void *)wide, (void *)length, (void *)turn, (void *)floor_of, (void *)tick, (void *)world_time,
  (void *)measure, (void *)quiet, (void *)tile, (void *)vec_length, (void *)vec_double, (void *)laot_sin, gPlayers, &gWorld, &gLoud };
const unsigned int gN64LuaNativeCount = sizeof(gN64LuaNatives) / sizeof(gN64LuaNatives[0]), gN64LuaKnown = 77;

/* coopdx's functions for each: a letter an argument, and one for what's given */
static int call (lua_State *L) {
  int which = (int)lua_tointeger(L, lua_upvalueindex(1));
  const char *types = lua_tostring(L, lua_upvalueindex(2)), *name = lua_tostring(L, lua_upvalueindex(3));
  int n = (int)strlen(types) - 1, i;
  lua_Integer a[2] = { 0 };
  lua_Number x[2] = { 0 };
  void *p[2] = { 0 };
  float v[2][3];
  if (lua_gettop(L) != n) return say(L, "wrong count", name);
  for (i = 0; i < n; i++) {
    int ok;
    switch (types[i + 1]) {
      case 'i': ok = integer(L, i + 1, &a[i]); break;
      case 'f': ok = number(L, i + 1, &x[i]); break;
      case 'b': ok = lua_type(L, i + 1) == LUA_TBOOLEAN; a[i] = lua_toboolean(L, i + 1); break;
      case 's': ok = lua_type(L, i + 1) == LUA_TSTRING; p[i] = (void *)lua_tostring(L, i + 1); break;
      case 'v': ok = luaV_aotvec(L->ci->func + i + 1, v[i]); break;
      case 't': p[i] = luaV_aottexture(L->ci->func + i + 1); ok = p[i] != NULL; break;
      default: ok = object(L, i + 1, 1, &p[i]); break;
    }
    if (!ok) return say(L, "wrong argument", name);
  }
  switch (which) {
    case 0: lua_pushinteger(L, add(a[0], a[1])); break;
    case 1: lua_pushnumber(L, scale(x[0], x[1])); break;
    case 2: lua_pushboolean(L, is_alive(p[0])); break;
    case 3: push(L, 1, nearest(p[0], x[1])); break;
    case 4: set_flags(p[0], a[1]); break;
    case 5: lua_pushinteger(L, narrow(a[0])); break;
    case 6: lua_pushinteger(L, signed8(a[0])); break;
    case 7: lua_pushinteger(L, short_(a[0])); break;
    case 8: lua_pushinteger(L, ushort(a[0])); break;
    case 9: lua_pushinteger(L, wide(a[0])); break;
    case 10: lua_pushinteger(L, length(p[0])); break;
    case 11: turn(p[0], a[1]); break;
    case 12: push(L, 3, floor_of(p[0])); break;
    case 13: tick(); break;
    case 14: lua_pushinteger(L, world_time()); break;
    case 15: lua_pushnumber(L, measure(p[0])); lua_pushinteger(L, 9); return 2;
    case 16: lua_pushinteger(L, gLoud ? -1 : quiet(a[0])); break;
    case 17: lua_pushinteger(L, tile(p[0], a[1])); break;
    case 18: lua_pushnumber(L, vec_length(v[0])); break;
    case 19: lua_pushboolean(L, vec_double(v[0], v[1])); luaV_aotvecback(L->ci->func + 2, v[1]); break;
  }
  return types[0] == 'v' ? 0 : 1;
}
/* what coopdx's surfaces do as their level goes: Lua's object of one is no more's, and it has another */
static int drop_floor (lua_State *L) {
  void *p = &gFloors[lua_tointeger(L, 1) & 3];
  lua_getfield(L, LUA_REGISTRYINDEX, "OBJECTS");
  if (lua_rawgeti(L, -1, (lua_Integer)(size_t)p * 8 + 3) == LUA_TUSERDATA) ((Object *)lua_touserdata(L, -1))->freed = 1;
  lua_pop(L, 1);
  lua_pushnil(L);
  lua_rawseti(L, -2, (lua_Integer)(size_t)p * 8 + 3);
  return 0;
}
/* one of the game's that calls Lua */
static int hook (lua_State *L) {
  lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
  return lua_gettop(L);
}
static int not_there (lua_State *L) { return 0; }
static int loud (lua_State *L) { gLoud = lua_toboolean(L, 1); return 0; }
static int sTyped, sBails, sLate, sGivenUp;
static int typed_forms (lua_State *L) { lua_pushboolean(L, luaV_aotready(L)); return 1; }
int luaV_aotcoopdxs (const TValue *v, const char *name, const lua_AotGranted *g) {
  /* (as the console's: a name's own value, looked at by what it's for) */
  switch (g->kind) {
    case LUA_AOTINTEGER: return ttisinteger(v) && ivalue(v) == g->i;
    case LUA_AOTFLOAT: return ttisfloat(v) && fltvalue(v) == g->n;
    case LUA_AOTNATIVE: return g->i < 20 ? ttisCclosure(v) && clCvalue(v)->f == call && ivalue(&clCvalue(v)->upvalue[0]) == g->i
                                         : g->i == 21 ? ttistable(v) : ttisfulluserdata(v);
    default: return ttislcf(v) && fvalue(v) == not_there;
  }
}
void luaV_aotgiveup (Proto *p, lua_AotFunction other, unsigned int size) { sGivenUp++; p->aot = other; }
void test_bail (lua_State *L, CallInfo *ci, int pc) { sBails++; luaV_aotbail(L, ci, pc); }
void test_unready (lua_State *L, CallInfo *ci, int pc) { if (pc != 0) sLate++; luaV_aotunready(L, ci, pc); }
int *const gTyped = &sTyped;
/* how many of the typed functions run went on in the other form for a global not found yet */
static int late (lua_State *L) { lua_pushinteger(L, sLate); return 1; }
static int counts (lua_State *L) {
  fprintf(stderr, "typed: %d runs, %d went on in the other form, %d for a global not found yet, %d given up\n", sTyped, sBails, sLate, sGivenUp);
  return 0;
}

static void game (lua_State *L) {
  static const struct { const char *name, *types; } functions[] = { { "add", "iii" }, { "scale", "fff" }, { "is_alive", "bp" }, { "nearest", "ppf" },
    { "set_flags", "vpi" }, { "narrow", "ii" }, { "signed8", "ii" }, { "short_", "ii" }, { "ushort", "ii" }, { "wide", "ii" }, { "length", "is" },
    { "turn", "vpb" }, { "floor_of", "pp" }, { "tick", "v" }, { "world_time", "i" }, { "measure", "fs" }, { "quiet", "ii" }, { "tile", "iti" },
    { "vec_length", "fv" }, { "vec_double", "bvv" } };
  int i;
  sState = L;
  gLoud = 0;
#ifdef STRESS
  lua_gc(L, LUA_GCSETPAUSE, 0);
  lua_gc(L, LUA_GCSETSTEPMUL, 10000);
#endif
  memset(gPlayers, 0, sizeof gPlayers);
  memset(gFloors, 0, sizeof gFloors);
  for (i = 0; i < 4; i++) {
    gPlayers[i] = (struct Player) { .index = i, .action = 0x80000000u + i, .flags = 0x10u << i, .health = 0x880 - i * 100, .timer = 65530 + i, .lives = 4 - i * 3,
      .bits = 250 + i, .alive = i != 2, .speed = i * 1.3f - 1, .pos = { i, i * 100.5f, -i / 3.0f }, .target = i ? &gPlayers[i - 1] : NULL,
      .floor = i != 1 ? &gFloors[i] : NULL, .angle = i * 0x3000, .place = -i };
    gFloors[i] = (struct Floor) { .type = i * 7, .force = -i, .owner = &gPlayers[i] };
  }
  gWorld = (struct World) { 4294967290u, 0.1f, &gPlayers[1] };
  luaL_newmetatable(L, "OBJECT");
  sMeta = hvalue(L->top - 1);
  lua_pushcfunction(L, get); lua_setfield(L, -2, "__index");
  lua_pushcfunction(L, set); lua_setfield(L, -2, "__newindex");
  lua_pushcfunction(L, same); lua_setfield(L, -2, "__eq");
  lua_newtable(L); lua_setfield(L, LUA_REGISTRYINDEX, "OBJECTS");
  for (i = 0; i < 20; i++) {
    lua_pushinteger(L, i);
    lua_pushstring(L, functions[i].types);
    lua_pushstring(L, functions[i].name);
    lua_pushcclosure(L, call, 3);
    lua_setglobal(L, functions[i].name);
  }
  lua_newtable(L);
  for (i = 0; i < 4; i++) { push(L, 1, &gPlayers[i]); lua_rawseti(L, -2, i); }
  lua_setglobal(L, "gPlayers");
  push(L, 4, &gWorld); lua_setglobal(L, "gWorld");
  lua_register(L, "drop_floor", drop_floor);
  lua_register(L, "hook", hook);
  lua_register(L, "not_there", not_there);
  lua_register(L, "loud", loud);
  lua_register(L, "typed_forms", typed_forms);
  lua_register(L, "counts", counts);
  lua_register(L, "late", late);
  lua_pushinteger(L, 0x80000001u); lua_setglobal(L, "ACT_HIGH");
  lua_pushinteger(L, 0x20); lua_setglobal(L, "FLAG_ON");
  lua_pushnumber(L, 0.25); lua_setglobal(L, "QUARTER");
  lua_pushinteger(L, 4); lua_setglobal(L, "COUNT");
}
"#;

    /// The same game in Lua, for stock Lua to run the same scripts with: its objects tables, that do what C's do.
    const REFERENCE: &str = r##"
local function f32(v) return (string.unpack("f", string.pack("f", v))) end
local function low(v, bits, signed)
  v = v & ((1 << bits) - 1)
  if signed and v >> (bits - 1) ~= 0 then v = v - (1 << bits) end
  return v
end
local function integer(v)
  if v == true then return 1 elseif v == false then return 0 end
  if math.type(v) == "integer" then return v end
  if math.type(v) ~= "float" then return nil end
  local i = math.tointeger(v)
  if i and i ~= 0 then return i end
  if not (v > -2147483648.0 and v < 2147483648.0) then return nil end
  return v >= 0 and math.floor(v) or math.ceil(v)
end
local function number(v)
  if v == true then return 1.0 elseif v == false then return 0.0 end
  return type(v) == "number" and v * 1.0 or nil
end
local state, lua_s = setmetatable({}, { __mode = "k" }), {}
local Fields = FIELDS
local meta = {}
local function object(mem)
  if mem == nil then return nil end
  local o = lua_s[mem]
  if not o then o = setmetatable({}, meta) state[o] = { mem = mem, freed = false } lua_s[mem] = o end
  return o
end
local function mem_of(v, lot)
  if v == nil then return nil, true end
  local st = type(v) == "table" and state[v]
  if not st or st.freed or st.mem.lot ~= lot then return nil, false end
  return st.mem, true
end
meta.__index = function(o, key)
  local st = state[o]
  local f = Fields[st.mem.lot][key]
  if st.freed or not f then return nil end
  if f[1] == "odd" then return "odd" end
  if f[1] == "in" or f[1] == "to" then return object(st.mem[key]) end
  return st.mem[key]
end
meta.__newindex = function(o, key, v)
  local st = state[o]
  if st.freed then return end
  local f = Fields[st.mem.lot][key]
  local kind = f and f[1]
  if not f or f[2] or kind == "odd" or kind == "in" then return print("not set", key) end
  if kind == "bool" then
    if type(v) ~= "boolean" then return print("not set", key) end
  elseif kind == "f32" then
    v = number(v)
    if not v then return print("not set", key) end
    v = f32(v)
  elseif kind == "to" then
    local m, ok = mem_of(v, f[3])
    if not ok then return print("not set", key) end
    v = m
  else
    v = integer(v)
    if not v then return print("not set", key) end
    if kind == "f32s16" then v = low(v, 16, true) + 0.0
    else v = low(v, tonumber(kind:sub(2)), kind:sub(1, 1) == "s") end
  end
  st.mem[key] = v
end
meta.__eq = function(a, b) return state[a] ~= nil and state[b] ~= nil and state[a].mem == state[b].mem end
local players, floors, world = {}, {}, nil
for i = 0, 3 do
  floors[i] = { lot = 3, type = i * 7, force = -i }
  players[i] = { lot = 1, index = i, action = 0x80000000 + i, flags = 0x10 << i, health = 0x880 - i * 100, timer = low(65530 + i, 16), lives = 4 - i * 3, bits = 250 + i,
    alive = i ~= 2, speed = f32(f32(f32(i) * f32(1.3)) - 1), pos = { lot = 2, x = i + 0.0, y = f32(i * 100.5), z = f32(-i / 3.0) },
    target = players[i - 1], floor = i ~= 1 and floors[i] or nil, angle = low(i * 0x3000, 16, true), place = -i + 0.0 }
  floors[i].owner = players[i]
end
world = { lot = 4, time = 4294967290, gravity = f32(0.1), who = players[1] }
local vectors = {}
local function vector(v)
  local out = {}
  if type(v) ~= "table" then return nil end
  if state[v] and state[v].mem.lot ~= 2 or not state[v] and getmetatable(v) then return nil end
  for i, key in ipairs({ "x", "y", "z" }) do
    if type(v[key]) ~= "number" then return nil end
    out[i] = f32(v[key])
  end
  vectors[out] = v
  return out
end
local function bound(name, types, f)
  _G[name] = function(...)
    if select("#", ...) ~= #types then return print("wrong count", name) end
    local a = { ... }
    for i = 1, #types do
      local t, v, ok = types:sub(i, i), a[i], true
      if t == "p" then v, ok = mem_of(v, 1)
      elseif t == "b" then ok = type(v) == "boolean"
      elseif t == "s" then ok = type(v) == "string"
      elseif t == "f" then v = number(v) ok = v ~= nil v = ok and f32(v)
      elseif t == "v" then v = vector(v) ok = v ~= nil
      elseif t == "t" then ok = type(v) == "table" and math.type(rawget(v, "texture")) == "integer" v = ok and rawget(v, "texture")
      else v = integer(v) ok = v ~= nil end
      if not ok then return print("wrong argument", name) end
      a[i] = v
    end
    return f(table.unpack(a, 1, #types))
  end
end
bound("add", "ii", function(a, b) return low(a + b, 32, true) end)
bound("scale", "ff", function(x, by) return f32(x * by) end)
bound("is_alive", "p", function(p) return p ~= nil and p.alive end)
bound("nearest", "pf", function(p, x) return p and p.speed > x and object(players[(p.index + 1) % 4]) or nil end)
bound("set_flags", "pi", function(p, v) if p then p.flags = low(v, 32) end end)
bound("narrow", "i", function(x) return low(x, 8) end)
bound("signed8", "i", function(x) return low(x, 8, true) end)
bound("short_", "i", function(x) return low(x, 16, true) end)
bound("ushort", "i", function(x) return low(x, 16) end)
bound("wide", "i", function(x) return low(x, 32) end)
bound("length", "s", function(s) return #s end)
bound("turn", "pb", function(p, on) if p then p.alive = on end end)
bound("floor_of", "p", function(p) return p and object(p.floor) or nil end)
bound("tick", "", function() world.time = low(world.time + 1, 32) end)
bound("world_time", "", function() return world.time end)
local is_loud = false
function loud(on) is_loud = on and true or false end
bound("measure", "s", function(s) return #s * 1.5, 9 end)
bound("quiet", "i", function(x) if is_loud then return -1 end x = low(x, 32, true) return x >= 0 and x // 2 or -(-x // 2) end)
bound("tile", "ti", function(t, x) x = low(x, 32, true) return low(t * 100 + (x >= 0 and x % 100 or -(-x % 100)), 32, true) end)
bound("vec_length", "v", function(v) return f32(f32(v[1] + f32(v[2] * 2)) + f32(v[3] * 4)) end)
bound("vec_double", "vv", function(a, b)
  local to = vectors[b]
  for i, key in ipairs({ "x", "y", "z" }) do to[key] = f32(b[i] + f32(a[i] * 2)) end
  return a[1] > 1
end)
function drop_floor(i) local o = lua_s[floors[i & 3]] if o then state[o].freed = true lua_s[floors[i & 3]] = nil end end
function hook(f, ...) return f(...) end
function not_there() end
function typed_forms() return true end
function counts() end
function late() return 0 end
gPlayers = {} for i = 0, 3 do gPlayers[i] = object(players[i]) end
gWorld = object(world)
ACT_HIGH, FLAG_ON, QUARTER, COUNT = 0x80000001, 0x20, 0.25, 4
"##;

    fn known() -> Known {
        let constants = [("ACT_HIGH", Constant::Integer(0x8000_0001)), ("FLAG_ON", Constant::Integer(0x20)), ("QUARTER", Constant::Float(0.25))];
        Known::read(KNOWN, constants.into_iter().map(|(n, c)| (n.to_string(), c)).collect(), ["not_there".to_string()].into(), 77)
    }

    /// The fields of KNOWN, as GAME's and as REFERENCE's list of them.
    fn fields() -> (String, String) {
        let (mut c, mut lua, mut lot) = (String::new(), String::from("{"), "0");
        for w in KNOWN.lines().map(|l| l.split_whitespace().collect::<Vec<_>>()) {
            if w[0] == "object" {
                if lot != "0" {
                    lua += "}, ";
                }
                lot = w[1];
                write!(lua, "[{lot}] = {{").unwrap();
            } else if ["function", "array", "one", "flag", "own"].contains(&w[0]) {
                continue;
            } else {
                let kind = w.get(1).unwrap_or(&"odd");
                let of = w.get(3).filter(|x| **x != "!").unwrap_or(&"0");
                let fixed = w.last() == Some(&"!");
                write!(c, "{{ {lot}, \"{}\", {}, {}, {of}, {} }}, ", w[0], kind.to_uppercase(), w.get(2).unwrap_or(&"0"), fixed as u8).unwrap();
                write!(lua, "{} = {{\"{kind}\", {fixed}, {of}}}, ", w[0]).unwrap();
            }
        }
        (c, lua + "}}")
    }

    /// `programs` run by stock Lua and, compiled with their typed forms, by the console's: what each prints the same.
    fn compare(programs: &[String], args: &[&str]) {
        let known = known();
        let (c_fields, lua_fields) = fields();
        let (programs, expected): (Vec<&String>, Vec<String>) = programs.iter().filter_map(|p| Some((p, reference(p, &lua_fields)?))).unzip();
        let scripts: Vec<String> = programs
            .iter()
            .enumerate()
            .map(|(i, p)| {
                let bytecode = mlua::Lua::new().load(p.as_str()).set_name("=test").into_function().unwrap_or_else(|e| panic!("{e}\n{p}")).dump(false);
                let main = super::super::luac::read(&bytecode).unwrap();
                let globals = Globals::of(&[&main]);
                let c = lua_c::script(&main, "=test", &format!("aot_{i}"), host::HERE, &vec![], &[], Some((&known, &globals)));
                // (counted)
                let c = c.replace("laot.h\"\n", "laot.h\"\nvoid test_bail (lua_State *L, CallInfo *ci, int pc);\nvoid test_unready (lua_State *L, CallInfo *ci, int pc);\nextern int *const gTyped;\n");
                c.replace("  luaV_aotbail(", "  test_bail(").replace("  luaV_aotunready(", "  test_unready(").replace(") goto unready;\n", ") goto unready;\n  ++*gTyped;\n")
            })
            .collect();
        let out = host::run(&GAME.replace("FIELDS", &c_fields), &scripts, args);
        assert_eq!(out.len(), programs.len());
        for (i, ((source, got), expected)) in programs.iter().zip(&out).zip(expected).enumerate() {
            assert!(!expected.is_empty(), "program {i} prints nothing");
            let (got, expected) = (without_places(host::without_wheres(got)), without_places(host::without_wheres(&expected)));
            if got != expected {
                let at = got.lines().zip(expected.lines()).position(|(a, b)| a != b).unwrap_or(got.lines().count().min(expected.lines().count()));
                let dir = std::env::temp_dir().join("typed-failed");
                std::fs::create_dir_all(&dir).unwrap();
                std::fs::write(dir.join("program.lua"), source).unwrap();
                std::fs::write(dir.join("program.c"), &scripts[i]).unwrap();
                panic!(
                    "program {i}, line {at}: {:?}, Lua's {:?}\n{}\n({} has it, and its C)",
                    got.lines().nth(at),
                    expected.lines().nth(at),
                    got.lines().skip(at.saturating_sub(3)).take(3).collect::<Vec<_>>().join("\n"),
                    dir.display()
                );
            }
        }
    }

    /// `out` without where in memory a thing is, nor what kind of one (the game's objects are tables in the one).
    fn without_places(mut out: String) -> String {
        for kind in ["table", "userdata", "function", "OBJECT"] {
            while let Some(at) = out.find(&format!("{kind}: 0x")) {
                let digits = at + kind.len() + 4;
                let end = out[digits..].find(|c: char| !c.is_ascii_hexdigit()).map_or(out.len(), |n| digits + n);
                out.replace_range(at..end, "a thing");
            }
        }
        out = out.replace("'math.", "'"); // (compiled code can't tell it's that)
        // (as an error has it)
        for kind in ["a userdata value", "a table value", "a OBJECT value", "userdata", "table", "OBJECT"] {
            out = out.replace(kind, "a thing");
        }
        out
    }

    /// What stock Lua prints, with the game in Lua; None: it takes too long.
    fn reference(source: &str, fields: &str) -> Option<String> {
        let lua = mlua::Lua::new();
        let run: mlua::Function = lua
            .load(
                r#"local out = {}
print = function(...)
  local t = {}
  for i = 1, select('#', ...) do t[i] = tostring((select(i, ...))) end
  out[#out + 1] = table.concat(t, "\t") .. "\n"
end
return function(f, long)
  local try = pcall
  function pcall(...) if long() then error("too long", 0) end return try(...) end -- (a loop that catches it goes on otherwise)
  local ok, e = try(f)
  if not ok then out[#out + 1] = "error: " .. tostring(e) .. "\n" end
  return table.concat(out)
end"#,
            )
            .eval()
            .unwrap();
        lua.load(REFERENCE.replace("FIELDS", fields)).set_name("=game").exec().unwrap();
        let steps = std::rc::Rc::new(std::cell::Cell::new(0));
        let count = steps.clone();
        lua.set_hook(mlua::HookTriggers::new().every_nth_instruction(10_000), move |_, _| {
            count.set(count.get() + 1);
            if count.get() > 20 { Err(mlua::Error::runtime("too long")) } else { Ok(mlua::VmState::Continue) }
        })
        .unwrap();
        let count = steps.clone();
        let long = lua.create_function(move |_, ()| Ok(count.get() > 20)).unwrap();
        let out = run.call((host::own(&lua, source), long)).unwrap();
        (steps.get() <= 20).then_some(out)
    }

    /// Scripts of ours, each way a value can be known in them.
    const PROGRAMS: &[&str] = &[
        // what a function the console hasn't gives, nothing, taken for a table, and other constants: Lua's own errors
        r#"
        local function read(i) local gone = not_there(i) return gone.index end
        local function write(i) local gone = not_there(i) gone.index = i end
        local function at(i) local gone, on = not_there(i), gPlayers[i] if on ~= nil and on.index > 5 then return 1 end return gone[i], on.speed end
        local function put(i) local gone = not_there(i) gone[i] = gPlayers[i].speed end
        local function number(i) local n = 5 return n.index end
        local function text(i) local s = "abc" return s.len, s:len() + i end
        typed_forms()
        for _, f in ipairs({ read, write, at, put, number, text }) do print(pcall(f, 1)) print(pcall(f, 2)) end"#,
        // lists of whole numbers, which are in the cartridge till they're looked into: made each turn, read, written and handed on
        r#"
        local function sum(i)
          local list, all = { 3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9, 3 }, 0
          for n = 1, #list do all = all * 2 + list[n] * i end
          list[i], list[#list + 1] = "set", gPlayers[1].index
          return all, #list, list[i], list[16], list[17], list[18], list.n
        end
        local function turns(m, i)
          local last
          for n = 1, i do
            local signed = { -3, 1, -4, 1, -5, 9, -2, 6, -5, 3, -5, 8, -9, 7, -9, m.index }
            local list = n % 2 == 0 and { -3, 1, -4, 1, -5, 9, -2, 6, -5, 3, -5, 8, -9, 7, -9, 3 } or signed
            m.timer = #list
            if n > 2 then last = list end
            if last then last[n] = m.timer + n * list[n] end
          end
          return last and table.concat(last, " "), m.timer, last == nil
        end
        local function hand(i) return { 3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9, 3 }, i * 2, "after" end
        typed_forms()
        for i = 1, 6 do print(sum(i)) print(turns(gPlayers[i % 3], i)) local list, twice, after = hand(i) print(#list, list[twice], after) end
        print(sum(16), sum(17), pcall(sum, 1.5)) counts()"#,
        // tables of constants, which are there too, and ones whose names are known, made with their places (literals.rs): each turn, with
        // numbers that are in registers of C's, and with what has a function go on in its other form between two of their names
        r#"
        local function all(t)
          local s = {}
          for k, v in pairs(t) do s[#s + 1] = tostring(k) .. "=" .. (k == "m30" and "player" .. v.index or type(v) == "table" and "{" .. #v .. "}" or tostring(v)) end
          table.sort(s)
          return table.concat(s, " ")
        end
        local function color(i)
          local colors = { [0] = { r = 114, g = 215, b = 238 }, [1] = { r = 0, g = 123, b = 210 }, [2] = { r = 255, g = 255, b = 255 }, name = "colors", few = { 1, 2, 3 } }
          local c = colors[i % 3]
          c.r = c.r + i
          colors.name = colors.name .. i
          return c.r * c.g - c.b, colors.name, colors.few[i], #colors, all(c)
        end
        local function turned(m, x, s)
          local c = math.cos(x) * 0 + 1
          return { m00 = c, m01 = 0, m02 = -s, m10 = m.pos.x * s + c, m11 = m.index, m12 = m.speed, m20 = s, m21 = m.alive, m22 = c, m30 = m, m31 = nil, m32 = { x = x, y = s * 2, z = 0 } }
        end
        local function times(a, b)
          return { x = a.x * b, y = a.y * b, z = a.z * b, w = a.w }
        end
        local function many(m, i)
          local sum = 0
          for n = 1, i do
            local v = times({ x = n, y = n * 0.5, z = m.index }, i)
            sum = sum + v.x + v.y * v.z
            v.x, v.more = "set", n
            if n == i then print(all(v)) end
          end
          return sum
        end
        local function between(m, i) return { a = i, b = m.index + 1, c = add(i, LATE or 1), d = late_one, e = i * 2, f = m.speed, g = narrow(i, 4), h = LATE_TOO, i = -i } end
        typed_forms()
        for i = 0, 5 do
          print(color(i)) print(all(turned(gPlayers[i % 4], i, i * 0.5))) print(many(gPlayers[i % 4], i)) print(all(between(gPlayers[i % 4], i)))
          if i == 2 then LATE = 5 elseif i == 3 then LATE_TOO, late_one = "too", { 1, 2 } end
        end
        print(pcall(color, 1.5)) print(pcall(turned, nil, 1, 1)) print(pcall(times, { x = "a", y = 1, z = 2 }, 1)) print(all(times({ x = "2", y = 1, z = 2 }, 1.5)))
        counts()"#,
        // globals set to nil that are, and that come and go, each time: where the others are isn't forgotten for it
        r#"
        KEPT, NEW = { 5 }, nil
        local function look(i)
          GONE = nil
          if i % 2 == 0 then TURNS = nil else TURNS = i end
          return KEPT[1], TURNS, GONE, NEW, QUARTER, gWorld.gravity
        end
        typed_forms()
        print(look(1)) print(look(2))
        local before = late()
        for i = 3, 60 do local a, b, c, d = look(i) if i > 57 then print(a, b, c, d) end end
        print(late() - before <= 1)
        QUARTER = 3 print(look(4)) QUARTER = nil print(look(5))
        counts()"#,
        // a name that's a script's own and everyone's (_G's), each with a value, then without, then with one again
        r#"
        local function own() if BOTH then BOTH = nil else BOTH = 4 end end
        local function theirs(x) _G.BOTH = x return BOTH, NEITHER end
        typed_forms()
        for _, x in ipairs({ 1, 2, false, 3, false, 4, 5, false }) do
          print(theirs(x or nil)) own() print(theirs(x or nil)) print(theirs(2.5)) print(theirs(nil)) own() print(BOTH, theirs(3)) print(theirs(nil)) print(BOTH, rawget(_G, "BOTH"))
        end
        counts()"#,
        r#"
        ONE, HALF, YES, LATER = 1, 0.5, true
        LATER = 7
        local function look(m, n)
          if m.action == ACT_HIGH then print("high", m.index) end
          if m.flags & FLAG_ON ~= 0 then print("on") else print("off", m.flags & 0xF0) end
          print(m.health + 40, m.speed * 2, m.pos.y - m.pos.x, m.target == nil, m.alive, ONE, HALF, YES, LATER, n)
          m.timer = m.timer + 10
          m.lives = m.lives - 130
          m.pos.x = m.pos.x + HALF
          m.speed = n
          m.alive = not m.alive
          m.place = 70000
          if m.floor ~= nil and m.floor.type > 6 then m.floor.type = ONE print(m.floor.type, m.floor.force) end
          return m.index, m.timer
        end
        typed_forms()
        for i = 0, COUNT - 1 do print(look(gPlayers[i], i * 0.1)) print(look(gPlayers[i], i)) end
        print(pcall(look, nil, 1)) print(pcall(look, { action = 1 }, 1)) print(pcall(look, gPlayers[0], "3"))
        counts()"#,
        r#"
        local best, seen = nil, {}
        local function each(f) for i = 0, COUNT - 1 do local m = gPlayers[i] if is_alive(m) and f(m, i) then return m end end end
        local function find(x)
          local count, sum = 0, 0
          for i = 3, 0, -1 do
            local m = gPlayers[i]
            local other = nearest(m, x)
            if other then count = count + 1 sum = sum + other.speed other.flags = other.flags | i end
            seen[#seen + 1] = other and other.index or -1
          end
          best = count > 0 and count or nil
          return count, sum, best
        end
        typed_forms()
        for _, x in ipairs({ -2, 0, 0.29, 1, 100 }) do print(find(x)) end
        print(table.concat(seen, " "), best)
        print(each(function(m, i) return m.speed > 0.2 and i > 0 end).index, each(function() return false end))
        for i = 1, 3 do tick() end print(world_time(), gWorld.time, gWorld.who.index, gWorld.gravity)
        counts()"#,
        // a surface let go while a script has it, and calls back into Lua
        r#"
        local function keep(i)
          local f = floor_of(gPlayers[i])
          if not f then return "none" end
          local before = f.type
          drop_floor(i)
          local after = f.type
          f = gPlayers[i].floor
          return before, after, f.type, f.owner.index
        end
        local depth = 0
        local function inner(m) depth = depth + 1 m.health = m.health - 1 if depth % 3 ~= 0 then return hook(inner, m) end return m.health, depth end
        local function outer(m) local h = m.health local a, b = hook(inner, m) local t = { m.health, h } return a, b, t[1], t[2], m.health == h end
        typed_forms()
        for i = 0, 3 do print(keep(i)) print(outer(gPlayers[i])) end
        counts()"#,
        // what's taken for granted another's later
        r#"
        LIMIT = 3
        local function low(x) return x < LIMIT, FLAG_ON, add(x, 1), length("abc") end
        print(low(1)) print(typed_forms()) print(low(1), low(5))
        local key = "LIMIT" _ENV[key] = 10 print(low(5))
        FLAG = nil _ENV["FL" .. "AG_ON"] = 5 print(low(5))
        _ENV["ad" .. "d"] = function(a, b) return "mine" end print(low(5))
        counts()"#,
        // what the console's functions take otherwise, by names of a library's, and what's done here of Lua's own
        r#"
        sized, hushed, whole = measure, quiet, 12
        math.twice = function(x) return x * 2 end
        function math.min(a, b) return "least" end
        local V = { x = 1, y = 2.5, z = -3, texture = 7 }
        local function all(m, x, y, s)
          local list = {}
          table.insert(list, x) table.insert(list, m.index) table.insert(list, V.y) table.insert(list, "s")
          local w = sized(s)
          local w2, h = sized(s .. "!")
          print(w, w2, h, hushed(x), #list, #s, list[1], list[2], list[3], list[4], whole)
          print(math.twice(x), math.floor(x), math.floor(y), math.ceil(y), math.floor(m.speed * 100), math.ceil(-m.speed), math.abs(m.speed), math.abs(m.index - 2), math.pi > 3)
          print(math.max(m.index, 2), math.min(m.index, 2), math.max(m.speed, 0.5), math.min(m.speed, 0.5), math.max(x, y), math.min(x, 1), math.sin(0) == 0, math.sin(m.speed * 0) == 0)
          print(tile(V, x), vec_length(V), vec_length(m.pos), vec_double(V, m.pos), vec_double(m.pos, V), vec_double(m.pos, m.pos))
          print(V.x, V.y, V.z, m.pos.x, m.pos.y, m.pos.z)
          return #list + #V
        end
        print(typed_forms())
        for i = 0, 3 do print(all(gPlayers[i], i * 7, i * 1.75 - 2, "text")) loud(i == 1) end
        print(pcall(all, gPlayers[1], "x", 1, "s")) print(pcall(all, gPlayers[1], 1, 0/0, "s") ~= nil) print(pcall(all, gPlayers[1], 1, 1, nil))
        V.y = nil print(pcall(all, gPlayers[1], 1, 1, "s")) print(pcall(all, gPlayers[1], 1, 2^40, "s"))
        counts()"#,
        r#"
        local function count(n) local t = {} for i = 1, n do t[i] = i * i end for i = n, 1, -2 do t[i] = nil end return #t >= 0, t[1], t[n - 1] end
        local function nest(a, b) local out = 0 for i = a, b do for j = i, b, 2 do if (i + j) % 3 == 0 then goto on end out = out + i * j ::on:: end end return out end
        local function whiles(n) local i, s = 0, "" while i < n do i = i + 1 if i == 3 then s = s .. "three" elseif i > 6 then break else s = s .. i end end repeat i = i - 1 local z = i until z < 2 return s, i end
        local function floats(a, b) local s = 0.0 for x = a, b, 0.25 do s = s + x end for x = b, a, -1 do s = s - x end return s end
        typed_forms()
        for n = 0, 9 do print(count(n + 2)) print(nest(n, 9)) print(whiles(n)) print(floats(n, 5)) end
        print(pcall(nest, 1, "x")) print(pcall(floats, {}, 1)) print(nest(1.5, 4), nest("2", 5))
        counts()"#,
    ];

    #[test]
    fn typed_does_what_lua_does() {
        compare(&PROGRAMS.iter().map(|p| p.to_string()).collect::<Vec<_>>(), &["-O1"]);
    }

    /// Scripts made at random, of all that's typed: SCRIPTS, how many (60); SEED, which.
    #[test]
    fn typed_does_what_lua_does_at_random() {
        let number = |name: &str, or: u64| std::env::var(name).map_or(or, |v| v.parse().unwrap());
        let (count, seed) = (number("SCRIPTS", 60), number("SEED", 1));
        let programs: Vec<String> = (0..count).map(|i| Random::program(seed * 1_000_003 + i)).collect();
        // (every collection of Lua's garbage as soon as it can be, and its stack moved each time it's grown or looked at)
        compare(&programs, &["-O1", "-DSTRESS", "-DHARDSTACKTESTS"]);
    }

    /// What a script's written with: numbers after a seed's, and what's there to be named.
    struct Random {
        state: u64,
        out: String,
        depth: usize,
        /// the locals in reach, and what each is
        names: Vec<(String, What)>,
        made: usize,
        /// in a loop, so that it can be left
        looping: bool,
        functions: Vec<(String, usize)>,
    }

    #[derive(Clone, Copy, PartialEq, Debug)]
    enum What {
        Int,
        Float,
        Bool,
        Player,
        Floor,
        Vec,
        Table,
        Any,
    }

    impl Random {
        fn program(seed: u64) -> String {
            let mut r = Random { state: seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1, out: String::new(), depth: 0, names: vec![], made: 0, looping: false, functions: vec![] };
            r.out += "K_ONE, K_BIG, K_HALF, K_ON = 1, 4294967295, 0.5, true\nV_INT, V_ANY = 3, nil\nlocal up_i, up_f, up_p = 5, 1.5, nil\nlocal up_q, up_w = gPlayers[1], gWorld\n";
            r.out += "local T = { a = 1, b = 2.5, c = \"s\", on = true, texture = 3, 10, 20.5, 30 }\nhalved = quiet\nlocal L = {}\nlocal S = setmetatable({}, { __index = function(t, k) return #tostring(k) end })\n";
            r.out += "local function whole(t) local s = {} for k, v in pairs(t) do s[#s + 1] = tostring(k) .. \"=\" .. (type(v) == \"table\" and getmetatable(v) == nil and whole_of(v) or tostring(v)) end \
                      table.sort(s) return \"{\" .. table.concat(s, \" \") .. \"}\" end\nfunction whole_of(t) return whole(t) end\n";
            r.out += "local function show() for i = 0, 3 do local p = gPlayers[i] print(p.action, p.flags, p.health, p.timer, p.lives, p.bits, p.alive, p.speed, p.angle, p.place, p.pos.x, p.pos.y, \
                      p.pos.z, p.target and p.target.index, p.floor and p.floor.type) end print(gWorld.time, gWorld.gravity, V_INT, up_i, up_f, up_p and up_p.index, up_q.index, T.a, T.b, T.c, T.on, T[1], T[2], T[3], T.new, #L, L[1], L[#L]) end\n";
            let mut names = vec![("T".to_string(), What::Table), ("up_i".to_string(), What::Int), ("up_f".to_string(), What::Float), ("up_q".to_string(), What::Player), ("up_q".to_string(), What::Player)];
            for n in 0..2 + r.below(3) {
                let given = 1 + r.below(4) as usize;
                let kinds = [What::Player, What::Int, What::Float, What::Any];
                let params: Vec<String> = (0..given).map(|i| format!("a{i}")).collect();
                r.names = names.clone();
                r.names.extend(params.iter().cloned().zip(kinds));
                writeln!(r.out, "local function f{n}({})", params.join(", ")).unwrap();
                r.block(9, 0);
                r.out += "end\n";
                r.functions.push((format!("f{n}"), given));
                names.retain(|(n, _)| !n.is_empty());
            }
            r.out += "print(typed_forms())\n";
            for _ in 0..3 {
                for (f, given) in r.functions.clone() {
                    let args = ["gPlayers[%]", "INT", "FLOAT", "ANY"][..given].iter().map(|a| match *a {
                        "INT" => ["0", "1", "-3", "2147483647", "4294967296", "7", "2.0"][r.below(7) as usize].to_string(),
                        "FLOAT" => ["0.0", "-1.5", "1e10", "3.0", "0.1", "2"][r.below(6) as usize].to_string(),
                        "ANY" => ["nil", "true", "5", "2.25", "\"text\"", "\"12\"", "gPlayers[2]", "{ a = 1 }", "false", "gPlayers[1].floor"][r.below(10) as usize].to_string(),
                        a => a.replace('%', &r.below(4).to_string()),
                    });
                    let args = args.collect::<Vec<_>>().join(", ");
                    writeln!(r.out, "print(pcall({f}, {args}))").unwrap();
                }
                r.out += "show()\n";
            }
            r.out + "counts()\n"
        }

        fn below(&mut self, n: u64) -> u64 {
            self.state ^= self.state << 13;
            self.state ^= self.state >> 7;
            self.state ^= self.state << 17;
            (self.state.wrapping_mul(0x2545_F491_4F6C_DD1D) >> 33) % n
        }
        fn one(&mut self, of: &[&str]) -> String {
            of[self.below(of.len() as u64) as usize].to_string()
        }
        fn named(&mut self, what: What) -> Option<String> {
            let all: Vec<String> = self.names.iter().filter(|(_, w)| *w == what).map(|(n, _)| n.clone()).collect();
            if all.is_empty() { None } else { Some(all[self.below(all.len() as u64) as usize].clone()) }
        }

        fn line(&mut self, s: &str) {
            let line = format!("{}{s}\n", "  ".repeat(self.depth + 1));
            self.out += &line;
        }

        /// Statements, `most` at most, a scope of their own; `deep`: in how many others.
        fn block(&mut self, most: u64, deep: usize) {
            let names = self.names.len();
            self.depth += 1;
            for _ in 0..1 + self.below(most) {
                self.statement(deep);
            }
            match self.below(if deep == 0 { 2 } else { 9 }) {
                0 => {
                    let n = self.below(3);
                    let all: Vec<String> = (0..n).map(|_| self.shown()).collect();
                    self.line(&format!("return {}", all.join(", ")));
                }
                1 if self.looping && deep > 0 => self.line("break"),
                _ => {}
            }
            self.depth -= 1;
            self.names.truncate(names);
        }

        /// A value to be printed: none whose text is its place in memory.
        fn shown(&mut self) -> String {
            match self.below(6) {
                0 => self.float(2),
                1 => self.boolean(2),
                2 => self.text(),
                3 => format!("{}.index", self.player(1)),
                _ => self.int(2),
            }
        }

        fn local(&mut self, what: What, value: &str) {
            self.made += 1;
            let name = format!("l{}", self.made);
            self.line(&format!("local {name} = {value}"));
            self.names.push((name, what));
        }

        /// A table written out, `deep` in others: of constants, those in it too, or of what's worked out as well.
        fn table(&mut self, constants: bool, deep: usize) -> String {
            let mut s = String::new();
            for _ in 0..self.below(if deep == 0 { 14 } else { 5 }) {
                let v = match self.below(if constants { 9 } else { 14 }) {
                    0 | 1 | 2 => self.one(&["0", "1", "-1", "300", "-32768", "32768", "2147483648", "7"]),
                    3 => self.one(&["0.5", "-0.0", "1e10", "3.0"]),
                    4 => self.one(&["\"x\"", "\"\"", "\"a text of more than forty bytes, kept otherwise\""]),
                    5 => self.one(&["true", "false"]),
                    6 | 7 if deep < 2 => self.table(constants, deep + 1),
                    6 | 7 | 8 => self.one(&["{}", "{ 1, 2, 3 }", "{ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, -17 }", "{ x = 1 }"]),
                    9 => self.any(),
                    10 => self.boolean(1),
                    11 => self.float(1),
                    12 => self.player(1),
                    _ => self.int(1),
                };
                let key = self.one(&["", "", "a = ", "b = ", "c = ", "x = ", "y = ", "z = ", "on = ", "name = ", "index = ", "r = ", "g = ", "[0] = ", "[2] = ", "[-3] = ", "[70000] = ", "[\"not a name\"] = "]);
                s += &format!("{key}{v}, ");
            }
            format!("{{ {s}}}")
        }

        fn statement(&mut self, deep: usize) {
            let inner = deep + 1;
            match self.below(if deep < 3 { 31 } else { 22 }) {
                0 | 1 => {
                    let v = self.int(3);
                    self.local(What::Int, &v);
                }
                2 => {
                    let v = self.float(3);
                    self.local(What::Float, &v);
                }
                3 => {
                    let v = self.boolean(2);
                    self.local(What::Bool, &v);
                }
                4 | 5 => {
                    let v = self.player(2);
                    self.local(What::Player, &v);
                }
                6 => {
                    let v = self.floor();
                    self.local(What::Floor, &v);
                }
                7 => {
                    let v = format!("{}.pos", self.player(1));
                    self.local(What::Vec, &v);
                }
                8 | 9 => {
                    // one of the locals has another value
                    let what = [What::Int, What::Float, What::Bool, What::Player, What::Int][self.below(5) as usize];
                    if let Some(name) = self.named(what) {
                        let v = self.value(what);
                        self.line(&format!("{name} = {v}"));
                    }
                }
                10 | 11 | 12 | 13 => {
                    let p = self.player(1);
                    let (field, v) = match self.below(12) {
                        0 => ("action", self.int(2)),
                        1 => ("flags", self.int(2)),
                        2 => ("health", self.int(2)),
                        3 => ("timer", self.int(2)),
                        4 => ("lives", self.int(2)),
                        5 => ("alive", self.boolean(2)),
                        6 => ("speed", self.float(2)),
                        7 => ("place", self.int(2)),
                        8 => ("pos.x", self.float(2)),
                        9 => ("target", self.player(1)),
                        10 => (["index", "odd", "none"][self.below(3) as usize], self.int(1)),
                        _ => (["speed", "bits", "angle", "alive"][self.below(4) as usize], self.any()),
                    };
                    self.line(&format!("do local q = {p} q.{field} = {v} end"));
                }
                14 => {
                    let (key, v) = (self.one(&["a", "b", "new", "on"]), self.any());
                    self.line(&format!("T.{key} = {v}"));
                    if self.below(2) == 0 {
                        self.line("T.a = 1 T.b = 2.5");
                    }
                }
                15 => {
                    let v = self.int(2);
                    match self.below(8) {
                        0 => self.line("V_GONE = nil"),
                        1 => self.line("if V_GONE then V_GONE = nil else V_GONE = 4 end"),
                        2 => self.line("QUARTER_ = QUARTER ACT_LOW = V_GONE print(V_GONE, ACT_LOW, V_NEVER)"),
                        3 => {
                            let (name, value) = (self.one(&["_G.V_GONE", "_G.V_NEVER", "V_NEVER", "FLAG_ON2", "_G.FLAG_ON2"]), self.one(&["nil", "6", "nil", "2.5"]));
                            self.line(&format!("{name} = {value} print(V_GONE, V_NEVER, FLAG_ON2)"));
                        }
                        4 => self.line("MADE = (MADE or 0) + 1 _G[\"made\" .. MADE] = MADE _ENV[\"own\" .. MADE] = MADE print(made1, made2, own1, own3, MADE)"),
                        _ => {}
                    }
                    let to = self.one(&["V_INT", "up_i", "T[2]", "T[1]"]);
                    // (no hole in T: how long it is then is anyone's guess)
                    self.line(&format!("{to} = {v}{}", if to.starts_with('T') { " or 0" } else { "" }));
                }
                16 => {
                    let v = if self.below(2) == 0 { self.player(1) } else { "nil".into() };
                    self.line(&format!("up_p = {v}"));
                    if self.below(3) == 0 {
                        let v = if self.below(6) == 0 { "gWorld".into() } else { self.player(1) };
                        self.line(&format!("up_q = {v}"));
                    }
                }
                17 => {
                    let (p, i, b) = (self.player(1), self.int(1), self.boolean(1));
                    let s = [
                        format!("set_flags({p}, {i})"),
                        format!("turn({p}, {b})"),
                        "tick()".into(),
                        "not_there(1, 2)".into(),
                        format!("drop_floor({})", i.len() % 4),
                        format!("loud({b})"),
                        format!("vec_double({p}.pos, gPlayers[2].pos)"),
                        format!("table.insert(L, {i})"),
                    ];
                    let s = &s[self.below(8) as usize];
                    self.line(s);
                }
                18 | 19 | 20 => {
                    let (a, b) = (self.shown(), self.shown());
                    self.line(&format!("print({a}, {b})"));
                }
                21 => {
                    let constants = self.below(2) == 0;
                    let (table, key) = (self.table(constants, 0), self.one(&["a", "x", "on", "name", "new", "none"]));
                    let (v, more) = (self.any(), self.one(&["", " t.more = {} t.a = nil t.b = 5", " for i = 1, 20 do t[\"n\" .. i] = i end", " t[#t + 1] = 1", " local x = t.x t.x = t.y t.y = x"]));
                    self.line(&format!("do local t = {table} local had = type(t.{key}) t.{key} = {v}{more} print(had, whole(t)) end"));
                }
                22 | 23 => {
                    let c = self.boolean(2);
                    self.line(&format!("if {c} then"));
                    self.block(4, inner);
                    if self.below(3) == 0 {
                        let c = self.boolean(2);
                        self.line(&format!("elseif {c} then"));
                        self.block(3, inner);
                    }
                    if self.below(2) == 0 {
                        self.line("else");
                        self.block(3, inner);
                    }
                    self.line("end");
                }
                24 | 25 | 30 => {
                    let (from, to, step) = (self.one(&["0", "1", "3", "-2", "1.0", "4", "up_i"]), self.one(&["2", "3", "COUNT - 1", "0", "2.5", "K_ONE", "#T"]), self.one(&["", "", ", 1", ", -1", ", 2", ", 0.5"]));
                    self.made += 1;
                    let name = format!("i{}", self.made);
                    // (some start or go on for long)
                    self.line(&format!("for {name} = {from}, {to}{step} do"));
                    self.names.push((name, if from.contains('.') || step.contains('.') { What::Float } else { What::Int }));
                    let was = std::mem::replace(&mut self.looping, true);
                    self.block(4, inner);
                    self.looping = was;
                    self.names.pop();
                    self.line("end");
                }
                26 => {
                    self.made += 1;
                    let (k, v) = (format!("k{}", self.made), format!("v{}", self.made));
                    self.line(&format!("for {k}, {v} in ipairs(T) do"));
                    self.names.extend([(k, What::Int), (v, What::Any)]);
                    let was = std::mem::replace(&mut self.looping, true);
                    self.block(3, inner);
                    self.looping = was;
                    self.names.truncate(self.names.len() - 2);
                    self.line("end");
                }
                27 => {
                    self.made += 1;
                    let (name, most) = (format!("w{}", self.made), 1 + self.below(4));
                    self.line(&format!("local {name} = 0"));
                    let c = self.boolean(1);
                    let repeats = self.below(2) == 0;
                    self.line(&if repeats { "repeat".into() } else { format!("while {name} < {most} and ({c} or {name} < 2) do") });
                    self.line(&format!("  {name} = {name} + 1"));
                    let was = std::mem::replace(&mut self.looping, true);
                    // (nothing after what leaves it: a block of its own)
                    self.line("  do");
                    self.block(3, inner);
                    self.line("  end");
                    self.looping = was;
                    self.line(&if repeats { format!("until {name} >= {most}") } else { "end".into() });
                    self.names.push((name, What::Int));
                }
                28 => {
                    // a function of its own, that has some of what's here
                    self.made += 1;
                    let name = format!("g{}", self.made);
                    self.line(&format!("local function {name}(x)"));
                    let names = self.names.len();
                    self.names.push(("x".into(), What::Any));
                    let was = std::mem::replace(&mut self.looping, false);
                    self.block(3, inner.max(2));
                    self.looping = was;
                    self.names.truncate(names);
                    self.line("end");
                    let v = self.any();
                    let call = if self.below(2) == 0 { format!("pcall({name}, {v})") } else { format!("{name}({v})") };
                    self.line(&format!("print({call})"));
                }
                _ => {
                    if let Some((f, given)) = self.functions.last().cloned() {
                        let args = [self.player(1), self.int(1), self.float(1), self.any()][..given].join(", ");
                        if self.below(2) == 0 {
                            self.line(&format!("print({f}({args}))"));
                        } else {
                            self.local(What::Any, &format!("{f}({args})"));
                        }
                    }
                }
            }
        }

        fn value(&mut self, what: What) -> String {
            match what {
                What::Int => self.int(2),
                What::Float => self.float(2),
                What::Bool => self.boolean(2),
                What::Player => self.player(1),
                _ => self.any(),
            }
        }

        /// Whatever: now and then not what's asked for either.
        fn any(&mut self) -> String {
            match self.below(9) {
                0 => "nil".into(),
                1 => self.one(&["\"x\"", "\"7\"", "\"\""]),
                2 => self.boolean(1),
                3 => self.float(1),
                4 => self.named(What::Any).unwrap_or("1".into()),
                5 => self.one(&["T.a", "T.b", "T.none", "T[2]", "S.abc", "V_ANY", "V_INT", "up_i", "gPlayers[1].odd"]),
                _ => self.int(1),
            }
        }

        fn text(&mut self) -> String {
            if self.below(3) == 0 {
                return format!("({} .. \":\" .. {})", self.int(1), self.one(&["\"t\"", "T.c", "T.a", "K_ONE"]));
            }
            self.one(&["\"abc\"", "T.c", "gPlayers[0].odd", "\"a string that is longer than forty characters, so not a short one\""])
        }

        fn int(&mut self, deep: usize) -> String {
            if self.below(60) == 0 {
                return self.any();
            }
            if deep == 0 || self.below(3) == 0 {
                return match self.below(5) {
                    0 | 1 => self.named(What::Int).unwrap_or("2".into()),
                    2 => self.one(&["K_ONE", "K_BIG", "FLAG_ON", "ACT_HIGH", "COUNT", "V_INT"]),
                    _ => self.one(&["0", "1", "2", "-1", "7", "-40", "255", "65536", "2147483647", "-2147483648", "4294967295", "4294967296", "0x10", "math.maxinteger"]),
                };
            }
            let d = deep - 1;
            match self.below(17) {
                0..=4 => format!("{}.{}", self.player(d), self.one(&["index", "action", "flags", "health", "timer", "lives", "bits", "angle"])),
                5 => format!("({} {} {})", self.int(d), self.one(&["+", "-", "*"]), self.int(d)),
                6 => format!("({} {} {})", self.int(d), self.one(&["&", "|", "~"]), self.int(d)),
                7 => format!("({} {} {})", self.int(d), self.one(&["%", "//"]), self.one(&["2", "3", "7", "-3", "10"])),
                8 => format!("({} {} {})", self.int(d), self.one(&["<<", ">>"]), self.one(&["1", "4", "31", "0"])),
                9 => format!("{}({})", self.one(&["-", "~"]), self.int(d)),
                10 => format!("add({}, {})", self.int(d), self.int(d)),
                11 => format!("{}({})", self.one(&["narrow", "signed8", "short_", "ushort", "wide"]), self.int(d)),
                12 => self.one(&["world_time()", "gWorld.time", "length(\"four\")", "#T", "T[1]", "T.a", "S.abcd", "length(T.c)", "#T.c", "tile(T, 5)", "halved(9)"]),
                13 => format!("({} and {} or {})", self.boolean(d), self.int(d), self.int(d)),
                14 => format!("{}.{}", self.floor(), self.one(&["type", "force"])),
                15 => match self.below(4) {
                    0 => format!("math.ceil({})", self.float(d)),
                    1 => format!("math.{}({}, {})", self.one(&["max", "min"]), self.int(d), self.int(d)),
                    2 => format!("halved({})", self.int(d)),
                    _ => format!("math.floor({})", self.float(d)),
                },
                _ => self.named(What::Int).unwrap_or("3".into()),
            }
        }

        fn float(&mut self, deep: usize) -> String {
            if self.below(60) == 0 {
                return self.any();
            }
            if deep == 0 || self.below(3) == 0 {
                return match self.below(4) {
                    0 | 1 => self.named(What::Float).unwrap_or("0.75".into()),
                    2 => self.one(&["K_HALF", "QUARTER", "up_f", "T.b"]),
                    _ => self.one(&["0.0", "1.5", "-2.25", "1e9", "0.1", "100.0", "3.0"]),
                };
            }
            let d = deep - 1;
            match self.below(9) {
                0 | 1 => format!("{}.{}", self.player(d), self.one(&["speed", "pos.x", "pos.y", "place"])),
                2 | 3 => format!("({} {} {})", self.float(d), self.one(&["+", "-", "*", "/"]), self.float(d)),
                4 => format!("({} {} {})", self.float(d), self.one(&["+", "-", "*"]), self.int(d)),
                5 => format!("({} / {})", self.int(d), self.one(&["2", "4", "3", "0.5"])),
                6 => match self.below(4) {
                    0 => format!("math.{}({}, {})", self.one(&["max", "min"]), self.float(d), self.float(d)),
                    1 => format!("math.abs({})", self.float(d)),
                    2 => self.named(What::Vec).map_or("measure(T.c)".into(), |v| format!("vec_length({v})")),
                    _ => format!("scale({}, {})", self.float(d), self.float(d)),
                },
                7 => format!("({} ^ 2)", self.float(d)),
                _ => self.named(What::Vec).map_or("gWorld.gravity".into(), |v| format!("{v}.y")),
            }
        }

        fn boolean(&mut self, deep: usize) -> String {
            if self.below(60) == 0 {
                return self.any();
            }
            if deep == 0 || self.below(4) == 0 {
                return match self.below(3) {
                    0 | 1 => self.named(What::Bool).unwrap_or("true".into()),
                    _ => self.one(&["true", "false", "K_ON", "T.on", "T.none", "up_p"]),
                };
            }
            let d = deep - 1;
            match self.below(13) {
                0 | 1 | 2 => format!("({} {} {})", self.int(d), self.one(&["==", "~=", "<", "<=", ">", ">="]), self.int(d)),
                3 | 4 => format!("({} {} {})", self.float(d), self.one(&["<", "<=", ">", "==", "~="]), if self.below(2) == 0 { self.int(d) } else { self.float(d) }),
                5 => format!("(not {})", self.boolean(d)),
                6 => format!("({} {} {})", self.boolean(d), self.one(&["and", "or"]), self.boolean(d)),
                7 => format!("{}.alive", self.player(d)),
                8 => format!("is_alive({})", self.player(d)),
                9 => format!("({} {} {})", self.player(d), self.one(&["==", "~="]), if self.below(2) == 0 { self.player(d) } else { "nil".into() }),
                10 => format!("({}.{} {} nil)", self.player(d), self.one(&["target", "floor"]), self.one(&["==", "~="])),
                11 => format!("({} == {})", self.one(&["T.c", "T.none", "gPlayers[3].odd"]), self.one(&["\"s\"", "\"odd\"", "1"])),
                _ => format!("({} {} {})", self.any(), self.one(&["==", "~="]), self.any()),
            }
        }

        fn player(&mut self, deep: usize) -> String {
            if self.below(80) == 0 {
                return "T".into();
            }
            if deep == 0 || self.below(2) == 0 {
                return match self.named(What::Player) {
                    Some(p) if self.below(4) != 0 => p,
                    _ => self.one(&["gPlayers[0]", "gPlayers[1]", "gPlayers[2]", "gPlayers[3]", "gWorld.who"]),
                };
            }
            let d = deep - 1;
            match self.below(7) {
                0 | 1 => format!("(nearest({}, {}) or gPlayers[1])", self.player(d), self.float(d)),
                2 => format!("({}.target or gPlayers[2])", self.player(d)),
                3 => format!("gPlayers[{} & 3]", self.int(d)),
                4 => format!("gPlayers[{}.index]", self.player(d)),
                5 => format!("({} and {} or {})", self.boolean(d), self.player(d), self.player(d)),
                // (nil, now and then)
                _ => format!("{}.target", self.player(d)),
            }
        }

        fn floor(&mut self) -> String {
            match self.named(What::Floor) {
                Some(f) if self.below(3) != 0 => f,
                _ if self.below(2) == 0 => format!("floor_of({})", self.player(0)),
                _ => format!("{}.floor", self.player(0)),
            }
        }
    }
}
