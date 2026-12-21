//! A mod's scripts made C, for the console's Lua (n64/lua: Lua 5.3's runtime without its interpreter, LUA_AOT): each
//! of a script's Lua functions (luac.rs) one C function doing for each of its instructions what Lua's interpreter did
//! (lvm.c's luaV_execute, whose macros laot.h has), its operands and jumps worked out here, its constants in its code
//! (numbers as they are, strings the script's, made once as it's loaded); and the script's functions' prototypes
//! (luac::prototypes) its entry loads them with, each given its code (luaV_aotload).

use super::luac::{self, Constant, Function, Op, Rk, rk};
use std::collections::{BTreeSet, HashMap};
use std::fmt::Write;

/// What a script's C is compiled for: the machine its prototypes are written for (lundump.c reads them as its own).
#[derive(Clone, Copy)]
pub struct Target {
    pub big_endian: bool,
    pub size_t: usize,
}

/// The console's: MIPS, big-endian, 32-bit.
pub const CONSOLE: Target = Target { big_endian: true, size_t: 4 };

/// Lua's LUAI_MAXSHORTLEN: strings this long at most are short (interned, looked for by luaH_getshortstr).
const MAX_SHORT: usize = 40;

/// A script's strings: each one once, in the order its functions (depth first) first have them.
#[derive(Default)]
struct Strings {
    all: Vec<Vec<u8>>,
    index: HashMap<Vec<u8>, usize>,
}

impl Strings {
    fn of(&mut self, f: &Function) {
        for k in &f.constants {
            if let Constant::String(s) = k {
                if !self.index.contains_key(s) {
                    self.index.insert(s.clone(), self.all.len());
                    self.all.push(s.clone());
                }
            }
        }
        f.functions.iter().for_each(|g| self.of(g));
    }
}

/// The C of a script, `main` (read by luac.rs): its functions, then `int entry(lua_State *L)`, which loads the
/// script (named `name` in its errors) as lua_load does and pushes its main function, or its error.
pub fn script(main: &Function, name: &str, entry: &str, target: Target) -> String {
    let mut strings = Strings::default();
    strings.of(main);
    let mut out = String::from("/* made by the app of a script's Lua (netplay/app/src/convert/lua_c.rs) */\n#include \"laot.h\"\n");
    write!(out, "\n/* its strings (luaV_aotload makes them) */\nstatic TString *strs[{}];\n", strings.all.len().max(1)).unwrap();
    let mut n = 0;
    function(main, &strings, &mut n, &mut out);
    out += "\nstatic const lua_AotFunction functions[] = {";
    for i in 0..n {
        out += if i % 8 == 0 { "\n  " } else { " " };
        write!(out, "f{i},").unwrap();
    }
    out += "\n};\n\nstatic const char texts[] =";
    for s in &strings.all {
        write!(out, "\n  {}", c_string(s)).unwrap();
    }
    if strings.all.is_empty() {
        out += " \"\"";
    }
    out += ";\n\nstatic const unsigned int lengths[] = {";
    for (i, s) in strings.all.iter().enumerate() {
        out += if i % 16 == 0 { "\n  " } else { " " };
        write!(out, "{},", s.len()).unwrap();
    }
    if strings.all.is_empty() {
        out += "0";
    }
    out += "\n};\n\nstatic const unsigned char protos[] = {";
    for (i, b) in luac::prototypes(main, target.big_endian, target.size_t).iter().enumerate() {
        out += if i % 16 == 0 { "\n  " } else { " " };
        write!(out, "{b},").unwrap();
    }
    write!(
        out,
        "\n}};\n\nint {entry} (lua_State *L) {{\n  return luaV_aotload(L, (const char *)protos, sizeof protos, functions, {n},\n                      \
         strs, texts, lengths, {}, {});\n}}\n",
        strings.all.len(),
        c_string(name.as_bytes())
    )
    .unwrap();
    out
}

/// A C string literal of `s`.
fn c_string(s: &[u8]) -> String {
    let mut out = String::from("\"");
    for &b in s {
        match b {
            // ('?' too: no trigraphs)
            b'"' | b'\\' | b'?' => write!(out, "\\{}", b as char).unwrap(),
            0x20..=0x7E => out.push(b as char),
            _ => write!(out, "\\{b:03o}").unwrap(),
        }
    }
    out + "\""
}

/// An integer constant in C (a lua_Integer: long long).
fn c_integer(x: i64) -> String {
    if x == i64::MIN { "(-9223372036854775807LL - 1)".into() } else { format!("{x}LL") }
}

/// Lua's luaO_fb2int: a table's size as NEWTABLE has it ("floating point byte": eeeeexxx).
fn fb2int(x: u32) -> u32 {
    if x < 8 { x } else { ((x & 7) + 8) << ((x >> 3) - 1) }
}

