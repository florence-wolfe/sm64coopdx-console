//! The tables that a script writes out, as the console makes them (n64/lua/ltable.c), each the one that Lua would, down to where its
//! names are in it, which is the order `pairs` gives them in:
//! - a list of whole numbers, and any table of constants, those in it too, stays in the cartridge until it's looked into. Some of a
//!   mod's functions write whole tables of colors each time they're called, and look into one;
//! - one whose names are known is made with its nodes, which its values are put straight into. Lua looks for each, finds it isn't
//!   there and makes a place for it, 500 of the console's cycles. (One given nil keeps its place, which Lua gives to the next name
//!   that would have it: `pairs` may give those after it in another order then.)

use super::lua_c::{MAX_SHORT, fb2int, targets};
use super::luac::{Constant, Function, Op, Rk, rk};
use super::typed::uses;
use std::collections::{BTreeMap, BTreeSet, HashMap};

/// How many whole numbers a table is written out with for them to stay in the cartridge.
const LIST: usize = 16;
/// How many constants a table is, for that, with no other table in it.
const CONSTANTS: usize = 8;

/// What's in the cartridge of a table (`Table::words`), and whether it's a list of whole numbers: n64/lua/lobject.h's laot_Numbers.
#[derive(Debug, PartialEq)]
pub struct Written {
    pub numbers: bool,
    pub words: Vec<u16>,
}

/// Such a table that's made with its nodes: 2^`size` of them, taken down to `free`.
#[derive(Debug, PartialEq, Clone, Copy)]
pub struct Record {
    pub size: u32,
    pub free: usize,
}

/// A function's tables, by their NEWTABLEs, and the instruction after what fills them; and its records, with the node, and what's next of
/// it, that each of the SETTABLEs after one fills.
#[derive(Default)]
pub struct Tables {
    pub written: BTreeMap<usize, (Written, usize)>,
    pub records: BTreeMap<usize, Record>,
    pub puts: BTreeMap<usize, i32>,
}

impl Tables {
    /// Whether instruction `pc` puts something in one that stays in the cartridge: it isn't run.
    pub fn has(&self, pc: usize) -> bool {
        self.written.range(..pc).next_back().is_some_and(|(_, (_, end))| pc < *end)
    }
}

enum Value {
    Boolean(bool),
    Integer(i64),
    Float(f64),
    /// (its place among the script's)
    String(usize),
    Table(Table),
}

/// One as it's written out: the sizes its NEWTABLE says, as the bytes they are, its names (and other keys) and its list
struct Table {
    sizes: (u32, u32),
    named: Vec<(Value, Value)>,
    listed: Vec<Value>,
}

/// Whether so many are as many as a NEWTABLE's byte says: nothing comes after them
fn whole(n: usize, byte: u32) -> bool {
    n <= fb2int(byte) as usize && byte.checked_sub(1).is_none_or(|b| n > fb2int(b) as usize)
}

impl Table {
    fn numbers(&self) -> Option<Vec<i64>> {
        let numbers: Vec<i64> = self.listed.iter().map(|x| if let Value::Integer(n) = x { Some(*n) } else { None }).collect::<Option<_>>()?;
        let within = |lo: i64, hi: i64| numbers.iter().all(|x| (lo..=hi).contains(x));
        (self.named.is_empty() && numbers.len() >= LIST && (within(0, 0xFFFF) || within(-0x8000, 0x7FFF))).then_some(numbers)
    }

    fn is_whole(&self) -> bool {
        whole(self.listed.len(), self.sizes.0) && whole(self.named.len(), self.sizes.1)
    }

    fn inside(&self) -> impl Iterator<Item = &Table> {
        let values = self.named.iter().map(|(_, v)| v).chain(&self.listed);
        values.filter_map(|v| if let Value::Table(t) = v { Some(t) } else { None })
    }

