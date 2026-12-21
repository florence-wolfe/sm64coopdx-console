//! A mod's compiled scripts: Lua 5.3's bytecode, as coopdx's Lua dumps it on a PC (lua_dump, luac: little-endian,
//! 64-bit integers and floats, 8-byte lengths), read into its functions: each one's instructions, constants,
//! upvalues, the functions it makes and the names its debug information keeps. The file is the player's, so it's
//! taken as it comes: each instruction's registers, constants, upvalues, functions and jumps are checked in range,
//! as Lua's compiler makes them, so that what's made of them can't reach past them.

/// Its functions nested at most this deep (as Lua's compiler nests them, LUAI_MAXCCALLS).
const DEPTH: usize = 200;

#[derive(Clone, Debug, PartialEq)]
pub struct Function {
    /// Its script's name ("@" and its path), None in one made by another (its maker's).
    pub source: Option<String>,
    pub line_defined: u32,
    pub last_line_defined: u32,
    pub params: u8,
    pub vararg: bool,
    /// Its registers.
    pub stack: u8,
    pub code: Vec<Instruction>,
    pub constants: Vec<Constant>,
    pub upvalues: Vec<Upvalue>,
    /// The functions it makes (CLOSURE).
    pub functions: Vec<Function>,
    /// Each instruction's line (none if its debug information was left out, as then its locals and names are).
    pub lines: Vec<u32>,
    pub locals: Vec<Local>,
}

#[derive(Clone, Debug, PartialEq)]
pub enum Constant {
    Nil,
    Boolean(bool),
    Float(f64),
    Integer(i64),
    String(Vec<u8>),
}

#[derive(Clone, Debug, PartialEq)]
pub struct Upvalue {
    /// Its maker's register (else its maker's upvalue).
    pub in_stack: bool,
    pub index: u8,
    pub name: Option<String>,
}

/// A local variable: its name, from its first instruction to the one after its last.
#[derive(Clone, Debug, PartialEq)]
pub struct Local {
    pub name: String,
    pub start: u32,
    pub end: u32,
}

/// Lua 5.3's instructions (lopcodes.h), in its order.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Op {
    Move, LoadK, LoadKx, LoadBool, LoadNil, GetUpval, GetTabUp, GetTable, SetTabUp, SetUpval, SetTable, NewTable,
    SelfOp, Add, Sub, Mul, Mod, Pow, Div, IDiv, BAnd, BOr, BXor, Shl, Shr, Unm, BNot, Not, Len, Concat, Jmp, Eq,
    Lt, Le, Test, TestSet, Call, TailCall, Return, ForLoop, ForPrep, TForCall, TForLoop, SetList, Closure, VarArg,
    ExtraArg,
}

const OPS: [Op; 47] = {
    use Op::*;
    [
        Move, LoadK, LoadKx, LoadBool, LoadNil, GetUpval, GetTabUp, GetTable, SetTabUp, SetUpval, SetTable, NewTable,
        SelfOp, Add, Sub, Mul, Mod, Pow, Div, IDiv, BAnd, BOr, BXor, Shl, Shr, Unm, BNot, Not, Len, Concat, Jmp, Eq,
        Lt, Le, Test, TestSet, Call, TailCall, Return, ForLoop, ForPrep, TForCall, TForLoop, SetList, Closure, VarArg,
        ExtraArg,
    ]
};

/// An instruction: its opcode in its low 6 bits, then A (8), C (9), B (9); or A, then Bx (18); or Ax (26).
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Instruction(pub u32);

impl Instruction {
    /// Its opcode (one of Lua's, in a function read).
    pub fn op(self) -> Op {
        OPS[(self.0 & 0x3F) as usize]
    }
    pub fn a(self) -> u32 {
        self.0 >> 6 & 0xFF
    }
    pub fn b(self) -> u32 {
        self.0 >> 23
    }
    pub fn c(self) -> u32 {
        self.0 >> 14 & 0x1FF
    }
    pub fn bx(self) -> u32 {
        self.0 >> 14
    }
    pub fn sbx(self) -> i32 {
        (self.0 >> 14) as i32 - 0x1FFFF
    }
    pub fn ax(self) -> u32 {
        self.0 >> 6
    }
}