/// `f`'s C, as function `*n` (then the functions it makes, depth first, as luaV_aotload gives them their code).
fn function(f: &Function, strings: &Strings, n: &mut usize, out: &mut String) {
    let me = *n;
    *n += 1;
    let code = &f.code;
    // the instructions jumped to: by jumps and loops, and past the jump after a test
    let mut targets = BTreeSet::new();
    for (pc, i) in code.iter().enumerate() {
        match i.op() {
            Op::Jmp | Op::ForLoop | Op::ForPrep | Op::TForLoop => {
                targets.insert((pc as i64 + 1 + i.sbx() as i64) as usize);
            }
            Op::LoadBool if i.c() != 0 => {
                targets.insert(pc + 2);
            }
            Op::Eq | Op::Lt | Op::Le | Op::Test | Op::TestSet => {
                targets.insert(pc + 2);
            }
            _ => {}
        }
    }
    // constant k set into the TValue at `to`
    let set = |to: &str, k: usize| match &f.constants[k] {
        Constant::Nil => format!("setnilvalue({to});"),
        Constant::Boolean(b) => format!("setbvalue({to}, {});", *b as u8),
        Constant::Integer(x) => format!("setivalue({to}, {});", c_integer(*x)),
        Constant::Float(x) => format!("setfltvalue({to}, luaV_aotfloat({:#018x}ULL));", x.to_bits()),
        Constant::String(s) => format!("setsvalue2s(L, {to}, strs[{}]);", strings.index[s]),
    };
    // an operand B or C: what to declare first (a constant's TValue, `name`), and the TValue's address
    let operand = |x: u32, name: &str| match rk(x) {
        Rk::Register(r) => (String::new(), format!("base+{r}")),
        Rk::Constant(k) => (format!("TValue {name}; {} ", set(&format!("&{name}"), k as usize)), format!("&{name}")),
    };
    // a table's key that's a constant short string or integer: its own lookup
    enum Key {
        Short(usize),
        Integer(i64),
        Other,
    }
    let key = |x: u32| match rk(x) {
        Rk::Constant(k) => match &f.constants[k as usize] {
            Constant::String(s) if s.len() <= MAX_SHORT => Key::Short(strings.index[s]),
            Constant::Integer(i) => Key::Integer(*i),
            _ => Key::Other,
        },
        Rk::Register(_) => Key::Other,
    };
    // t[key] into `to`, and t[key] = value
    let get = |t: &str, x: u32, to: &str| match key(x) {
        Key::Short(s) => format!("getshrstrProtected(L, {t}, strs[{s}], {to});"),
        Key::Integer(i) => format!("getintProtected(L, {t}, {}, {to});", c_integer(i)),
        Key::Other => {
            let (declare, k) = operand(x, "kc");
            format!("{{ {declare}gettableProtected(L, {t}, {k}, {to}); }}")
        }
    };
    let put = |t: &str, x: u32, value: u32| {
        let (declare, v) = operand(value, "kv");
        match key(x) {
            Key::Short(s) => format!("{{ {declare}setshrstrProtected(L, {t}, strs[{s}], {v}); }}"),
            Key::Integer(i) => format!("{{ {declare}setintProtected(L, {t}, {}, {v}); }}", c_integer(i)),
            Key::Other => {
                let (declare_k, k) = operand(x, "kk");
                format!("{{ {declare}{declare_k}settableProtected(L, {t}, {k}, {v}); }}")
            }
        }
    };
    let r = |x: u32| format!("base+{x}");
    let mut c = String::new();
    for (pc, &i) in code.iter().enumerate() {
        if targets.contains(&pc) {
            writeln!(c, " L{pc}:;").unwrap();
        }
        let (a, b, cc) = (i.a(), i.b(), i.c());
        let jump = |pc: usize| (pc as i64 + 1 + i.sbx() as i64) as usize;
        let skip = pc + 2;
        // the next instruction's Ax (an EXTRAARG: luac.rs checked it's there)
        let extra = || code[pc + 1].ax();
        // B and C as operands (RK: in the instructions that have them)
        let rk_bc = || (operand(b, "kb"), operand(cc, "kc"));
        writeln!(c, "  /* {pc}: {i:?} */").unwrap();
        let s = match i.op() {
            Op::Move => format!("setobjs2s(L, {}, {});", r(a), r(b)),
            Op::LoadK => set(&r(a), i.bx() as usize),
            Op::LoadKx => set(&r(a), extra() as usize),
            Op::LoadBool if cc != 0 => format!("setbvalue({}, {b});\n  goto L{skip};", r(a)),
            Op::LoadBool => format!("setbvalue({}, {b});", r(a)),
            Op::LoadNil if b < 4 => (a..=a + b).map(|x| format!("setnilvalue({});", r(x))).collect::<Vec<_>>().join(" "),
            Op::LoadNil => format!("{{ int j; for (j = 0; j <= {b}; j++) setnilvalue(base+{a}+j); }}"),
            Op::GetUpval => format!("setobj2s(L, {}, cl->upvals[{b}]->v);", r(a)),
            Op::GetTabUp => get(&format!("cl->upvals[{b}]->v"), cc, &r(a)),
            Op::GetTable => get(&r(b), cc, &r(a)),
            Op::SetTabUp => put(&format!("cl->upvals[{a}]->v"), b, cc),
            Op::SetUpval => format!("{{ UpVal *uv = cl->upvals[{b}]; setobj(L, uv->v, {}); luaC_upvalbarrier(L, uv); }}", r(a)),
            Op::SetTable => put(&r(a), b, cc),
            Op::NewTable => {
                let resize = if b != 0 || cc != 0 { format!(" luaH_resize(L, t, {}, {});", fb2int(b), fb2int(cc)) } else { String::new() };
                format!("{{ Table *t = luaH_new(L); sethvalue(L, {}, t);{resize} checkGC(L, base+{}); }}", r(a), a + 1)
            }
            Op::SelfOp => {
                let (_, (dc, rc)) = rk_bc();
                // its key a string: a constant's looked for as luaH_getstr would
                let (find, key, declare) = match rk(cc) {
                    Rk::Constant(k) => match &f.constants[k as usize] {
                        Constant::String(s) => {
                            let n = strings.index[s];
                            let find = if s.len() <= MAX_SHORT { "luaH_getshortstr" } else { "luaH_getstr" };
                            (find, format!("strs[{n}]"), format!("TValue kc; setsvalue2s(L, &kc, strs[{n}]); "))
                        }
                        _ => ("luaH_getstr", "tsvalue(&kc)".to_string(), dc.clone()),
                    },
                    Rk::Register(x) => ("luaH_getstr", format!("tsvalue(base+{x})"), String::new()),
                };
                format!(
                    "{{ const TValue *aux; StkId ra = {}; StkId rb = {};\n  \
                     setobjs2s(L, ra + 1, rb);\n  \
                     if (luaV_fastget(L, rb, {key}, aux, {find})) {{ setobj2s(L, ra, aux); }}\n  \
                     else {{ {declare}Protect(luaV_finishget(L, rb, {rc}, ra, aux)); }} }}",
                    r(a),
                    r(b)
                )
            }
            Op::Add | Op::Sub | Op::Mul => {
                let ((db, rb), (dc, rc)) = rk_bc();
                let (op, num, tm) = match i.op() {
                    Op::Add => ("+", "luai_numadd", "TM_ADD"),
                    Op::Sub => ("-", "luai_numsub", "TM_SUB"),
                    _ => ("*", "luai_nummul", "TM_MUL"),
                };
                format!(
                    "{{ {db}{dc}StkId ra = {}; TValue *rb = {rb}; TValue *rc = {rc}; lua_Number nb; lua_Number nc;\n  \
                     if (ttisinteger(rb) && ttisinteger(rc)) {{ setivalue(ra, intop({op}, ivalue(rb), ivalue(rc))); }}\n  \
                     else if (tonumber(rb, &nb) && tonumber(rc, &nc)) {{ setfltvalue(ra, {num}(L, nb, nc)); }}\n  \
                     else {{ Protect(luaT_trybinTM(L, rb, rc, ra, {tm})); }} }}",
                    r(a)
                )
            }
            Op::Div | Op::Pow => {
                let ((db, rb), (dc, rc)) = rk_bc();
                let (num, tm) = if i.op() == Op::Div { ("luai_numdiv", "TM_DIV") } else { ("luai_numpow", "TM_POW") };
                format!(
                    "{{ {db}{dc}StkId ra = {}; TValue *rb = {rb}; TValue *rc = {rc}; lua_Number nb; lua_Number nc;\n  \
                     if (tonumber(rb, &nb) && tonumber(rc, &nc)) {{ setfltvalue(ra, {num}(L, nb, nc)); }}\n  \
                     else {{ Protect(luaT_trybinTM(L, rb, rc, ra, {tm})); }} }}",
                    r(a)
                )
            }
            Op::Mod => {
                let ((db, rb), (dc, rc)) = rk_bc();
                format!(
                "{{ {db}{dc}StkId ra = {}; TValue *rb = {rb}; TValue *rc = {rc}; lua_Number nb; lua_Number nc;\n  \
                 if (ttisinteger(rb) && ttisinteger(rc)) {{ setivalue(ra, luaV_mod(L, ivalue(rb), ivalue(rc))); }}\n  \
                 else if (tonumber(rb, &nb) && tonumber(rc, &nc)) {{ lua_Number m; luai_nummod(L, nb, nc, m); setfltvalue(ra, m); }}\n  \
                 else {{ Protect(luaT_trybinTM(L, rb, rc, ra, TM_MOD)); }} }}",
                    r(a)
                )
            }
            Op::IDiv => {
                let ((db, rb), (dc, rc)) = rk_bc();
                format!(
                "{{ {db}{dc}StkId ra = {}; TValue *rb = {rb}; TValue *rc = {rc}; lua_Number nb; lua_Number nc;\n  \
                 if (ttisinteger(rb) && ttisinteger(rc)) {{ setivalue(ra, luaV_div(L, ivalue(rb), ivalue(rc))); }}\n  \
                 else if (tonumber(rb, &nb) && tonumber(rc, &nc)) {{ setfltvalue(ra, luai_numidiv(L, nb, nc)); }}\n  \
                 else {{ Protect(luaT_trybinTM(L, rb, rc, ra, TM_IDIV)); }} }}",
                    r(a)
                )
            }
            Op::BAnd | Op::BOr | Op::BXor | Op::Shl | Op::Shr => {
                let ((db, rb), (dc, rc)) = rk_bc();
                let (value, tm) = match i.op() {
                    Op::BAnd => ("intop(&, ib, ic)", "TM_BAND"),
                    Op::BOr => ("intop(|, ib, ic)", "TM_BOR"),
                    Op::BXor => ("intop(^, ib, ic)", "TM_BXOR"),
                    Op::Shl => ("luaV_shiftl(ib, ic)", "TM_SHL"),
                    _ => ("luaV_shiftl(ib, -ic)", "TM_SHR"),
                };
                format!(
                    "{{ {db}{dc}StkId ra = {}; TValue *rb = {rb}; TValue *rc = {rc}; lua_Integer ib; lua_Integer ic;\n  \
                     if (tointeger(rb, &ib) && tointeger(rc, &ic)) {{ setivalue(ra, {value}); }}\n  \
                     else {{ Protect(luaT_trybinTM(L, rb, rc, ra, {tm})); }} }}",
                    r(a)
                )
            }
            Op::Unm => format!(
                "{{ StkId ra = {}; TValue *rb = {}; lua_Number nb;\n  \
                 if (ttisinteger(rb)) {{ setivalue(ra, intop(-, 0, ivalue(rb))); }}\n  \
                 else if (tonumber(rb, &nb)) {{ setfltvalue(ra, luai_numunm(L, nb)); }}\n  \
                 else {{ Protect(luaT_trybinTM(L, rb, rb, ra, TM_UNM)); }} }}",
                r(a),
                r(b)
            ),
            Op::BNot => format!(
                "{{ StkId ra = {}; TValue *rb = {}; lua_Integer ib;\n  \
                 if (tointeger(rb, &ib)) {{ setivalue(ra, intop(^, ~l_castS2U(0), ib)); }}\n  \
                 else {{ Protect(luaT_trybinTM(L, rb, rb, ra, TM_BNOT)); }} }}",
                r(a),
                r(b)
            ),
            Op::Not => format!("{{ int res = l_isfalse({}); setbvalue({}, res); }}", r(b), r(a)),
            Op::Len => format!("Protect(luaV_objlen(L, {}, {}));", r(a), r(b)),
            Op::Concat => format!(
                "{{ StkId ra; StkId rb;\n  \
                 L->top = base + {} + 1;\n  \
                 Protect(luaV_concat(L, {}));\n  \
                 ra = {}; rb = {};\n  \
                 setobjs2s(L, ra, rb);\n  \
                 checkGC(L, (ra >= rb ? ra + 1 : rb));\n  \
                 L->top = ci->top; }}",
                cc,
                cc - b + 1,
                r(a),
                r(b)
            ),
            Op::Jmp if a != 0 => format!("luaF_close(L, ci->u.l.base + {});\n  goto L{};", a - 1, jump(pc)),
            Op::Jmp => format!("goto L{};", jump(pc)),
            Op::Eq | Op::Lt | Op::Le => {
                let ((db, rb), (dc, rc)) = rk_bc();
                let compare = match i.op() {
                    Op::Eq => "luaV_equalobj",
                    Op::Lt => "luaV_lessthan",
                    _ => "luaV_lessequal",
                };
                format!("{{ {db}{dc}int res; Protect(res = {compare}(L, {rb}, {rc})); if (res != {a}) goto L{skip}; }}")
            }
            Op::Test => format!("if ({}l_isfalse({})) goto L{skip};", if cc != 0 { "" } else { "!" }, r(a)),
            Op::TestSet => format!(
                "{{ TValue *rb = {}; if ({}l_isfalse(rb)) goto L{skip}; setobjs2s(L, {}, rb); }}",
                r(b),
                if cc != 0 { "" } else { "!" },
                r(a)
            ),
            Op::Call | Op::TailCall => {
                // each call a C call (luaD_call), a tail call too: what it returns, the RETURN after it returns
                let results = if i.op() == Op::Call { cc as i32 - 1 } else { -1 };
                let top = if b != 0 { format!(" L->top = ra+{b};") } else { String::new() };
                let adjust = if results >= 0 { " L->top = ci->top;" } else { "" };
                format!("{{ StkId ra = {};{top} luaD_call(L, ra, {results});{adjust} base = ci->u.l.base; }}", r(a))
            }
            Op::Return => {
                let close = if f.functions.is_empty() { "" } else { " luaF_close(L, base);" };
                let n = if b != 0 { format!("{}", b - 1) } else { "cast_int(L->top - ra)".into() };
                format!("{{ StkId ra = {};{close} luaD_poscall(L, ci, ra, {n}); return; }}", r(a))
            }
            Op::ForLoop => format!(
                "{{ StkId ra = {};\n  \
                 if (ttisinteger(ra)) {{\n    \
                 lua_Integer step = ivalue(ra + 2);\n    \
                 lua_Integer idx = intop(+, ivalue(ra), step);\n    \
                 lua_Integer limit = ivalue(ra + 1);\n    \
                 if ((0 < step) ? (idx <= limit) : (limit <= idx)) {{ chgivalue(ra, idx); setivalue(ra + 3, idx); goto L{t}; }}\n  \
                 }}\n  \
                 else {{\n    \
                 lua_Number step = fltvalue(ra + 2);\n    \
                 lua_Number idx = luai_numadd(L, fltvalue(ra), step);\n    \
                 lua_Number limit = fltvalue(ra + 1);\n    \
                 if (luai_numlt(0, step) ? luai_numle(idx, limit) : luai_numle(limit, idx)) {{ chgfltvalue(ra, idx); setfltvalue(ra + 3, idx); goto L{t}; }}\n  \
                 }} }}",
                r(a),
                t = jump(pc)
            ),
            Op::ForPrep => format!("luaV_forprep(L, {});\n  goto L{};", r(a), jump(pc)),
            Op::TForCall => format!(
                "{{ StkId ra = {}; StkId cb = ra + 3;\n  \
                 setobjs2s(L, cb+2, ra+2); setobjs2s(L, cb+1, ra+1); setobjs2s(L, cb, ra);\n  \
                 L->top = cb + 3;\n  \
                 Protect(luaD_call(L, cb, {cc}));\n  \
                 L->top = ci->top; }}",
                r(a)
            ),
            Op::TForLoop => format!("{{ StkId ra = {}; if (!ttisnil(ra + 1)) {{ setobjs2s(L, ra, ra + 1); goto L{}; }} }}", r(a), jump(pc)),
            Op::SetList => format!("luaV_setlist(L, ci, {}, {b}, {});", r(a), if cc != 0 { cc } else { extra() }),
            Op::Closure => format!("luaV_closure(L, cl, {}, base, {});\n  checkGC(L, base+{});", i.bx(), r(a), a + 1),
            Op::VarArg => format!("luaV_vararg(L, ci, {a}, {b});\n  base = ci->u.l.base;"),
            Op::ExtraArg => String::new(),
        };
        if !s.is_empty() {
            writeln!(c, "  {s}").unwrap();
        }
    }
    writeln!(
        out,
        "\n/* lines {}-{} */\nstatic void f{me} (lua_State *L, CallInfo *ci) {{\n  \
         LClosure *cl = clLvalue(ci->func);\n  StkId base = ci->u.l.base;\n  (void)cl;\n{c}}}",
        f.line_defined,
        f.last_line_defined
    )
    .unwrap();
    for g in &f.functions {
        function(g, strings, n, out);
    }
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::path::Path;
    use std::process::Command;

    /// Lua programs of ours, each instruction's every way in them (constant folding kept out by locals).
    const PROGRAMS: &[&str] = &[
        // arithmetic
        r#"local i7, i3, f75, f2, n0, f0, big, small = 7, 3, 7.5, 2, 0, 0.0, math.maxinteger, math.mininteger
print(i7 + i3, i7 - i3, i7 * i3, i7 / i3, i7 // i3, i7 % i3, i7 ^ i3)
print(-i7 // i3, -i7 % i3, i7 // -i3, i7 % -i3, f75 % f2, -f75 % f2, i7 % -2.5)
print(i7 / n0, -i7 / n0, i3 // f0, -i3 % math.huge, i3 % -math.huge, f0 / f0 ~= f0 / f0)
print(big + 1 == small, small - 1 == big, big * 2, big // -1, small // -1, small % -1)
print(i7 & i3, i7 | i3, i7 ~ i3, ~i7, 1 << 62, i3 << 62, i3 << 63, i3 << 64, -i3 >> 1, i3 >> -1, i3 << -1)
local s10, s35, hex = "10", "3.5", "0x10"
print(s10 + 1, s35 * 2, hex + 0, s10 // 3, s10 % 3, -s10, s10 .. i3, f75 .. "", -f0)
print(math.tointeger(f2 + 1.0), f2 | 1, ~f2, f2 ^ 2, i7 // 3.0, -(-i3), f75 // 0.5)
print(pcall(function() return i7 // n0 end))
print(pcall(function() return i7 % n0 end))
print(pcall(function() return {} + i7 end))
print(pcall(function() return f75 | 1 end))
print(pcall(function() return "a" < i7 end))"#,
        // comparisons, tests and logic
        r#"local a, b, s, t, f = 1, 1.0, "a", "b", 2.5
print(a == b, a ~= b, a < f, f <= a, s < t, t <= s, s == "a", a == "1", nil == false)
print(not a, not nil, a and b, nil and a, false or s, nil or false, a > f, a >= b)
local big = math.maxinteger
print(big < 2^63, big + 0.0 == 2^63, big == 2^63, math.mininteger == -2^63, a < 1.5, 2^53 == 2^53 + a)
for _, v in ipairs({0, -1, 1.5, "x", true, false}) do
  if v then print("t", v) else print("f", v) end
  print(v == 0, v ~= 0, (v and 1) or 2)
end
local x, y = 3, 4
local m = x < y and x or y
local le = x <= y
print(m, le, x <= y and "le" or "gt", x > y and "gt" or "le", not (x > y))"#,
        // tables
        r#"local t = {10, 20, 30, n = 3, [5] = 50, ["k"] = "v"}
print(#t, t[1], t[3], t.n, t[5], t.k, t[4], t.missing)
t[4] = 40 t.n = nil
print(#t, t[4], t.n)
local big = {}
for i = 1, 100 do big[i] = i * i end
print(#big, big[100], big[50])
local list = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60}
print(#list, list[51], list[60])
local function three() return 1, 2, 3 end
local packed, packed2, packed3 = {three()}, {three(), three()}, {(three())}
print(#packed, #packed2, #packed3, packed2[4])
local nested = {a = {b = {c = "deep"}}}
print(nested.a.b.c)
nested.a.b.c = "changed"
print(nested["a"]["b"]["c"])
local keys = {}
for k in pairs({x = 1, y = 2, z = 3}) do keys[#keys + 1] = k end
table.sort(keys)
print(table.concat(keys, ","))
local sum = 0
for i, v in ipairs({5, 6, 7, nil, 9}) do sum = sum + i * v end
print(sum)
local tk = {}
tk[1.0] = "one" tk[2^53] = "big" tk[-0.0] = "zero"
print(tk[1], tk[2^53], tk[0], math.type(next({[3.0] = 1})))
print(select('#', table.unpack({1, nil, 3}, 1, 3)), table.unpack({1, 2, 3}))
local a1, a2, a3, a4, a5, a6, a7
print(a1, a4, a7)
print(pcall(function() local n = nil return n.x end))
print(pcall(function() local n = nil n.x = 1 end))
print(pcall(function() local u = {} u[nil] = 1 end))
print(pcall(function() local u = {} u[0/0] = 1 end))"#,
        // closures and upvalues
        r#"local function counter()
  local n = 0
  return function() n = n + 1 return n end, function() return n end
end
local inc, get = counter()
inc() inc()
print(get(), inc(), get())
local fs = {}
for i = 1, 3 do fs[i] = function() return i end end
print(fs[1](), fs[2](), fs[3]())
local gs = {}
local j = 0
while j < 3 do j = j + 1 local k = j * 10 gs[j] = function() k = k + 1 return k end end
print(gs[1](), gs[1](), gs[2](), gs[3]())
local function outer()
  local x = 1
  local function middle()
    local function inner() x = x + 1 return x end
    return inner
  end
  return middle(), function() return x end
end
local inner, getx = outer()
inner() inner()
print(getx())
local hs = {}
for i = 1, 3 do
  local v = i
  repeat
    local w = v * 2
    hs[#hs + 1] = function() return w end
    if v > 1 then break end
    v = v + 10
  until v > 100
end
print(hs[1](), hs[2](), hs[3](), #hs)
local same = {}
for i = 1, 2 do same[i] = function() return 42 end end
print(same[1] == same[2], same[1](), same[2]())
local a = 1
local function seta(v) a = v end
seta(5) print(a)
do
  local esc
  for i = 1, 5 do
    local cap = i
    esc = function() return cap end
    if i == 3 then goto done end
  end
  ::done::
  print(esc())
end"#,
        // calls and varargs
        r#"local function va(...)
  local a, b = ...
  local t = {...}
  local n = select('#', ...)
  return n, a, b, #t, ...
end
print(va())
print(va(1))
print(va(1, nil, 3))
print((va(1, 2)))
local function pass(...) return ... end
print(pass(1, 2, 3), pass(4, 5))
local function fixed(a, b, c) return c, b, a end
print(fixed(1, 2), fixed(1, 2, 3, 4))
local function tail(n, acc) if n == 0 then return acc end return tail(n - 1, acc + n) end
print(tail(100, 0))
local function rec(n) if n == 0 then return 0 end return 1 + rec(n - 1) end
print(rec(150))
local obj = {v = 5}
function obj:get(d) return self.v + (d or 0) end
function obj.set(self, v) self.v = v end
obj:set(7)
print(obj:get(), obj:get(3), obj.get(obj, 1))
print(select(2, "a", "b", "c"), select(-1, "a", "b", "c"))
print(table.pack(pass()).n, table.pack(pass(nil, nil)).n)
local function multi() return 1, 2 end
local x, y, z = multi()
print(x, y, z)
local p, q = (multi())
print(p, q)
print(string.format("%d %s %5.2f %x", 42, "s", 3.14159, 255), ...)
print(select('#', ...))"#,
        // strings
        r#"local s = "Hello"
local w = "World"
print(s .. ", " .. w .. "!", #s, s:upper(), s:lower(), s:rep(3, "-"), s:sub(2, 4), s:sub(-3))
print(("x"):rep(0), s:byte(1, -1))
print(string.char(72, 105), s:find("l"), s:find("l", 4), s:find("xyz"), s:match("(H)(e)"))
print(("a,b,,c"):gsub(",", ";"), ("hello world"):gsub("o", {o = "0"}), ("abc"):gsub("%w", function(c) return c:upper() .. "." end))
local parts = {}
for word in ("one two  three"):gmatch("%a+") do parts[#parts + 1] = word end
print(table.concat(parts, "|"), #parts)
print(string.format("%q", 'a "quoted"\n string'), string.format("%g %g %g", 1e20, 0.1, 100))
print(tostring(nil), tostring(true), tostring(12), tostring(1.25), tostring(-0.0), tonumber("  0x1p4  "), tonumber("1e2"), tonumber("z", 36), tonumber("12abc"))
local one, two63, huge = 1, 2^63, -1e300
print(one .. "", one + 0.0 .. "", two63 .. "", math.pi .. "", huge * 1e10 .. "")
local long = "this is a long string constant that is longer than forty characters for sure"
print(#long, long:sub(1, 4))
local acc = ""
for i = 1, 10 do acc = acc .. i .. "," end
print(acc, ("%d"):format(3))
print(utf8.char(72, 228, 8364, 128512), utf8.len("häll€"), #utf8.char(128512))
for p, c in utf8.codes("hé") do print(p, c) end
print(pcall(string.rep))
print(pcall(("x").rep, "x", "y"))"#,
        // metatables
        r#"local V = {}
V.__index = V
V.__add = function(a, b) return setmetatable({x = a.x + b.x}, V) end
V.__eq = function(a, b) return a.x == b.x end
V.__lt = function(a, b) return a.x < b.x end
V.__le = function(a, b) return a.x <= b.x end
V.__concat = function(a, b) return "V" .. (type(a) == "table" and a.x or a) .. (type(b) == "table" and b.x or b) end
V.__len = function(a) return a.x * 10 end
V.__call = function(self, y) return self.x + y end
V.__unm = function(a) return setmetatable({x = -a.x}, V) end
V.__tostring = function(a) return "V(" .. a.x .. ")" end
V.__newindex = function(t, k, v) rawset(t, k, v * 2) end
function V.new(x) return setmetatable({x = x}, V) end
function V:double() return V.new(self.x * 2) end
local a, b, three = V.new(1), V.new(2), 3
print((a + b).x, a == b, a == V.new(1), a < b, b <= a, a .. b, a .. "s", three .. b, #a, a(5), (-b).x, tostring(a))
a.y = 4 print(rawget(a, "y"), a:double().x)
local fallback = setmetatable({}, {__index = function(t, k) return k .. "!" end})
print(fallback.hi, fallback[1])
local chain = setmetatable({}, {__index = setmetatable({mid = "m"}, {__index = {deep = "d"}})})
print(chain.mid, chain.deep, chain.none)
local count = 0
local proxy = setmetatable({}, {__newindex = function(t, k, v) count = count + 1 rawset(t, k, v) end})
proxy.a = 1 proxy.a = 2 proxy.b = 3
print(count, proxy.a)
local arith = setmetatable({}, {__sub = function() return "sub" end, __mul = function() return "mul" end,
  __div = function() return "div" end, __mod = function() return "mod" end, __pow = function() return "pow" end,
  __idiv = function() return "idiv" end, __band = function() return "band" end, __shl = function() return "shl" end,
  __bnot = function() return "bnot" end})
local one = 1
print(arith - one, 2 * arith, arith / one, arith % one, arith ^ one, arith // one, arith & one, one << arith, ~arith)"#,
        // loops and jumps
        r#"local out = {}
local one, two, max = 1, 2, math.maxinteger
for i = 10, one, -3 do out[#out + 1] = i end
for i = one, two, 0.5 do out[#out + 1] = i end
for i = 1.0, 3 do out[#out + 1] = i end
for i = "1", two do out[#out + 1] = i end
for i = one, 0 do out[#out + 1] = "never" end
for i = max - 3, max - 1 do out[#out + 1] = i - max end
for i = one, 3.5 do out[#out + 1] = i end
for i = 3, 1.5, -one do out[#out + 1] = i end
print(table.concat(out, " "))
print(pcall(function() for i = 1, "x" do end end))
print(pcall(function() for i = 1, 2, {} do end end))
local n = 0
while true do n = n + 1 if n > 5 then break end end
repeat n = n - 1 until n < 3
print(n)
local function iter(t, i) i = i + 1 if t[i] then return i, t[i] end end
for i, v in iter, {"a", "b"}, 0 do print(i, v) end
local function range(n) local i = 0 return function() i = i + 1 if i <= n then return i end end end
local s = 0 for i in range(4) do s = s + i end print(s)
for i = 1, 3 do
  for j = 1, 3 do
    if j == 2 then goto continue end
    if i == 3 then goto out end
    seen = (seen or "") .. i .. j
    ::continue::
  end
end
::out::
print(seen)
local t = {}
for i = 1, 30 do t[i] = i % 7 end
table.sort(t)
print(table.concat(t, ","))
table.sort(t, function(a, b) return a > b end)
print(t[1], t[30])
table.insert(t, 1, 99) table.insert(t, 100) print(t[1], t[#t], table.remove(t), table.remove(t, 1), #t)
local i = 0
repeat local j = i i = i + 1 until j >= 3
print(i)"#,
        // errors
        r#"print(pcall(error, "msg"))
print(pcall(error, {code = 1}) == false)
local ok, e = pcall(error, setmetatable({}, {__tostring = function() return "custom" end}))
print(ok, tostring(e))
local function lvl() error("lvl2", 2) end
print(pcall(lvl))
print(pcall(function() error() end))
print(select('#', pcall(function() return 1, 2, 3 end)))
local function thrower(n) if n == 0 then error("bottom") end return thrower(n - 1) end
print(pcall(thrower, 10))
print(xpcall(function() error("x") end, function(m) return "handled: " .. m end))
print(pcall(function() local t = setmetatable({}, {__index = function() error("in index") end}) return t.x end))
print(pcall(function() return nil .. "x" end))
print(pcall(function() return #nil end))
print(pcall(function() return -{} end))
print(pcall(function() local f = 5 f() end))
print(pcall(function() undefinedfunction() end))
print(pcall(next, {}, "nokey"))
error("at the end")"#,
        // constants of each kind: in operands, as keys, long and short, odd bytes
        r#"local t = {}
t[true] = "yes" t[false] = "no" t[1.5] = "f" t[-0.0] = "z" t[2^53] = "b"
t[0x7fffffffffffffff] = "max" t[0x8000000000000000] = "min"
local long = "a key that is longer than forty characters, so a long string"
t[long] = "long"
local obj = {}
function obj:this_is_a_method_name_longer_than_forty_characters(x) return x * 2 end
print(t[true], t[false], t[1.5], t[0], t[2^53], t[0x7fffffffffffffff], t[math.mininteger], t[long],
  t["a key that is longer than forty characters, so a long string"], obj:this_is_a_method_name_longer_than_forty_characters(3))
local x
print(x == nil, x ~= nil, nil == x, x == false, x == 1.5, x ~= "s", 0x8000000000000000, -0.0, 1e308 * 10, 2^-1074)
print(t.missing == nil, t[3] == nil, t[1.5] == "f", t[1.5] < "g", 2 < t[2^53 + 0.0] and 1)
t.flag = true t.off = false t.n = 1.25 t[7] = nil t[8] = 8 t[-1] = "neg"
print(t.flag, t.off, t.n, t[7], t[8], t[-1], #t)
local s = "constant ?? trigraph ??= and \0 nul and \"quotes\" and \\ back"
print(#s, s:byte(20, 31))
local f = 0.1
print(f + 0.2, 1 / (f * 30), 100 // (f * 70), f * 30 == 3, 3 == f * 30)"#,
        // the collector
        r#"local keep = {}
for i = 1, 2000 do
  local t = {i, tostring(i), function() return i end}
  if i % 100 == 0 then keep[#keep + 1] = t end
end
collectgarbage()
collectgarbage("step")
local s = 0
for _, t in ipairs(keep) do s = s + t[1] + #t[2] + t[3]() end
print(#keep, s)
local weak = setmetatable({}, {__mode = "k"})
weak[{}] = 1
collectgarbage()
print(next(weak))
local strs = {}
for i = 1, 500 do strs[i] = ("x"):rep(i % 50) .. i end
collectgarbage()
print(#strs, strs[500], collectgarbage("isrunning"))"#,
        // the C library's functions that are Lua's own (n64/lua/laotlib.c)
        r#"for i = -3, 3 do
  local x = i * 0.7 + 0.1
  print(math.sin(x), math.cos(x), math.tan(x), math.exp(x), math.atan(x), math.atan(x, i), math.atan(-1, x))
  print(math.asin(x / 3), math.acos(x / 3), math.sqrt(x * x), math.fmod(x, 0.3), math.floor(x), math.ceil(x), x ^ 3)
  print(2 ^ x, 10.0 ^ i, math.log(x * x), math.log(8, 2), math.log(1000, 10), math.log(x + 5, 3), math.modf(x))
end
print(math.sin(1e6), math.cos(1e15), math.tan(-3e300), math.sin(math.pi), math.cos(math.huge) ~= math.cos(math.huge))
print(7 ^ 13, 2 ^ 0.5, 2 ^ 1023, 2 ^ 1024, (-8) ^ 3, (-8) ^ (1 / 3) ~= (-8) ^ (1 / 3), 0 ^ -1, 1.5 ^ -20)
print(0.1, 1 / 3, 100 / 3, 1e15, 1e14, 123456789012345.0, 1e100, 5e-300, 2 ^ 53, 2 ^ 63, -1e15 / 7, 1e15 / 7, 3.0)
print(("%5.1f|%-8.3f|%+.2e|%g|%G|%#x|%08.3f|%.0f|%.0f|%.14g|%.17g"):format(2.25, 1.0005, 12345.678, 1e-5, 1e-10, 255, -3.14159, 0.5, 1.5, 0.1, 0.1))
print(("%d|%5d|%-5d|%05d|%+d|%x|%X|%o|%c|%s|%10s|%-10s|%.2s|%i|%u"):format(3, 42, 42, 42, 42, 3735928559, 48879, 8, 65, "s", "right", "left", "cut", -7, 7))
print(("%.3f %.20f %f"):format(2 / 3, 0.1, 1e15), ("%5.1f"):format(-0.04), ("%.99f"):format(1 / 3))
print(tonumber("0x.8p3"), tonumber("1e-3"), tonumber(".5"), tonumber("5."), tonumber("1e400"), tonumber("123456789012345678901"), tonumber("-1.5E+2"), tonumber("1e"), tonumber("0x"), tonumber(""), tonumber("nan"), tonumber("7fff", 16))
local within = true
for i = 1, 200 do
  local a, b, c = math.random(), math.random(6), math.random(-5, 5)
  within = within and a >= 0 and a < 1 and b >= 1 and b <= 6 and c >= -5 and c <= 5
end
math.randomseed(42)
local first = math.random(1000000)
math.randomseed(42)
print(within, first == math.random(1000000))"#,
    ];

    /// Those, and a table of more than 511 SETLIST's (an EXTRAARG's), its NEWTABLE's sizes past a byte.
    fn programs() -> Vec<String> {
        let mut all: Vec<String> = PROGRAMS.iter().map(|s| s.to_string()).collect();
        all.push(format!("local t = {{{}}}\nprint(#t, t[1], t[26000])", "1,".repeat(26000)));
        all
    }

    /// What Lua (the app's, mlua's 5.3) prints running `source`, and its error if it ends in one.
    fn lua(source: &str) -> String {
        let lua = mlua::Lua::new();
        let run: mlua::Function = lua
            .load(
                r#"local out = {}
print = function(...)
  local t = {}
  for i = 1, select('#', ...) do t[i] = tostring((select(i, ...))) end
  out[#out + 1] = table.concat(t, "\t") .. "\n"
end
return function(f)
  local ok, e = pcall(f)
  if not ok then out[#out + 1] = "error: " .. tostring(e) .. "\n" end
  return table.concat(out)
end"#,
            )
            .eval()
            .unwrap();
        let f = lua.load(source).set_name("=test").into_function().unwrap();
        run.call(f).unwrap()
    }

    /// `programs` made C for `target`, in `dir`: program i's aot_i.c, its entry aot_i.
    fn c_files(programs: &[String], dir: &Path, target: Target) -> Vec<std::path::PathBuf> {
        let c = |(i, source): (usize, &String)| {
            let bytecode = mlua::Lua::new().load(source.as_str()).set_name("=test").into_function().unwrap().dump(false);
            let file = dir.join(format!("aot_{i}.c"));
            std::fs::write(&file, script(&luac::read(&bytecode).unwrap(), "=test", &format!("aot_{i}"), target)).unwrap();
            file
        };
        programs.iter().enumerate().map(c).collect()
    }

    /// What `programs` compiled here print, each run by the console's Lua (n64/lua) built for this machine.
    fn compiled(programs: &[String]) -> Vec<String> {
        let dir = std::env::temp_dir().join(format!("lua_c-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let native = Target { big_endian: cfg!(target_endian = "big"), size_t: std::mem::size_of::<usize>() };
        let mut main = String::from("#include <stdio.h>\n#include \"lua.h\"\n#include \"lauxlib.h\"\n#include \"lualib.h\"\n");
        let files = c_files(programs, &dir, native);
        for i in 0..programs.len() {
            main += &format!("int aot_{i} (lua_State *L);\n");
        }
        main += "static int (*const scripts[])(lua_State *L) = {";
        main += &(0..programs.len()).map(|i| format!("aot_{i}")).collect::<Vec<_>>().join(", ");
        main += &format!(
            "}};\nint main (void) {{\n  int i;\n  for (i = 0; i < {}; i++) {{\n    lua_State *L = luaL_newstate();\n    \
             luaL_requiref(L, \"_G\", luaopen_base, 1);\n    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);\n    \
             luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);\n    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);\n    \
             luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);\n    lua_settop(L, 0);\n    printf(\"== %d\\n\", i);\n    \
             if (scripts[i](L) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK)\n      printf(\"error: %s\\n\", luaL_tolstring(L, -1, NULL));\n    \
             fflush(stdout);\n    lua_close(L);\n  }}\n  return 0;\n}}\n",
            programs.len()
        );
        std::fs::write(dir.join("main.c"), main).unwrap();
        let runtime = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../n64/lua");
        let mut cc = Command::new("cc");
        cc.args(["-std=gnu99", "-O1", "-w", "-I"]).arg(&runtime);
        for entry in std::fs::read_dir(&runtime).unwrap() {
            let path = entry.unwrap().path();
            if path.extension().is_some_and(|e| e == "c") {
                cc.arg(path);
            }
        }
        let program = dir.join("aot");
        let built = cc.args(&files).arg(dir.join("main.c")).args(["-lm", "-o"]).arg(&program).output().unwrap();
        assert!(built.status.success(), "{}", String::from_utf8_lossy(&built.stderr));
        // a minute at most (one looping for ever fails the test rather than hang it)
        let mut child = Command::new(&program).stdout(std::process::Stdio::piped()).spawn().unwrap();
        let start = std::time::Instant::now();
        while child.try_wait().unwrap().is_none() {
            if start.elapsed().as_secs() > 60 {
                child.kill().unwrap();
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(50));
        }
        let ran = child.wait_with_output().unwrap();
        assert!(ran.status.success(), "the compiled programs didn't end: {}", String::from_utf8_lossy(&ran.stdout));
        let _ = std::fs::remove_dir_all(&dir);
        let out = String::from_utf8_lossy(&ran.stdout).into_owned();
        out.split("== ").skip(1).map(|s| s.split_once('\n').unwrap().1.to_string()).collect()
    }

    /// `out` without what compiled code can't tell an error: where it was (its line), and the variable it was in.
    fn without_wheres(out: &str) -> String {
        let mut s = out.to_string();
        while let Some(at) = s.find("test:") {
            let rest = &s[at + 5..];
            let digits = rest.trim_start_matches('-').trim_start_matches(|c: char| c.is_ascii_digit());
            let end = at + 5 + (rest.len() - digits.len());
            assert!(digits.starts_with(": "), "{s}");
            s.replace_range(at..end + 2, "");
        }
        for kind in ["global", "local", "field", "upvalue", "constant", "method"] {
            while let Some(at) = s.find(&format!(" ({kind} '")) {
                let end = at + s[at..].find("')").unwrap() + 2;
                s.replace_range(at..end, "");
            }
        }
        s
    }

    /// The console's own test of its Lua (N64_AUTOPLAY_DO=lua, n64/src/autoplay.c), into LUA_TEST_OUT: the programs made
    /// C for it, one that never stops calling itself too (stock Lua's calls go deeper), and lua_test.c, which has
    /// them and what each prints compiled here.
    #[test]
    #[ignore]
    fn programs_for_the_console() {
        let dir = std::path::PathBuf::from(std::env::var("LUA_TEST_OUT").expect("LUA_TEST_OUT: where to"));
        std::fs::create_dir_all(&dir).unwrap();
        // (its FPU's smallest number for their denormal, which is zero to it: n64/src/fpu.c)
        let mut programs: Vec<String> = programs().iter().map(|s| s.replace("2^-1074", "2^-1022")).collect();
        programs.push("local function f() return 1 + f() end\nprint(pcall(f))\nprint(pcall(f))".into());
        c_files(&programs, &dir, CONSOLE);
        let out = compiled(&programs);
        let mut c = String::from("/* made by the app's test programs_for_the_console (netplay/app/src/convert/lua_c.rs) */\n#include \"lua_test.h\"\n");
        for i in 0..programs.len() {
            c += &format!("int aot_{i}(struct lua_State *L);\n");
        }
        c += "const struct LuaTest gN64LuaTests[] = {\n";
        for (i, out) in out.iter().enumerate() {
            c += &format!("    {{ aot_{i}, {} }},\n", c_string(out.as_bytes()));
        }
        c += &format!("}};\nconst int gN64LuaTestCount = {};\n", programs.len());
        std::fs::write(dir.join("lua_test.c"), c).unwrap();
    }

    /// Flood's scripts (FLOOD its folder) compiled for the console (MIPS_GCC the app's GCC, mips-elf-gcc): each one's
    /// C compiled, and how big its code and data are, all and the biggest.
    #[test]
    #[ignore]
    fn floods_scripts_compiled() {
        let folder = std::env::var("FLOOD").expect("FLOOD: Flood Expanded's folder");
        let gcc = std::env::var("MIPS_GCC").expect("MIPS_GCC: the app's GCC (mips-elf-gcc)");
        let dir = std::env::temp_dir().join(format!("lua_c-flood-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let runtime = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../n64/lua");
        fn walk(dir: &Path, files: &mut Vec<std::path::PathBuf>) {
            for e in std::fs::read_dir(dir).unwrap() {
                let p = e.unwrap().path();
                if p.is_dir() {
                    walk(&p, files);
                } else if p.extension().is_some_and(|e| e == "lua" || e == "luac") {
                    files.push(p);
                }
            }
        }
        let mut files = vec![];
        walk(Path::new(&folder), &mut files);
        files.sort();
        // an object's allocated sections' sizes: code, then data (its ELF32's section headers)
        fn sizes(elf: &[u8]) -> (usize, usize) {
            let be32 = |at: usize| u32::from_be_bytes(elf[at..at + 4].try_into().unwrap()) as usize;
            let be16 = |at: usize| u16::from_be_bytes(elf[at..at + 2].try_into().unwrap()) as usize;
            let (at, size, n) = (be32(0x20), be16(0x2E), be16(0x30));
            (0..n).map(|i| at + i * size).fold((0, 0), |(code, data), h| match be32(h + 8) {
                f if f & 6 == 6 => (code + be32(h + 0x14), data),
                f if f & 2 != 0 => (code, data + be32(h + 0x14)),
                _ => (code, data),
            })
        }
        let compile = |i: usize, path: &Path| {
            let b = std::fs::read(path).unwrap();
            let b = if path.extension().is_some_and(|e| e == "lua") {
                mlua::Lua::new().load(&b).set_name("=script").into_function().unwrap().dump(false)
            } else {
                b
            };
            let name = path.file_name().unwrap().to_string_lossy().into_owned();
            let c = script(&luac::read(&b).unwrap(), &format!("={name}"), "script", CONSOLE);
            let (source, object) = (dir.join(format!("{i}.c")), dir.join(format!("{i}.o")));
            std::fs::write(&source, &c).unwrap();
            let built = Command::new(&gcc)
                .args(["-c", "-Os", "-G", "0", "-mno-abicalls", "-fno-PIC", "-mlong-calls", "-ffixed-fp", "-mfix4300", "-ffreestanding", "-I"])
                .arg(&runtime)
                .arg(&source)
                .arg("-o")
                .arg(&object)
                .output()
                .unwrap();
            assert!(built.status.success(), "{name}: {}", String::from_utf8_lossy(&built.stderr));
            let (code, data) = sizes(&std::fs::read(&object).unwrap());
            println!("{name}: {code} bytes of code, {data} of data ({} of C)", c.len());
            (code, data, c.len(), name)
        };
        // four at a time
        let next = std::sync::atomic::AtomicUsize::new(0);
        let worker = || {
            let mut done = vec![];
            while let Some((i, path)) = Some(next.fetch_add(1, std::sync::atomic::Ordering::Relaxed)).and_then(|i| Some((i, files.get(i)?))) {
                done.push(compile(i, path));
            }
            done
        };
        let done: Vec<_> = std::thread::scope(|s| {
            let workers: Vec<_> = (0..4).map(|_| s.spawn(worker)).collect();
            workers.into_iter().flat_map(|w| w.join().unwrap()).collect()
        });
        let (mut code, mut data, mut c_bytes, mut biggest) = (0, 0, 0, (0, String::new()));
        for (c_, d, c, name) in done {
            (code, data, c_bytes) = (code + c_, data + d, c_bytes + c);
            if c_ > biggest.0 {
                biggest = (c_, name);
            }
        }
        // (LUA_KEEP: the objects kept there, to measure)
        match std::env::var("LUA_KEEP") {
            Ok(keep) => std::fs::rename(&dir, keep).unwrap(),
            Err(_) => std::fs::remove_dir_all(&dir).unwrap(),
        }
        println!("{} scripts: {code} bytes of code, {data} of data ({c_bytes} of C); the biggest {} ({})", files.len(), biggest.1, biggest.0);
    }

    /// How much of Lua's memory Flood's scripts (FLOOD its folder) take once loaded, their prototypes only (none of
    /// their functions run): built for this machine, whose pointers may be bigger than the console's.
    #[test]
    #[ignore]
    fn floods_prototypes_loaded() {
        let folder = std::env::var("FLOOD").expect("FLOOD: Flood Expanded's folder");
        let dir = std::env::temp_dir().join(format!("lua_c-protos-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let native = Target { big_endian: cfg!(target_endian = "big"), size_t: std::mem::size_of::<usize>() };
        let mut files = vec![];
        let mut stack = vec![std::path::PathBuf::from(&folder)];
        while let Some(d) = stack.pop() {
            for e in std::fs::read_dir(d).unwrap() {
                let p = e.unwrap().path();
                if p.is_dir() {
                    stack.push(p);
                } else if p.extension().is_some_and(|e| e == "lua" || e == "luac") {
                    files.push(p);
                }
            }
        }
        files.sort();
        let mut sources = vec![];
        let mut main = String::from("#include <stdio.h>\n#include \"lua.h\"\n#include \"lauxlib.h\"\n");
        for (i, path) in files.iter().enumerate() {
            let b = std::fs::read(path).unwrap();
            let b = if path.extension().is_some_and(|e| e == "lua") {
                mlua::Lua::new().load(&b).set_name("=script").into_function().unwrap().dump(false)
            } else {
                b
            };
            let file = dir.join(format!("s{i}.c"));
            std::fs::write(&file, script(&luac::read(&b).unwrap(), "=script", &format!("s{i}"), native)).unwrap();
            sources.push(file);
            main += &format!("int s{i} (lua_State *L);\n");
        }
        main += &format!(
            "int main (void) {{\n  lua_State *L = luaL_newstate();\n  int before;\n  lua_gc(L, LUA_GCCOLLECT, 0);\n  \
             before = lua_gc(L, LUA_GCCOUNT, 0) * 1024 + lua_gc(L, LUA_GCCOUNTB, 0);\n{}  lua_gc(L, LUA_GCCOLLECT, 0);\n  \
             printf(\"%d bytes\\n\", lua_gc(L, LUA_GCCOUNT, 0) * 1024 + lua_gc(L, LUA_GCCOUNTB, 0) - before);\n  return 0;\n}}\n",
            (0..files.len()).map(|i| format!("  if (s{i}(L) != LUA_OK) return 1;\n")).collect::<String>()
        );
        std::fs::write(dir.join("main.c"), main).unwrap();
        let runtime = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../n64/lua");
        let mut cc = Command::new("cc");
        cc.args(["-std=gnu99", "-O1", "-w", "-I"]).arg(&runtime);
        for entry in std::fs::read_dir(&runtime).unwrap() {
            let path = entry.unwrap().path();
            if path.extension().is_some_and(|e| e == "c") {
                cc.arg(path);
            }
        }
        let program = dir.join("protos");
        let built = cc.args(&sources).arg(dir.join("main.c")).args(["-lm", "-o"]).arg(&program).output().unwrap();
        assert!(built.status.success(), "{}", String::from_utf8_lossy(&built.stderr));
        let ran = Command::new(&program).output().unwrap();
        assert!(ran.status.success());
        let _ = std::fs::remove_dir_all(&dir);
        println!("{} scripts' prototypes loaded: {}", files.len(), String::from_utf8_lossy(&ran.stdout).trim());
    }

    #[test]
    fn compiled_does_what_lua_does() {
        let programs = programs();
        let out = compiled(&programs);
        assert_eq!(out.len(), programs.len());
        for (i, (source, got)) in programs.iter().zip(&out).enumerate() {
            let expected = lua(source);
            assert!(!expected.is_empty());
            assert_eq!(without_wheres(got), without_wheres(&expected), "program {i}");
        }
    }
}