    /// Whether `words` has room for its sizes.
    fn fits(&self) -> bool {
        self.numbers().is_some() || (fb2int(self.sizes.0.max(self.sizes.1)) <= 0xFFFF && self.inside().all(Table::fits))
    }

    /// How it is in the cartridge, after what's there already: n64/lua/lobject.h's laot_Numbers, or as n64/lua/ltable.c's
    /// `write_literal` reads it. Where it begins.
    fn words(&self, to: &mut Vec<u16>) -> usize {
        let start = to.len();
        if let Some(numbers) = self.numbers() {
            to.extend([(numbers.len() >> 16) as u16, numbers.len() as u16, numbers.iter().any(|x| *x < 0) as u16]);
            to.extend(numbers.iter().map(|x| *x as u16));
            return start;
        }
        to.extend([fb2int(self.sizes.0), fb2int(self.sizes.1), self.named.len() as u32, self.listed.len() as u32].map(|x| x as u16));
        let mut inside = vec![];
        for (key, value) in &self.named {
            let at = to.len();
            to.push(0);
            to[at] = key.word(to, &mut inside) | value_kind(value) << 4;
            value.word(to, &mut inside);
        }
        for value in &self.listed {
            to.push(value_kind(value));
            value.word(to, &mut inside);
        }
        for (at, table) in inside {
            let from = table.words(to) - start;
            (to[at], to[at + 1]) = ((from >> 16) as u16, from as u16);
        }
        start
    }
}

/// What a key or a value is, as n64/lua/ltable.c has it (LIT_FALSE and on)
fn value_kind(value: &Value) -> u16 {
    match value {
        Value::Boolean(b) => *b as u16,
        Value::Integer(n) if i16::try_from(*n).is_ok() => 2,
        Value::Integer(_) => 3,
        Value::Float(_) => 4,
        Value::String(_) => 5,
        Value::Table(t) if t.sizes == (0, 0) => 8,
        Value::Table(t) if t.numbers().is_some() => 7,
        Value::Table(_) => 6,
    }
}

impl Value {
    /// Its words, put there, a table's to be where it is (`inside`); and what it is.
    fn word<'a>(&'a self, to: &mut Vec<u16>, inside: &mut Vec<(usize, &'a Table)>) -> u16 {
        let kind = value_kind(self);
        match self {
            Value::Boolean(_) => {}
            Value::Integer(n) if kind == 2 => to.push(*n as u16),
            Value::Integer(n) => to.extend([(*n >> 16) as u16, *n as u16]),
            Value::Float(x) => to.extend([48, 32, 16, 0].map(|by| (x.to_bits() >> by) as u16)),
            Value::String(s) => to.push(*s as u16),
            Value::Table(_) if kind == 8 => {}
            Value::Table(t) => {
                inside.push((to.len(), t));
                to.extend([0, 0]);
            }
        }
        kind
    }
}