impl std::fmt::Debug for Instruction {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self.op() {
            Op::LoadK | Op::Closure => write!(f, "{:?} {} {}", self.op(), self.a(), self.bx()),
            Op::Jmp | Op::ForLoop | Op::ForPrep | Op::TForLoop => write!(f, "{:?} {} {}", self.op(), self.a(), self.sbx()),
            Op::ExtraArg => write!(f, "{:?} {}", self.op(), self.ax()),
            op => write!(f, "{op:?} {} {} {}", self.a(), self.b(), self.c()),
        }
    }
}

/// An operand B or C that's a register or, its top bit set, a constant (Lua's RK).
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Rk {
    Register(u32),
    Constant(u32),
}

pub fn rk(x: u32) -> Rk {
    if x & 0x100 != 0 { Rk::Constant(x & 0xFF) } else { Rk::Register(x) }
}

struct Reader<'a> {
    b: &'a [u8],
    at: usize,
}

impl Reader<'_> {
    fn bytes(&mut self, n: usize) -> Result<&[u8], String> {
        let at = self.at;
        let end = at.checked_add(n).filter(|&e| e <= self.b.len()).ok_or_else(|| format!("cut short at {at:#x}"))?;
        self.at = end;
        Ok(&self.b[at..end])
    }
    fn byte(&mut self) -> Result<u8, String> {
        Ok(self.bytes(1)?[0])
    }
    fn int(&mut self) -> Result<u32, String> {
        Ok(u32::from_le_bytes(self.bytes(4)?.try_into().unwrap()))
    }
    fn u64(&mut self) -> Result<u64, String> {
        Ok(u64::from_le_bytes(self.bytes(8)?.try_into().unwrap()))
    }
    /// A count of what follows, each at least `size` bytes (an int, not past what's left).
    fn count(&mut self, size: usize) -> Result<usize, String> {
        let at = self.at;
        let n = self.int()? as usize;
        if n.saturating_mul(size) > self.b.len() - self.at {
            return Err(format!("{n} things at {at:#x}, past its end"));
        }
        Ok(n)
    }
    /// A string, None for none (its length + 1 in a byte, or 0xFF and in a size_t).
    fn string(&mut self) -> Result<Option<Vec<u8>>, String> {
        let size = match self.byte()? {
            0xFF => usize::try_from(self.u64()?).unwrap_or(usize::MAX),
            n => n as usize,
        };
        if size == 0 {
            return Ok(None);
        }
        Ok(Some(self.bytes(size - 1)?.to_vec()))
    }
    fn name(&mut self) -> Result<Option<String>, String> {
        Ok(self.string()?.map(|s| String::from_utf8_lossy(&s).into_owned()))
    }

    fn function(&mut self, depth: usize) -> Result<Function, String> {
        if depth > DEPTH {
            return Err(format!("functions nested more than {DEPTH} deep"));
        }
        let source = self.name()?;
        let (line_defined, last_line_defined) = (self.int()?, self.int()?);
        let (params, vararg, stack) = (self.byte()?, self.byte()? != 0, self.byte()?);
        let n = self.count(4)?;
        let code: Vec<Instruction> = (0..n).map(|_| self.int().map(Instruction)).collect::<Result<_, _>>()?;
        let mut constants = vec![];
        for _ in 0..self.count(1)? {
            constants.push(match self.byte()? {
                0 => Constant::Nil,
                1 => Constant::Boolean(self.byte()? != 0),
                3 => Constant::Float(f64::from_bits(self.u64()?)),
                19 => Constant::Integer(self.u64()? as i64),
                4 | 20 => Constant::String(self.string()?.ok_or("a constant string that's none")?),
                t => return Err(format!("a constant of a type Lua doesn't keep ({t}) at {:#x}", self.at - 1)),
            });
        }
        let mut upvalues = vec![];
        for _ in 0..self.count(2)? {
            upvalues.push(Upvalue { in_stack: self.byte()? != 0, index: self.byte()?, name: None });
        }
        let mut functions = vec![];
        for _ in 0..self.count(1)? {
            functions.push(self.function(depth + 1)?);
        }
        let n = self.count(4)?;
        if n != 0 && n != code.len() {
            return Err(format!("{n} instructions' lines for {} instructions", code.len()));
        }
        let lines = (0..n).map(|_| self.int()).collect::<Result<_, _>>()?;
        let mut locals = vec![];
        for _ in 0..self.count(9)? {
            locals.push(Local { name: self.name()?.unwrap_or_default(), start: self.int()?, end: self.int()? });
        }
        let names = self.count(1)?;
        if names != 0 && names != upvalues.len() {
            return Err(format!("{names} upvalues' names for {} upvalues", upvalues.len()));
        }
        for u in upvalues.iter_mut().take(names) {
            u.name = self.name()?;
        }
        Ok(Function { source, line_defined, last_line_defined, params, vararg, stack, code, constants, upvalues, functions, lines, locals })
    }
}