/// The table that the NEWTABLE at `pc` begins, as far as it's written out with constants, and the instruction after that.
fn constants(f: &Function, pc: usize, targets: &BTreeSet<usize>, strings: &dyn Fn(&[u8]) -> usize) -> Option<(Table, usize)> {
    let own = f.code[pc].a();
    let constant = |k: usize| match &f.constants[k] {
        Constant::Boolean(b) => Some(Value::Boolean(*b)),
        Constant::Integer(n) if i32::try_from(*n).is_ok() => Some(Value::Integer(*n)),
        Constant::Float(x) => Some(Value::Float(*x)),
        Constant::String(s) if s.len() <= MAX_SHORT => Some(strings(s)).filter(|s| *s <= 0xFFFF).map(Value::String),
        _ => None,
    };
    let new = |pc: usize| Table { sizes: (f.code[pc].b(), f.code[pc].c()), named: vec![], listed: vec![] };
    let mut has: HashMap<u32, Value> = HashMap::from([(own, Value::Table(new(pc)))]);
    let (mut at, mut end) = (pc + 1, pc + 1);
    while let Some(i) = f.code.get(at).filter(|_| !targets.contains(&at)) {
        let (a, mut after) = (i.a(), at + 1);
        // a register's, or a constant's; a register's is that no more
        let mut take = |x: u32| match rk(x) {
            Rk::Constant(k) => constant(k as usize),
            Rk::Register(r) if r > own => has.remove(&r),
            Rk::Register(_) => None,
        };
        match i.op() {
            Op::LoadK | Op::LoadKx if a > own => {
                let k = if i.op() == Op::LoadK {
                    i.bx()
                } else {
                    after += 1;
                    f.code[at + 1].ax()
                };
                let Some(value) = constant(k as usize) else { break };
                has.insert(a, value);
            }
            Op::LoadBool if a > own && i.c() == 0 => {
                has.insert(a, Value::Boolean(i.b() != 0));
            }
            Op::NewTable if a > own => {
                has.insert(a, Value::Table(new(at)));
            }
            Op::SetTable if a >= own => {
                let (Some(key), Some(value)) = (take(i.b()), take(i.c())) else { break };
                let Some(Value::Table(t)) = has.get_mut(&a) else { break };
                let same = |k: &Value| match (k, &key) {
                    (Value::Integer(x), Value::Integer(y)) => x == y,
                    (Value::String(x), Value::String(y)) => x == y,
                    _ => false,
                };
                let fits = match key {
                    Value::Integer(n) => !(1..=i64::from(fb2int(t.sizes.0))).contains(&n), // (it'd be in the list)
                    Value::String(_) => true,
                    _ => false,
                };
                if !fits || t.named.len() == fb2int(t.sizes.1) as usize || t.named.iter().any(|(k, _)| same(k)) {
                    break;
                }
                t.named.push((key, value));
            }
            Op::SetList if a >= own && i.b() != 0 => {
                let turn = if i.c() != 0 {
                    i.c()
                } else {
                    after += 1;
                    f.code[at + 1].ax()
                };
                let Some(items) = (a + 1..=a + i.b()).map(|r| has.remove(&r)).collect::<Option<Vec<_>>>() else { break };
                let Some(Value::Table(t)) = has.get_mut(&a) else { break };
                if t.listed.len() + 50 != turn as usize * 50 || t.listed.len() + items.len() > fb2int(t.sizes.0) as usize {
                    break;
                }
                t.listed.extend(items);
            }
            _ => break,
        }
        at = after;
        // (what's in it isn't in a register any more: it's as it is until it has more)
        if matches!(i.op(), Op::SetTable | Op::SetList) && a == own {
            end = at;
        }
    }
    let Some(Value::Table(table)) = has.remove(&own) else { return None };
    Some((table, end))
}

/// Lua's hash of a name, as the console has it (no seed: n64/lua/lstate.c, luaS_hash)
fn hash(s: &[u8]) -> u32 {
    let step = (s.len() >> 5) + 1;
    let (mut h, mut l) = (s.len() as u32, s.len());
    while l >= step {
        h ^= (h << 5).wrapping_add(h >> 2).wrapping_add(u32::from(s[l - 1]));
        l -= step;
    }
    h
}

/// Where each of `names` is among 2^`size` nodes once they're all put in, one after another, and what's next of it (ltable.c's
/// luaH_newkey); and down to where the nodes are taken.
fn nodes(names: &[&[u8]], size: u32) -> (Vec<(usize, i32)>, usize) {
    #[derive(Clone, Copy)]
    struct Node {
        name: Option<usize>,
        next: i32,
    }
    let count = 1usize << size;
    let mut nodes = vec![Node { name: None, next: 0 }; count];
    let mut free = count;
    let main = |k: usize| hash(names[k]) as usize & (count - 1);
    let on = |at: usize, by: i32| (at as i64 + i64::from(by)) as usize;
    let by = |to: usize, from: usize| to as i32 - from as i32;
    for k in 0..names.len() {
        let mut at = main(k);
        if let Some(other) = nodes[at].name {
            free = (0..free).rev().find(|i| nodes[*i].name.is_none()).unwrap(); // (no more names than nodes)
            let theirs = main(other);
            if theirs != at {
                // the one there isn't where it'd be first: it goes to the free one
                let mut before = theirs;
                while on(before, nodes[before].next) != at {
                    before = on(before, nodes[before].next);
                }
                nodes[before].next = by(free, before);
                nodes[free] = nodes[at];
                if nodes[at].next != 0 {
                    nodes[free].next += by(at, free);
                    nodes[at].next = 0;
                }
            } else {
                if nodes[at].next != 0 {
                    nodes[free].next = by(on(at, nodes[at].next), free);
                }
                nodes[at].next = by(free, at);
                at = free;
            }
        }
        nodes[at].name = Some(k);
    }
    let place = |k: usize| nodes.iter().position(|n| n.name == Some(k)).unwrap();
    ((0..names.len()).map(|k| (place(k), nodes[place(k)].next)).collect(), free)
}

/// The names that the table of the NEWTABLE at `pc` is given one after another, with nothing else seen of it between: by the
/// SETTABLEs that do.
fn names<'a>(f: &'a Function, pc: usize, targets: &BTreeSet<usize>) -> Vec<(usize, &'a [u8])> {
    let (own, most) = (f.code[pc].a(), fb2int(f.code[pc].c()) as usize);
    let mut names: Vec<(usize, &[u8])> = vec![];
    for (at, &i) in f.code.iter().enumerate().skip(pc + 1) {
        if names.len() == most || targets.contains(&at) {
            break;
        }
        if i.op() == Op::SetTable && i.a() == own {
            let name = match rk(i.b()) {
                Rk::Constant(k) => match &f.constants[k as usize] {
                    Constant::String(s) if s.len() <= MAX_SHORT => &s[..],
                    _ => break,
                },
                Rk::Register(_) => break,
            };
            if matches!(rk(i.c()), Rk::Register(r) if r == own) || names.iter().any(|(_, n)| *n == name) {
                break;
            }
            names.push((at, name));
            continue;
        }
        let jumps = matches!(
            i.op(),
            Op::Jmp | Op::Eq | Op::Lt | Op::Le | Op::Test | Op::TestSet | Op::ForLoop | Op::ForPrep | Op::TForCall | Op::TForLoop | Op::Return | Op::TailCall
        ) || (i.op() == Op::LoadBool && i.c() != 0);
        let (read, written) = uses(f, i);
        if jumps || read.has(own) || written.has(own) {
            break;
        }
    }
    names
}

/// The tables that `f` writes out.
pub fn tables(f: &Function, strings: &dyn Fn(&[u8]) -> usize) -> Tables {
    let targets = targets(f);
    let mut tables = Tables::default();
    let mut pc = 0;
    while pc < f.code.len() {
        let i = f.code[pc];
        pc += 1;
        if i.op() != Op::NewTable {
            continue;
        }
        let at = pc - 1;
        if let Some((table, end)) = constants(f, at, &targets, strings).filter(|(t, _)| t.is_whole() && t.fits()) {
            let numbers = table.numbers().is_some();
            if numbers || table.inside().next().is_some() || table.named.len() + table.listed.len() >= CONSTANTS {
                let mut words = vec![];
                table.words(&mut words);
                tables.written.insert(at, (Written { numbers, words }, end));
                pc = end;
                continue;
            }
        }
        if i.b() == 0 && i.c() != 0 {
            let names = names(f, at, &targets);
            if names.is_empty() {
                continue;
            }
            let size = fb2int(i.c()).next_power_of_two().trailing_zeros();
            let (places, free) = nodes(&names.iter().map(|(_, n)| *n).collect::<Vec<_>>(), size);
            tables.records.insert(at, Record { size, free });
            tables.puts.extend(names.iter().zip(places).map(|((at, _), (node, next))| (*at, next << 16 | node as i32)));
        }
    }
    tables
}