/// Its instructions each one's operands in range, and its functions' upvalues in its; then its functions'.
fn check(f: &Function) -> Result<(), String> {
    let (stack, n) = (f.stack as u64, f.code.len());
    if let Some(pc) = f.code.iter().position(|i| (i.0 & 0x3F) as usize >= OPS.len()) {
        return Err(format!("instruction {pc} ({:#010x}): not one of Lua's", f.code[pc].0));
    }
    if f.code.last().map(|i| i.op()) != Some(Op::Return) {
        return Err("a function that doesn't end in a return".into());
    }
    for (pc, &i) in f.code.iter().enumerate() {
        let err = |why: String| format!("instruction {pc} ({i:?}): {why}");
        let (a, b, c) = (i.a() as u64, i.b() as u64, i.c() as u64);
        // registers from..to (to not included)
        let regs = |from: u64, to: u64| if to <= stack { Ok(()) } else { Err(err(format!("registers {from} to {}, past its {stack}", to - 1))) };
        let reg = |r: u64| regs(r, r + 1);
        let k = |x: u64| if (x as usize) < f.constants.len() { Ok(()) } else { Err(err(format!("constant {x}, past its {}", f.constants.len()))) };
        let rk = |x: u64| match rk(x as u32) {
            Rk::Register(r) => reg(r as u64),
            Rk::Constant(x) => k(x as u64),
        };
        let up = |u: u64| if (u as usize) < f.upvalues.len() { Ok(()) } else { Err(err(format!("upvalue {u}, past its {}", f.upvalues.len()))) };
        let next = |op: Op| match f.code.get(pc + 1) {
            Some(j) if j.op() == op => Ok(*j),
            _ => Err(err(format!("not followed by {op:?}"))),
        };
        let to = |offset: i64| {
            let to = pc as i64 + 1 + offset;
            match f.code.get(to as usize) {
                Some(j) if to >= 0 && j.op() != Op::ExtraArg => Ok(()),
                _ => Err(err(format!("a jump to {to}, past its {n} instructions"))),
            }
        };
        match i.op() {
            Op::Move | Op::Unm | Op::BNot | Op::Not | Op::Len => {
                reg(a)?;
                reg(b)?;
            }
            Op::LoadK => {
                reg(a)?;
                k(i.bx() as u64)?;
            }
            Op::LoadKx => {
                reg(a)?;
                k(next(Op::ExtraArg)?.ax() as u64)?;
            }
            Op::LoadBool => {
                reg(a)?;
                if c != 0 {
                    to(1)?;
                }
            }
            Op::LoadNil => regs(a, a + b + 1)?,
            Op::GetUpval | Op::SetUpval => {
                reg(a)?;
                up(b)?;
            }
            Op::GetTabUp => {
                reg(a)?;
                up(b)?;
                rk(c)?;
            }
            Op::GetTable => {
                reg(a)?;
                reg(b)?;
                rk(c)?;
            }
            Op::SetTabUp => {
                up(a)?;
                rk(b)?;
                rk(c)?;
            }
            Op::SetTable | Op::Add | Op::Sub | Op::Mul | Op::Mod | Op::Pow | Op::Div | Op::IDiv | Op::BAnd | Op::BOr | Op::BXor
            | Op::Shl | Op::Shr => {
                reg(a)?;
                rk(b)?;
                rk(c)?;
            }
            Op::NewTable => reg(a)?,
            Op::SelfOp => {
                regs(a, a + 2)?;
                reg(b)?;
                rk(c)?;
            }
            Op::Concat => {
                if b >= c {
                    return Err(err("a concatenation of fewer than two registers".into()));
                }
                reg(a)?;
                regs(b, c + 1)?;
            }
            Op::Jmp => {
                if a != 0 {
                    reg(a - 1)?;
                }
                to(i.sbx() as i64)?;
            }
            Op::Eq | Op::Lt | Op::Le => {
                rk(b)?;
                rk(c)?;
                next(Op::Jmp)?;
            }
            Op::Test => {
                reg(a)?;
                next(Op::Jmp)?;
            }
            Op::TestSet => {
                reg(a)?;
                reg(b)?;
                next(Op::Jmp)?;
            }
            Op::Call | Op::TailCall => {
                regs(a, a + b.max(1))?;
                regs(a, a + c.max(2) - 1)?;
                if i.op() == Op::TailCall {
                    next(Op::Return)?;
                }
            }
            Op::Return | Op::VarArg => regs(a, a + b.max(2) - 1)?,
            Op::ForLoop | Op::ForPrep => {
                regs(a, a + 4)?;
                to(i.sbx() as i64)?;
            }
            Op::TForCall => {
                regs(a, a + 3 + c)?;
                next(Op::TForLoop)?;
            }
            Op::TForLoop => {
                regs(a, a + 2)?;
                to(i.sbx() as i64)?;
            }
            Op::SetList => {
                regs(a, a + 1 + b)?;
                if c == 0 {
                    next(Op::ExtraArg)?;
                }
            }
            Op::Closure => {
                reg(a)?;
                if i.bx() as usize >= f.functions.len() {
                    return Err(err(format!("function {}, past its {}", i.bx(), f.functions.len())));
                }
            }
            Op::ExtraArg => {
                let before = pc.checked_sub(1).map(|p| f.code[p]);
                if !matches!(before, Some(j) if j.op() == Op::LoadKx || (j.op() == Op::SetList && j.c() == 0)) {
                    return Err(err("an extra argument to nothing".into()));
                }
            }
        }
    }
    for u in f.functions.iter().flat_map(|g| &g.upvalues) {
        if if u.in_stack { u.index >= f.stack } else { u.index as usize >= f.upvalues.len() } {
            return Err(format!("a function's upvalue {}, past its maker's", u.index));
        }
    }
    f.functions.iter().try_for_each(check)
}

/// A compiled script's main function.
pub fn read(b: &[u8]) -> Result<Function, String> {
    let mut r = Reader { b, at: 0 };
    let header = r.bytes(12).map_err(|_| "not Lua 5.3's bytecode")?;
    if header[..6] != *b"\x1bLua\x53\x00" || header[6..12] != *b"\x19\x93\r\n\x1a\n" {
        return Err("not Lua 5.3's bytecode".into());
    }
    if r.bytes(5)? != [4, 8, 4, 8, 8] || r.u64()? != 0x5678 || r.u64()? != 370.5f64.to_bits() {
        return Err("Lua 5.3's bytecode, but not a PC's (its sizes or byte order aren't)".into());
    }
    let upvalues = r.byte()?;
    let f = r.function(0)?;
    if upvalues as usize != f.upvalues.len() {
        return Err(format!("{upvalues} upvalues said, {} kept", f.upvalues.len()));
    }
    if r.at != b.len() {
        return Err(format!("{} bytes after its function", b.len() - r.at));
    }
    check(&f)?;
    Ok(f)
}

/// `main`'s functions' prototypes as lua_dump dumps them stripped and without their instructions either: all that
/// n64/lua's luaV_aotload needs of a compiled script (each function's sizes, constants, upvalues and the functions it
/// makes), its main's source kept for errors; for a machine of `big_endian` byte order whose size_t is `size_t` bytes
/// (lundump.c reads them as its own).
pub fn prototypes(main: &Function, big_endian: bool, size_t: usize) -> Vec<u8> {
    fn bytes<const N: usize>(le: [u8; N], big_endian: bool, out: &mut Vec<u8>) {
        if big_endian { out.extend(le.iter().rev()) } else { out.extend(le) }
    }
    fn dump(f: &Function, main: bool, big_endian: bool, size_t: usize, out: &mut Vec<u8>) {
        let int = |n: u32, out: &mut Vec<u8>| bytes(n.to_le_bytes(), big_endian, out);
        let string = |s: &[u8], out: &mut Vec<u8>| {
            if s.len() + 1 < 0xFF {
                out.push(s.len() as u8 + 1);
            } else {
                out.push(0xFF);
                let size = (s.len() as u64 + 1).to_le_bytes();
                let size = &size[..size_t];
                if big_endian { out.extend(size.iter().rev()) } else { out.extend(size) }
            }
            out.extend(s);
        };
        match &f.source {
            Some(s) if main => string(s.as_bytes(), out),
            _ => out.push(0),
        }
        int(f.line_defined, out);
        int(f.last_line_defined, out);
        out.extend([f.params, f.vararg as u8, f.stack]);
        int(0, out);
        int(f.constants.len() as u32, out);
        for k in &f.constants {
            match k {
                Constant::Nil => out.push(0),
                Constant::Boolean(b) => out.extend([1, *b as u8]),
                Constant::Float(x) => {
                    out.push(3);
                    bytes(x.to_bits().to_le_bytes(), big_endian, out);
                }
                Constant::Integer(x) => {
                    out.push(19);
                    bytes(x.to_le_bytes(), big_endian, out);
                }
                Constant::String(s) => {
                    out.push(4);
                    string(s, out);
                }
            }
        }
        int(f.upvalues.len() as u32, out);
        f.upvalues.iter().for_each(|u| out.extend([u.in_stack as u8, u.index]));
        int(f.functions.len() as u32, out);
        f.functions.iter().for_each(|g| dump(g, false, big_endian, size_t, out));
        (0..3).for_each(|_| int(0, out)); // no lines, locals or upvalues' names
    }
    let mut out = b"\x1bLua\x53\x00\x19\x93\r\n\x1a\n".to_vec();
    out.extend([4, size_t as u8, 4, 8, 8]);
    bytes(0x5678u64.to_le_bytes(), big_endian, &mut out);
    bytes(370.5f64.to_bits().to_le_bytes(), big_endian, &mut out);
    out.push(main.upvalues.len() as u8);
    dump(main, true, big_endian, size_t, &mut out);
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Lua's (the app's, mlua's 5.3) bytecode of a script, its debug information kept.
    fn compile(source: &[u8]) -> Vec<u8> {
        let lua = mlua::Lua::new();
        lua.load(source).set_name("@test.lua").set_mode(mlua::chunk::ChunkMode::Text).into_function().unwrap().dump(false)
    }

    /// `f` dumped as lua_dump dumps it (ldump.c).
    fn dump(f: &Function, out: &mut Vec<u8>) {
        let string = |s: &[u8], out: &mut Vec<u8>| {
            if s.len() + 1 < 0xFF {
                out.push(s.len() as u8 + 1);
            } else {
                out.push(0xFF);
                out.extend((s.len() as u64 + 1).to_le_bytes());
            }
            out.extend(s);
        };
        let int = |n: usize, out: &mut Vec<u8>| out.extend((n as u32).to_le_bytes());
        match &f.source {
            Some(s) => string(s.as_bytes(), out),
            None => out.push(0),
        }
        out.extend(f.line_defined.to_le_bytes());
        out.extend(f.last_line_defined.to_le_bytes());
        out.extend([f.params, f.vararg as u8, f.stack]);
        int(f.code.len(), out);
        f.code.iter().for_each(|i| out.extend(i.0.to_le_bytes()));
        int(f.constants.len(), out);
        for k in &f.constants {
            match k {
                Constant::Nil => out.push(0),
                Constant::Boolean(b) => out.extend([1, *b as u8]),
                Constant::Float(x) => {
                    out.push(3);
                    out.extend(x.to_bits().to_le_bytes());
                }
                Constant::Integer(x) => {
                    out.push(19);
                    out.extend(x.to_le_bytes());
                }
                // short strings (LUAI_MAXSHORTLEN) and long
                Constant::String(s) => {
                    out.push(if s.len() <= 40 { 4 } else { 20 });
                    string(s, out);
                }
            }
        }
        int(f.upvalues.len(), out);
        f.upvalues.iter().for_each(|u| out.extend([u.in_stack as u8, u.index]));
        int(f.functions.len(), out);
        f.functions.iter().for_each(|g| dump(g, out));
        int(f.lines.len(), out);
        f.lines.iter().for_each(|l| out.extend(l.to_le_bytes()));
        int(f.locals.len(), out);
        for l in &f.locals {
            string(l.name.as_bytes(), out);
            out.extend(l.start.to_le_bytes());
            out.extend(l.end.to_le_bytes());
        }
        let names: Vec<&str> = f.upvalues.iter().filter_map(|u| u.name.as_deref()).collect();
        int(names.len(), out);
        names.iter().for_each(|n| string(n.as_bytes(), out));
    }

    /// A script's bytecode of `f`, its header `like`'s.
    fn dumped(f: &Function, like: &[u8]) -> Vec<u8> {
        let mut out = like[..33].to_vec();
        out.push(f.upvalues.len() as u8);
        dump(f, &mut out);
        out
    }

    fn ops(f: &Function) -> Vec<Op> {
        f.code.iter().map(|i| i.op()).chain(f.functions.iter().flat_map(ops)).collect()
    }

    /// Each of Lua's instructions, in a script Lua compiles to it, read as that one.
    #[test]
    fn each_instruction_as_lua_compiles_it() {
        // past LOADK's 262,144 constants (LOADKX and its extra argument), and past SETLIST's 511 x 50 items in C
        let big = format!("return {{{}}}", (0..262_150).map(|i| i.to_string()).collect::<Vec<_>>().join(","));
        let cases: Vec<(Op, &str)> = vec![
            (Op::Move, "local a = ... local b = a return b"),
            (Op::LoadK, "local a = 'x' return a"),
            (Op::LoadKx, &big),
            (Op::LoadBool, "local a = ... return a == 1"),
            (Op::LoadNil, "local a, b return a, b"),
            (Op::GetUpval, "local a = ... return function() return a end"),
            (Op::GetTabUp, "return x"),
            (Op::GetTable, "local t, k = ... return t[k]"),
            (Op::SetTabUp, "x = 1"),
            (Op::SetUpval, "local a = ... return function() a = 1 end"),
            (Op::SetTable, "local t = ... t.x = 1"),
            (Op::NewTable, "return {}"),
            (Op::SelfOp, "local t = ... return t:f()"),
            (Op::Add, "local a = ... return a + 1"),
            (Op::Sub, "local a = ... return a - 1"),
            (Op::Mul, "local a = ... return a * 2"),
            (Op::Mod, "local a = ... return a % 2"),
            (Op::Pow, "local a = ... return a ^ 2"),
            (Op::Div, "local a = ... return a / 2"),
            (Op::IDiv, "local a = ... return a // 2"),
            (Op::BAnd, "local a = ... return a & 2"),
            (Op::BOr, "local a = ... return a | 2"),
            (Op::BXor, "local a = ... return a ~ 2"),
            (Op::Shl, "local a = ... return a << 2"),
            (Op::Shr, "local a = ... return a >> 2"),
            (Op::Unm, "local a = ... return -a"),
            (Op::BNot, "local a = ... return ~a"),
            (Op::Not, "local a = ... return not a"),
            (Op::Len, "local a = ... return #a"),
            (Op::Concat, "local a, b = ... return a .. b"),
            (Op::Jmp, "local a = ... if a then a = 1 else a = 2 end return a"),
            (Op::Eq, "local a = ... if a == 1 then return 1 end"),
            (Op::Lt, "local a = ... if a < 1 then return 1 end"),
            (Op::Le, "local a = ... if a <= 1 then return 1 end"),
            (Op::Test, "local a = ... if a then return 1 end"),
            (Op::TestSet, "local a, b = ... local c = a or b return c"),
            (Op::Call, "local f = ... f() return 1"),
            (Op::TailCall, "local f = ... return f()"),
            (Op::Return, "return"),
            (Op::ForLoop, "local s = 0 for i = 1, 3 do s = s + i end return s"),
            (Op::ForPrep, "local s = 0 for i = 1, 3 do s = s + i end return s"),
            (Op::TForCall, "local t = ... for k, v in next, t do end"),
            (Op::TForLoop, "local t = ... for k, v in next, t do end"),
            (Op::SetList, "return {1, 2, 3}"),
            (Op::Closure, "return function() end"),
            (Op::VarArg, "return ..."),
            (Op::ExtraArg, &big),
        ];
        assert_eq!(cases.iter().map(|c| c.0).collect::<Vec<_>>(), OPS, "a case for each, in Lua's order");
        for (op, source) in &cases {
            let f = read(&compile(source.as_bytes())).unwrap();
            assert!(ops(&f).contains(op), "{op:?}: not in {:?}", f.code);
        }
        let f = read(&compile(big.as_bytes())).unwrap();
        assert!(f.code.iter().any(|i| i.op() == Op::SetList && i.c() == 0), "SETLIST's count in an extra argument");
    }

    /// A script's instructions, each one's operands as Lua's compiler puts them, and the rest of it.
    #[test]
    fn a_scripts_functions() {
        let source = b"local a, b = ...\nreturn a + 1, b, function() return a end";
        let f = read(&compile(source)).unwrap();
        assert_eq!(format!("{:?}", f.code), "[VarArg 0 3 0, Add 2 0 256, Move 3 1 0, Closure 4 0, Return 2 4 0, Return 0 1 0]");
        assert_eq!(f.constants, [Constant::Integer(1)]);
        assert_eq!((f.params, f.vararg, f.stack, f.source.as_deref()), (0, true, 5, Some("@test.lua")));
        assert_eq!(f.lines, [1, 2, 2, 2, 2, 2]);
        assert_eq!(f.locals.iter().map(|l| (l.name.as_str(), l.start, l.end)).collect::<Vec<_>>(), [("a", 1, 6), ("b", 1, 6)]);
        assert_eq!(f.upvalues, [Upvalue { in_stack: true, index: 0, name: Some("_ENV".into()) }]);
        let g = &f.functions[0];
        assert_eq!(format!("{:?}", g.code), "[GetUpval 0 0 0, Return 0 2 0, Return 0 1 0]");
        assert_eq!((g.source.as_deref(), g.line_defined, g.last_line_defined), (None, 2, 2));
        assert_eq!(g.upvalues, [Upvalue { in_stack: true, index: 0, name: Some("a".into()) }]);
        assert_eq!(dumped(&f, &compile(b"")), compile(source));
    }

    /// Bytecode cut short anywhere, or with any of its bytes changed, read as an error or some function, never
    /// past it; and instructions past their functions' registers, constants, upvalues, functions and code refused.
    #[test]
    fn bytecode_broken_or_reaching_past() {
        let b = compile(b"local a, b = ...\nlocal t = {x = 'y', 2.5} for k, v in pairs(t) do a = a .. k end\nreturn function() return a, b end");
        for n in 0..b.len() {
            assert!(read(&b[..n]).is_err(), "cut at {n}");
        }
        for at in 0..b.len() {
            for x in [0x01, 0x80, 0xFF] {
                let mut c = b.clone();
                c[at] ^= x;
                let _ = read(&c);
            }
        }
        let f = read(&b).unwrap();
        let broken = |change: &dyn Fn(&mut Function)| {
            let mut g = f.clone();
            change(&mut g);
            read(&dumped(&g, &b)).unwrap_err()
        };
        let e = broken(&|g| g.stack = 1);
        assert!(e.contains("past its 1"), "{e}");
        let e = broken(&|g| g.constants.truncate(1));
        assert!(e.contains("constant 1, past its 1"), "{e}");
        let e = broken(&|g| g.functions[0].upvalues[1].index = 200);
        assert!(e.contains("upvalue 200, past its maker's"), "{e}");
        let e = broken(&|g| g.functions.clear());
        assert!(e.contains("function 0, past its 0"), "{e}");
        let e = broken(&|g| *g.code.last_mut().unwrap() = Instruction(Op::Move as u32));
        assert!(e.contains("doesn't end in a return"), "{e}");
        let jump = f.code.iter().position(|i| i.op() == Op::Jmp).unwrap();
        let e = broken(&|g| g.code[jump].0 = g.code[jump].0 & 0x3FFF | 0x3FFFF << 14);
        assert!(e.contains("a jump to"), "{e}");
        let e = broken(&|g| g.code[0].0 |= 0x3F);
        assert!(e.contains("not one of Lua's"), "{e}");
    }

    /// Flood's scripts (FLOOD its folder): its compiled ones read and dumped again as they are, and its others
    /// compiled and read.
    #[test]
    #[ignore]
    fn floods_scripts() {
        let folder = std::env::var("FLOOD").expect("FLOOD: Flood Expanded's folder");
        let mut files = walk(std::path::Path::new(&folder));
        files.sort();
        fn count(f: &Function) -> (usize, usize) {
            f.functions.iter().map(count).fold((1, f.code.len()), |a, b| (a.0 + b.0, a.1 + b.1))
        }
        let (mut functions, mut instructions) = (0, 0);
        for path in &files {
            let b = std::fs::read(path).unwrap();
            let b = if path.extension().is_some_and(|e| e == "lua") { compile(&b) } else { b };
            let f = read(&b).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
            assert!(dumped(&f, &b) == b, "{}: dumped again, not as it was", path.display());
            let (n, i) = count(&f);
            (functions, instructions) = (functions + n, instructions + i);
        }
        println!("{} scripts, {functions} functions, {instructions} instructions", files.len());
    }

    /// What Flood's scripts use (FLOOD its folder): the globals they read and write (`_ENV`'s keys: coopdx's functions
    /// and constants, Lua's libraries, Flood's own), how often, and their instructions'. For the console's runtime.
    #[test]
    #[ignore]
    fn what_flood_s_scripts_use() {
        use std::collections::BTreeMap;
        let folder = std::env::var("FLOOD").expect("FLOOD: Flood Expanded's folder");
        let (mut reads, mut writes, mut ops) = (BTreeMap::<String, usize>::new(), BTreeMap::<String, usize>::new(), BTreeMap::<String, usize>::new());
        fn each(f: &Function, reads: &mut BTreeMap<String, usize>, writes: &mut BTreeMap<String, usize>, ops: &mut BTreeMap<String, usize>) {
            // _ENV: an upvalue named so
            let env = |u: u32| f.upvalues.get(u as usize).and_then(|u| u.name.as_deref()) == Some("_ENV");
            let key = |x: u32| match rk(x) {
                Rk::Constant(k) => match &f.constants[k as usize] {
                    Constant::String(s) => String::from_utf8_lossy(s).into_owned(),
                    other => format!("{other:?}"),
                },
                Rk::Register(_) => "(a register)".into(),
            };
            for i in &f.code {
                *ops.entry(format!("{:?}", i.op())).or_default() += 1;
                match i.op() {
                    Op::GetTabUp if env(i.b()) => *reads.entry(key(i.c())).or_default() += 1,
                    Op::SetTabUp if env(i.a()) => *writes.entry(key(i.b())).or_default() += 1,
                    _ => {}
                }
            }
            f.functions.iter().for_each(|g| each(g, reads, writes, ops));
        }
        for path in walk(std::path::Path::new(&folder)) {
            let b = std::fs::read(&path).unwrap();
            let b = if path.extension().is_some_and(|e| e == "lua") { compile(&b) } else { b };
            each(&read(&b).unwrap(), &mut reads, &mut writes, &mut ops);
        }
        let written: std::collections::BTreeSet<&String> = writes.keys().collect();
        let mut theirs: Vec<(&String, &usize)> = reads.iter().filter(|(k, _)| !written.contains(k)).collect();
        theirs.sort_by(|a, b| b.1.cmp(a.1));
        println!("== instructions: {ops:?}");
        println!("== globals Flood sets: {}", written.len());
        println!("== globals read, not Flood's ({}):", theirs.len());
        for (k, n) in theirs {
            println!("{n:6} {k}");
        }
    }

    fn walk(dir: &std::path::Path) -> Vec<std::path::PathBuf> {
        let mut files = vec![];
        for e in std::fs::read_dir(dir).unwrap() {
            let p = e.unwrap().path();
            if p.is_dir() {
                files.extend(walk(&p));
            } else if p.extension().is_some_and(|e| e == "lua" || e == "luac") {
                files.push(p);
            }
        }
        files
    }
}
