//! A mod's scripts made C, for the console's Lua (n64/lua: Lua 5.3's runtime without its interpreter, LUA_AOT): each
//! of a script's Lua functions (luac.rs) one C function doing for each of its instructions what Lua's interpreter did
//! (lvm.c's luaV_execute, whose macros laot.h has), its operands and jumps worked out here, its constants in its code
//! (numbers as they are, strings the script's, made once as it's loaded); and the script's functions' prototypes
//! (luac::prototypes) its entry loads them with, each given its code (luaV_aotload).

use super::Source;
use super::code::Paged;
use super::draws::{self, Assumed};
use super::literals::{self, Tables};
use super::lua::Own;
use super::luac::{self, Constant, Function, Op, Rk, rk};
use super::typed::{self, Granted};
use std::collections::{BTreeSet, HashMap, HashSet};
use std::fmt::Write;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::atomic::{AtomicUsize, Ordering};

/// What a script's C is compiled for: the machine its prototypes are written for (lundump.c reads them as its own).
#[derive(Clone, Copy)]
pub struct Target {
    pub big_endian: bool,
    pub size_t: usize,
}

/// The console's: MIPS, big-endian, 32-bit.
pub const CONSOLE: Target = Target { big_endian: true, size_t: 4 };

/// Lua's LUAI_MAXSHORTLEN: strings this long at most are short (interned, looked for by luaH_getshortstr).
pub(super) const MAX_SHORT: usize = 40;

/// A script's strings: each one once, its globals' names first, in the order its functions (depth first) first have them.
#[derive(Default)]
struct Strings {
    all: Vec<Vec<u8>>,
    index: HashMap<Vec<u8>, usize>,
    /// how many of them are its globals' names, which the console keeps more of (lstate.h's AotStrings)
    globals: usize,
}

impl Strings {
    fn add(&mut self, s: &[u8]) {
        if !self.index.contains_key(s) {
            self.index.insert(s.to_vec(), self.all.len());
            self.all.push(s.to_vec());
        }
    }
    fn of(main: &Function) -> Strings {
        fn globals(f: &Function, env: Option<u32>, to: &mut Strings) {
            f.code.iter().filter_map(|i| global(f, env, *i)).for_each(|s| to.add(s));
            f.functions.iter().for_each(|g| globals(g, env_of(g, env), to));
        }
        fn others(f: &Function, to: &mut Strings) {
            for k in &f.constants {
                if let Constant::String(s) = k {
                    to.add(s);
                }
            }
            f.functions.iter().for_each(|g| others(g, to));
        }
        let mut strings = Strings::default();
        globals(main, Some(0), &mut strings);
        strings.globals = strings.all.len();
        others(main, &mut strings);
        strings
    }
    /// Where a string is among those the console has (lstate.h's aotstringat).
    fn at(&self, s: &[u8]) -> usize {
        let i = self.index[s];
        if i < self.globals { 3 * i } else { i + 2 * self.globals }
    }
}

/// Which of the upvalues of `g`, made by a function whose `env` is its script's _ENV, is that.
pub(super) fn env_of(g: &Function, env: Option<u32>) -> Option<u32> {
    g.upvalues.iter().position(|u| !u.in_stack && Some(u32::from(u.index)) == env).map(|i| i as u32)
}

/// The global an instruction gets, if it does by its name: GETTABUP of its script's _ENV (its upvalue `env`).
pub(super) fn global(f: &Function, env: Option<u32>, i: luac::Instruction) -> Option<&[u8]> {
    match (i.op(), rk(i.c())) {
        (Op::GetTabUp, Rk::Constant(k)) if Some(i.b()) == env => match &f.constants[k as usize] {
            Constant::String(s) if s.len() <= MAX_SHORT => Some(s),
            _ => None,
        },
        _ => None,
    }
}

/// The globals a script gets by their names, whatever it does with them: also in a function with more constants than an
/// instruction has room for, which loads a name just before.
fn globals_got(f: &Function, env: Option<u32>, to: &mut HashSet<Vec<u8>>) {
    for (n, &i) in f.code.iter().enumerate() {
        let loaded = || {
            let before = *f.code.get(n.checked_sub(1)?)?;
            let its = i.op() == Op::GetTabUp && Some(i.b()) == env && before.op() == Op::LoadK && rk(i.c()) == Rk::Register(before.a());
            match f.constants.get(before.bx() as usize) {
                Some(Constant::String(s)) if its => Some(s.as_slice()),
                _ => None,
            }
        };
        to.extend(global(f, env, i).or_else(loaded).map(<[u8]>::to_vec));
    }
    f.functions.iter().for_each(|g| globals_got(g, env_of(g, env), to));
}

/// A script's functions that only draw (draws.rs): each one's number, and what it takes for granted.
type Draws = Vec<(usize, Vec<Assumed>)>;

/// The C of a script, `main` (read by luac.rs): its functions, then `int entry(lua_State *L)`, which loads the
/// script (named `name` in its errors) as lua_load does and pushes its main function, or its error. `entries`: its
/// mod's scripts', coopdx's own first, by which their functions are named. `typed`: what the console's game has, and its
/// mod's scripts' globals are, for its functions' quicker forms (typed.rs); None: without those.
pub fn script(main: &Function, name: &str, entry: &str, target: Target, draws: &Draws, entries: &[String], typed: Option<(&typed::Known, &typed::Globals)>) -> String {
    let strings = Strings::of(main);
    let mut out = String::from("/* made by the app of a script's Lua (netplay/app/src/convert/lua_c.rs) */\n#include \"laot.h\"\n");
    let mut n = 0;
    let at = |s: &[u8]| strings.at(s);
    let mut forms = typed.map(|(known, globals)| Forms {
        typed: typed::Script { known, globals, strings: &at, links: vec![], granted: Default::default(), objects: vec![] },
        others: String::new(),
        has: BTreeSet::new(),
    });
    function(main, Some(0), &strings, entry, &mut n, &mut out, &mut forms);
    let forms = forms.filter(|f| !f.has.is_empty());
    out += "\nstatic const lua_AotFunction functions[] = {";
    for i in 0..n {
        out += if i % 8 == 0 { "\n  " } else { " " };
        write!(out, "{entry}_f{i},").unwrap();
    }
    out += "\n};\n";
    if let Some(f) = &forms {
        out += &f.list(entry, n);
    }
    out += "\nstatic const char texts[] =";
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
    out += "\n};\n";
    let load = format!(
        "luaV_aotload(L, (const char *)protos, sizeof protos, functions, {n},\n                      texts, lengths, {}, {}, {}, {})",
        strings.all.len(),
        strings.globals,
        if forms.is_some() { "&typed" } else { "0" },
        c_string(name.as_bytes())
    );
    // (after its own code, not between: those that run often are side by side)
    let others = forms.map_or(String::new(), |f| f.others);
    if draws.is_empty() {
        write!(out, "\nint {entry} (lua_State *L) {{\n  return {load};\n}}\n{others}").unwrap();
        return out;
    }
    for (function, assumed) in draws {
        for (script, f) in assumed.iter().filter_map(|a| a.function).filter(|(script, _)| *script != 0) {
            writeln!(out, "void {}_f{f} (lua_State *L, CallInfo *ci);", entries[script]).unwrap();
        }
        writeln!(out, "static const lua_AotAssumed assumed_{function}[] = {{").unwrap();
        for a in assumed {
            let (function, whose) = match a.function {
                None => ("0".into(), "LUA_AOTCONSOLE"),
                Some((0, _)) => ("0".into(), "LUA_AOTPRELUDE"),
                Some((script, f)) => (format!("{}_f{f}", entries[script]), "LUA_AOTSCRIPT"),
            };
            let field = a.field.as_ref().map_or("0".into(), |f| c_string(f.as_bytes()));
            writeln!(out, "  {{ {}, {field}, {function}, {whose} }},", c_string(a.name.as_bytes())).unwrap();
        }
        writeln!(out, "  {{ 0 }}\n}};").unwrap();
    }
    writeln!(out, "static const lua_AotDraws draws[] = {{").unwrap();
    for (function, assumed) in draws {
        writeln!(out, "  {{ {function}, {}, assumed_{function} }},", assumed.len()).unwrap();
    }
    write!(
        out,
        "}};\n\nint {entry} (lua_State *L) {{\n  int status = {load};\n  if (status == LUA_OK)\n    luaV_aotdraws(L, draws, {});\n  return status;\n}}\n{others}",
        draws.len()
    )
    .unwrap();
    out
}

/// A script's functions' typed forms (typed.rs), as they're made.
struct Forms<'a> {
    typed: typed::Script<'a>,
    /// the C of the other forms of those that have one
    others: String,
    has: BTreeSet<usize>,
}

impl Forms<'_> {
    /// What the script has of them (lobject.h's lua_AotTyped), its functions `n` in all.
    fn list(&self, entry: &str, n: usize) -> String {
        let mut out = String::from("\n");
        self.has.iter().for_each(|i| writeln!(out, "void {entry}_g{i} (lua_State *L, CallInfo *ci);").unwrap());
        out += "static const lua_AotFunction others[] = {";
        for i in 0..n {
            out += if i % 8 == 0 { "\n  " } else { " " };
            out += &if self.has.contains(&i) { format!("{entry}_g{i},") } else { "0,".into() };
        }
        out += "\n};\nstatic const unsigned short links[] = {";
        self.typed.links.iter().for_each(|l| write!(out, " {l},").unwrap());
        out += " 0 };\nstatic const lua_AotGranted granted[] = {\n";
        for ((name, _), g) in &self.typed.granted {
            let (kind, i, x, of) = match g {
                Granted::Constant(Constant::Integer(i)) => ("LUA_AOTINTEGER", c_integer(*i), 0.0, None),
                Granted::Constant(Constant::Float(x)) => ("LUA_AOTFLOAT", "0".into(), *x, None),
                Granted::Constant(Constant::Boolean(b)) => ("LUA_AOTBOOLEAN", (*b as u8).to_string(), 0.0, None),
                Granted::Native(at, of) => ("LUA_AOTNATIVE", at.to_string(), 0.0, of.as_ref()),
                Granted::Missing => ("LUA_AOTMISSING", "0".into(), 0.0, None),
                Granted::Library(of, x) => ("LUA_AOTLIBRARY", "0".into(), x.unwrap_or(0.0), Some(of)),
                Granted::Constant(_) => unreachable!(),
            };
            let (name, own, of) = ((self.typed.strings)(name), self.typed.globals.sets(name) as u8, of.map_or("0".into(), |of| c_string(of)));
            writeln!(out, "  {{ {name}, {kind}, {own}, {i}, {x:?}, {of} }},").unwrap();
        }
        writeln!(
            out,
            "  {{ 0 }}\n}};\nstatic const lua_AotTyped typed = {{ {:#x}, functions, others, links, {}, granted, {}, {n} }};",
            self.typed.known.stamp,
            self.typed.links.len(),
            self.typed.granted.len()
        )
        .unwrap();
        out
    }
}

/// What a mod's main.lua says of it in its first lines, as coopdx reads them (src/pc/mods/mod.c's mod_extract_fields).
#[derive(Default)]
struct Header {
    name: Option<String>,
    description: Option<String>,
    category: Option<String>,
    incompatible: Option<String>,
    unpausable: bool,
    ignore_warnings: bool,
}

/// A line of it as coopdx has it (src/pc/utils/misc.c's file_get_line): `\n` a line's end, what's after any other `\` as it is
/// (a color's, written `\\#rrggbb\\`), and no more than ASCII.
fn unescaped(line: &str) -> String {
    let (mut out, mut chars) = (String::new(), line.chars());
    while let Some(c) = chars.next() {
        match c {
            '\\' => out.extend(chars.next().map(|c| if c == 'n' { '\n' } else { c })),
            ' '..='~' => out.push(c),
            _ => {}
        }
    }
    out
}

impl Header {
    fn read(main: &str) -> Header {
        let mut h = Header::default();
        for line in main.lines().take_while(|l| l.starts_with("--")).map(unescaped) {
            let field = |name: &str| line.strip_prefix(name).map(|v| v.trim_start_matches([' ', '\t']).to_string());
            for (name, to) in [
                ("-- name:", &mut h.name),
                ("-- description:", &mut h.description),
                ("-- category:", &mut h.category),
                ("-- incompatible:", &mut h.incompatible),
            ] {
                if to.is_none() {
                    *to = field(name);
                }
            }
            if let Some(v) = field("-- pausable:") {
                h.unpausable = v != "true";
            }
            if let Some(v) = field("-- ignore-script-warnings:") {
                h.ignore_warnings = v == "true";
            }
        }
        h
    }
}

/// The C of a mod's list of its scripts (n64/lua/laotmod.h): what its `header` says, its folder's name, the entry of
/// coopdx's own Lua's C, and each script's file and its C's entry.
/// The UV scroll library many mods have (lib/uv-scroll.lua), and what the console runs in its place.
const UV_SCROLL: &str = include_str!("uv_scroll.lua");
fn is_uv_scroll(raw: &[u8]) -> bool {
    let text = String::from_utf8_lossy(raw);
    ["function UvScroll.hook_scrolling_function(gfx_name, callback)", "function group_vertices_into_chunks("].iter().all(|s| text.contains(s))
}

/// The BmFont library's part (lib/bmfont-private.lua) that has a Lua function in the place of each of the HUD's font
/// functions, made the console's: they're the game's still, so quick for its own fonts.
const BMFONT_PRIVATE: &str = include_str!("bmfont_private.lua");
fn is_bmfont_private(raw: &[u8]) -> bool {
    let text = String::from_utf8_lossy(raw);
    ["function BmFontPrivate._process_text(message, scale, onGlyph, ...)", "local builtin_djui_hud_measure_text = djui_hud_measure_text"].iter().all(|s| text.contains(s))
}

/// A script, or the console's in the place of a library's.
pub fn as_the_console_has_it(raw: Vec<u8>) -> Vec<u8> {
    match &raw {
        r if is_uv_scroll(r) => UV_SCROLL.into(),
        r if is_bmfont_private(r) => BMFONT_PRIVATE.into(),
        _ => raw,
    }
}

/// Every string of a script's functions.
fn strings(f: &luac::Function, names: &mut HashSet<String>) {
    names.extend(f.constants.iter().filter_map(|c| match c {
        luac::Constant::String(s) => String::from_utf8(s.clone()).ok(),
        _ => None,
    }));
    f.functions.iter().for_each(|g| strings(g, names));
}

/// What a mod has besides its scripts, as its list says it: its textures, its models (each with its block's place) and
/// its collisions, its levels' objects' paths, its sounds and its music.
#[derive(Default)]
struct Assets {
    textures: Vec<super::textures::Texture>,
    models: Vec<(super::models::Model, usize)>,
    collisions: Vec<super::models::Collision>,
    trajectories: Vec<super::models::Collision>,
    sounds: Vec<super::sounds::Sound>,
    music: Vec<super::sounds::Music>,
}

/// Character Select's functions for the console, in a pack of characters' moves.
const SELECT: &str = include_str!("character_select.lua");

/// One of a Character Select mod's characters, as the console's list of them has it (n64/lua/laotmod.h's laot_Character).
pub struct Listed {
    /// its pack's checksum, or 0: coopdx's own character `own`
    pub pack: u32,
    pub name: String,
    pub own: u8,
    pub moves: Own,
    pub geos: [Option<String>; 5],
}

/// What makes a mod's block that of its characters' moves (mod.rs's moves_pack): its characters, and what's in their own packs,
/// left out of it: their models, and the sounds that are their voices.
#[derive(Default)]
pub struct Select {
    pub characters: Vec<Listed>,
    /// their shapes (model/shapes.rs), among its models
    pub shapes: Vec<super::models::Model>,
    pub models: HashSet<String>,
    pub sounds: HashSet<String>,
    /// the songs of Character Select's menu, which the console hasn't: there, but silent
    pub unheard: HashSet<String>,
}

fn list(header: &Header, folder: &str, prelude: &str, scripts: &[(String, String)], assets: &Assets, characters: &[Listed]) -> String {
    let mut out = String::from("/* made by the app of a mod's scripts (netplay/app/src/convert/lua_c.rs) */\n#include \"laotmod.h\"\n\n");
    let select = if characters.is_empty() { "0" } else { "select" };
    for entry in scripts.iter().map(|(_, entry)| entry.as_str()).chain([prelude, "select"].into_iter().take(1 + usize::from(!characters.is_empty()))) {
        writeln!(out, "int {entry} (struct lua_State *L);").unwrap();
    }
    let string = |s: &str| c_string(s.as_bytes());
    let or_null = |s: &Option<String>| s.as_deref().map_or("0".into(), string);
    writeln!(out, "\nstatic const struct laot_Texture textures[] = {{").unwrap();
    for t in &assets.textures {
        let (name, (cw, ch)) = (string(&t.name), t.cell);
        writeln!(out, "  {{ {name}, {}, {}, {}, {}, {}, {cw}, {ch}, {} }},", t.width, t.height, t.w, t.h, t.kind as u8, t.at).unwrap();
    }
    writeln!(out, "  {{ 0 }}\n}};").unwrap();
    writeln!(out, "\nstatic const struct laot_Model models[] = {{").unwrap();
    for (m, at) in &assets.models {
        let (b, geo) = (&m.block, m.geo);
        writeln!(out, "  {{ {}, {at}, {}, {geo}, {}, {}, {} }},", string(&m.name), b.data.len(), b.relocs.len(), b.imports.len(), m.nodes).unwrap();
    }
    writeln!(out, "  {{ 0 }}\n}};").unwrap();
    for (kind, all) in [("collision", &assets.collisions), ("trajectory", &assets.trajectories)] {
        for (i, c) in all.iter().enumerate() {
            let words: Vec<String> = c.words.iter().map(|w| w.to_string()).collect();
            writeln!(out, "\nstatic const short {kind}_{i}[] = {{ {} }};", words.join(", ")).unwrap();
        }
    }
    // (by their names, as the console looks for them)
    let mut lists: Vec<_> = assets.models.iter().enumerate().flat_map(|(i, (m, _))| m.lists.iter().map(move |l| (l, i))).collect();
    lists.sort();
    writeln!(out, "\nstatic const struct laot_List lists[] = {{").unwrap();
    for ((name, at, length), model) in &lists {
        writeln!(out, "  {{ {}, models + {model}, {at}, {length} }},", string(name)).unwrap();
    }
    writeln!(out, "  {{ 0 }}\n}};").unwrap();
    writeln!(out, "\nstatic const struct laot_Collision collisions[] = {{").unwrap();
    for (i, c) in assets.collisions.iter().enumerate() {
        writeln!(out, "  {{ {}, collision_{i} }},", string(&c.name)).unwrap();
    }
    writeln!(out, "  {{ 0 }}\n}};").unwrap();
    writeln!(out, "\nstatic const struct laot_Trajectory trajectories[] = {{").unwrap();
    for (i, t) in assets.trajectories.iter().enumerate() {
        writeln!(out, "  {{ {}, trajectory_{i} }},", string(&t.name)).unwrap();
    }
    writeln!(out, "  {{ 0 }}\n}};").unwrap();
    writeln!(out, "\nstatic const struct laot_Sound sounds[] = {{").unwrap();
    for s in &assets.sounds {
        let (size, rate, book) = s.encoded.as_ref().map_or((0, 0.0, "0".into()), |e| {
            (e.data.len(), e.rate, e.book.iter().map(|n| n.to_string()).collect::<Vec<_>>().join(", "))
        });
        writeln!(out, "  {{ {}, {}, {size}, {}, {rate}, {}, {}, {{ {book} }} }},", string(&s.path), s.at, s.samples, s.file_rate, s.right_at).unwrap();
    }
    writeln!(out, "  {{ 0 }}\n}};").unwrap();
    writeln!(out, "\nstatic const struct laot_Music music[] = {{").unwrap();
    for m in &assets.music {
        writeln!(out, "  {{ {}, {}, {} }},", string(&m.path), m.at, m.size).unwrap();
    }
    writeln!(out, "  {{ 0 }}\n}};").unwrap();
    writeln!(out, "\nstatic const struct laot_Character characters[] = {{").unwrap();
    for c in characters {
        let geos: Vec<String> = c.geos.iter().map(or_null).collect();
        writeln!(out, "  {{ {:#x}u, {}, {}, {}, {{ {} }} }},", c.pack, string(&c.name), c.own, c.moves as u8, geos.join(", ")).unwrap();
    }
    writeln!(out, "  {{ 0 }}\n}};").unwrap();
    write!(
        out,
        "\nconst struct laot_Mod laot_mod = {{\n  {},\n  {},\n  {}, {}, {},\n  {}, {}, {prelude},\n  textures, {}, models, {}, lists, {}, collisions, {}, trajectories, {}, sounds, {},\n  music, {}, {select}, characters, {}, {}, {{\n",
        string(header.name.as_deref().unwrap_or(folder)),
        or_null(&header.description),
        or_null(&header.category),
        or_null(&header.incompatible),
        string(folder),
        !header.unpausable as u8,
        header.ignore_warnings as u8,
        assets.textures.len(),
        assets.models.len(),
        lists.len(),
        assets.collisions.len(),
        assets.trajectories.len(),
        assets.sounds.len(),
        assets.music.len(),
        characters.len(),
        scripts.len()
    )
    .unwrap();
    for (file, entry) in scripts {
        writeln!(out, "    {{ {}, {entry} }},", string(file)).unwrap();
    }
    out + "  }\n};\n"
}

/// coopdx's own Lua (its smlua_constants_autogen.c, which it runs before any mod's), but for its plain constants, which
/// the console has in its cartridge (n64/tools/lua_globals.py, which leaves out the same): its functions, and what it
/// makes with them.
pub fn prelude() -> String {
    let all = constants();
    let (functions, rest) = all.split_once("-- Renamed functions --").unwrap();
    let made = |l: &&str| l.split_once('=').is_some_and(|(_, v)| ["create_read_only_table", "math.", "camera_"].iter().any(|s| v.trim_start().starts_with(s)));
    format!("{functions}\n{}\n", rest.lines().filter(made).collect::<Vec<_>>().join("\n"))
}

/// All of coopdx's own Lua: its C string's text.
fn constants() -> String {
    let c = include_str!("../../../../src/pc/lua/smlua_constants_autogen.c");
    let mut out = String::new();
    for line in c.lines().filter_map(|l| l.strip_prefix('"')?.trim_end_matches(';').strip_suffix('"')) {
        let mut chars = line.chars();
        while let Some(c) = chars.next() {
            out.push(match c {
                '\\' => match chars.next() {
                    Some('n') => '\n',
                    Some('t') => '\t',
                    c => c.unwrap_or('\\'),
                },
                c => c,
            });
        }
    }
    out
}

/// What compiled scripts' C includes: the console's Lua's headers.
const HEADERS: &[(&str, &str)] = &[
    ("laot.h", include_str!("../../../../n64/lua/laot.h")),
    ("laotlib.h", include_str!("../../../../n64/lua/laotlib.h")),
    ("laotmod.h", include_str!("../../../../n64/lua/laotmod.h")),
    ("laottable.h", include_str!("../../../../n64/lua/laottable.h")),
    ("ldebug.h", include_str!("../../../../n64/lua/ldebug.h")),
    ("ldo.h", include_str!("../../../../n64/lua/ldo.h")),
    ("lfunc.h", include_str!("../../../../n64/lua/lfunc.h")),
    ("lgc.h", include_str!("../../../../n64/lua/lgc.h")),
    ("llimits.h", include_str!("../../../../n64/lua/llimits.h")),
    ("lmem.h", include_str!("../../../../n64/lua/lmem.h")),
    ("lobject.h", include_str!("../../../../n64/lua/lobject.h")),
    ("lopcodes.h", include_str!("../../../../n64/lua/lopcodes.h")),
    ("lprefix.h", include_str!("../../../../n64/lua/lprefix.h")),
    ("lstate.h", include_str!("../../../../n64/lua/lstate.h")),
    ("lstring.h", include_str!("../../../../n64/lua/lstring.h")),
    ("ltable.h", include_str!("../../../../n64/lua/ltable.h")),
    ("ltm.h", include_str!("../../../../n64/lua/ltm.h")),
    ("lua.h", include_str!("../../../../n64/lua/lua.h")),
    ("luaconf.h", include_str!("../../../../n64/lua/luaconf.h")),
    ("lvm.h", include_str!("../../../../n64/lua/lvm.h")),
    ("lzio.h", include_str!("../../../../n64/lua/lzio.h")),
];

/// GCC's arguments for them: the console's CPU's code, small, its functions in their order (each one's size is by the next's
/// address: lvm.c's aotattach), calling the runtime by address (n64/lua/laot.h).
const GCC_ARGS: &[&str] = &["-c", "-Os", "-fno-toplevel-reorder", "-G", "0", "-mno-abicalls", "-fno-PIC", "-mlong-calls", "-ffixed-fp", "-mfix4300", "-ffreestanding", "-DLAOT_PACK"];

/// A folder of ours for a while, gone with this.
struct Scratch(PathBuf);

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

/// The scripts of the mod in `source`, its folder named `folder`, compiled by `gcc` (mips-elf-gcc) into one block, in the
/// order coopdx loads them (their paths'); and what was left out of it: a script Lua can't compile isn't loaded, as
/// coopdx doesn't. With `select`, that of its characters' moves.
pub fn mod_block(folder: &str, source: &Source, gcc: &Path, select: Select, mut trajectories: Vec<super::models::Collision>) -> Result<(Paged, Vec<String>), String> {
    let mut issues = vec![];
    let compile = |file: &str, text: &[u8]| {
        mlua::Lua::new().load(text).set_name(format!("={file}")).into_function().map(|f| f.dump(false)).map_err(|e| format!("{file}: {e}"))
    };
    let mut read = vec![("coopdx".to_string(), "prelude".to_string(), luac::read(&compile("coopdx", prelude().as_bytes())?)?)];
    if !select.characters.is_empty() {
        let name = "Character Select";
        read.push((name.into(), "select".into(), luac::read(&compile(name, SELECT.as_bytes())?)?));
    }
    let mut scripts = vec![];
    let (mut names, mut globals) = (HashSet::new(), HashSet::new());
    let mut header = Header::default();
    for (file, raw) in source.scripts()? {
        if file == "main.lua" {
            header = Header::read(&String::from_utf8_lossy(&raw));
        }
        if file.len() >= MAX_PATH {
            return Err(format!("{file}: a path longer than the console's {MAX_PATH} characters"));
        }
        let raw = as_the_console_has_it(raw);
        let bytecode = if file.ends_with(".luac") { Ok(raw) } else { compile(&file, &raw) };
        match bytecode.and_then(|b| luac::read(&b).map_err(|e| format!("{file}: {e}"))) {
            Ok(main) => {
                strings(&main, &mut names);
                globals_got(&main, Some(0), &mut globals);
                let entry = format!("script_{}", scripts.len());
                read.push((file.clone(), entry.clone(), main));
                scripts.push((file, entry));
            }
            Err(e) => issues.push(e),
        }
    }
    if scripts.is_empty() {
        return Err("it has no scripts".into());
    }
    let missing: Vec<&str> = MISSING.lines().filter(|f| globals.contains(f.as_bytes())).collect();
    if !missing.is_empty() {
        issues.push(format!("functions of coopdx's that it uses and the console hasn't yet, which do nothing there: {}", missing.join(", ")));
    }
    let mut draws: Vec<Draws> = read.iter().map(|_| vec![]).collect();
    for ((script, function), assumed) in draws::find(&read.iter().map(|(_, _, main)| main).collect::<Vec<_>>()) {
        draws[script].push((function, assumed));
    }
    let entries: Vec<String> = read.iter().map(|(_, entry, _)| entry.clone()).collect();
    let mut sources: Vec<(String, String)> = vec![];
    let globals = typed::Globals::of(&read.iter().map(|(_, _, main)| main).collect::<Vec<_>>());
    for ((file, entry, main), mut draws) in read.iter().zip(draws) {
        draws.sort_by_key(|(function, _)| *function);
        draws.truncate(MOST_DRAWS);
        sources.push((entry.clone(), script(main, &format!("={file}"), entry, CONSOLE, &draws, &entries, Some((console(), &globals)))));
    }
    let (textures, mut assets, left_out) = super::textures::textures(source);
    issues.extend(left_out);
    let (mut models, collisions, left_out) = super::models::models(source, &names, &select.models);
    issues.extend(left_out);
    models.extend(select.shapes);
    models.sort_by(|a, b| a.name.cmp(&b.name));
    // (shapes the same but for their names once: a body's drawn as it is and as a ghost)
    let (mut asset_imports, mut put) = (vec![], HashMap::new());
    let models = models
        .into_iter()
        .map(|m| {
            let at = *put.entry((m.block.data.clone(), m.block.relocs.clone(), m.block.imports.clone())).or_insert_with(|| m.put(&mut assets, &mut asset_imports));
            (m, at)
        })
        .collect();
    trajectories.sort_by(|a, b| a.name.cmp(&b.name));
    trajectories.dedup_by(|b, a| a.name == b.name); // (coopdx finds the first level's of a name)
    let (sounds, silent) = super::sounds::sounds(source, &select.sounds, &select.unheard, &mut assets);
    issues.extend(silent);
    let (music, unread) = super::sounds::music(source, &mut assets);
    issues.extend(unread);
    let has = Assets { textures, models, collisions, trajectories, sounds, music };
    sources.push(("list".into(), list(&header, folder, "prelude", &scripts, &has, &select.characters)));
    let objects = compiled(&sources, gcc)?;
    let mut name = source.name().unwrap_or_else(|| folder.to_string());
    while name.len() > ROW_NAME {
        name.pop();
    }
    let moves = !select.characters.is_empty();
    Ok((Paged { name, assets, asset_imports, moves, ..super::code::paged(folder, &objects)? }, issues))
}

/// What the console's game has for its mods' typed functions (n64/tools/lua_known.txt), and coopdx's constants.
fn console() -> &'static typed::Known {
    static KNOWN: std::sync::OnceLock<typed::Known> = std::sync::OnceLock::new();
    KNOWN.get_or_init(|| {
        let text = include_str!("../../../../n64/tools/lua_known.txt");
        let script = include_str!("../../../../src/pc/lua/smlua_constants_autogen.c");
        // the number the console has of the two (n64/tools/lua_known.py's fnv)
        let bytes = [text, script].into_iter().flat_map(|t| t.bytes().filter(|b| *b != b'\r'));
        let stamp = bytes.fold(0x811C_9DC5u32, |h, b| (h ^ u32::from(b)).wrapping_mul(0x0100_0193));
        typed::Known::read(text, constant_values(), MISSING.lines().map(String::from).collect(), stamp)
    })
}

/// coopdx's constants' values: its own Lua run, what it calls of coopdx's C nothing.
fn constant_values() -> HashMap<String, Constant> {
    let lua = mlua::Lua::new();
    let globals = lua.globals();
    let before: HashSet<String> = globals.pairs::<String, mlua::Value>().filter_map(|p| Some(p.ok()?.0)).collect();
    lua.load("setmetatable(_G, {__index = function() return function() return 0 end end})").exec().unwrap();
    lua.load(constants()).exec().unwrap();
    let all = globals.pairs::<String, mlua::Value>().filter_map(|p| p.ok()).filter(|(name, _)| !before.contains(name));
    all.filter_map(|(name, v)| match v {
        mlua::Value::Integer(i) => Some((name, Constant::Integer(i))),
        mlua::Value::Number(n) if n.is_finite() => Some((name, Constant::Float(n))),
        _ => None,
    })
    .collect()
}

/// coopdx's functions the console hasn't (n64/tools/lua_functions.txt), a line each.
const MISSING: &str = include_str!(concat!(env!("OUT_DIR"), "/coopdx_functions_missing.txt"));

/// The bytes a pack's row has for a mod's name.
const ROW_NAME: usize = 31;

/// A script's functions that only draw, as many as their prototypes' byte tells apart (lobject.h's aotdraws).
const MOST_DRAWS: usize = 255;

/// The console's SYS_MAX_PATH (src/pc/platform.h), less what coopdx's require puts after a path (".luac").
const MAX_PATH: usize = 120;

#[cfg(test)]
thread_local!(static KEPT: std::cell::RefCell<Option<PathBuf>> = const { std::cell::RefCell::new(None) });

/// C sources, each named, compiled by `gcc`: their objects, as many at a time as there are processors.
fn compiled(sources: &[(String, String)], gcc: &Path) -> Result<Vec<(String, Vec<u8>)>, String> {
    static NEXT: AtomicUsize = AtomicUsize::new(0);
    let dir = Scratch(std::env::temp_dir().join(format!("sm64coopdx-lua-{}-{}", std::process::id(), NEXT.fetch_add(1, Ordering::Relaxed))));
    std::fs::create_dir(&dir.0).map_err(|e| format!("{}: {e}", dir.0.display()))?;
    let write = |name: &str, text: &str| std::fs::write(dir.0.join(name), text).map_err(|e| format!("{name}: {e}"));
    for (name, text) in HEADERS {
        write(name, text)?;
    }
    let one = |(name, c): &(String, String)| {
        write(&format!("{name}.c"), c)?;
        // in the folder, all it reads and writes there: a path's letters (a user's name) may not be GCC's on Windows
        let mut run = Command::new(gcc);
        run.current_dir(&dir.0).envs(["TMPDIR", "TMP", "TEMP"].map(|v| (v, ".")));
        run.args(GCC_ARGS).args(["-I", ".", &format!("{name}.c"), "-o", &format!("{name}.o")]);
        #[cfg(windows)]
        std::os::windows::process::CommandExt::creation_flags(&mut run, 0x0800_0000); // CREATE_NO_WINDOW: no console's
        let run = run.output().map_err(|e| format!("{}: {e}", gcc.display()))?;
        if !run.status.success() {
            return Err(format!("{name}: GCC says {}", String::from_utf8_lossy(&run.stderr)));
        }
        Ok((name.clone(), std::fs::read(dir.0.join(format!("{name}.o"))).map_err(|e| format!("{name}: {e}"))?))
    };
    let next = AtomicUsize::new(0);
    let worker = || {
        let mut done = vec![];
        loop {
            let i = next.fetch_add(1, Ordering::Relaxed);
            let Some(source) = sources.get(i) else { return done };
            done.push((i, one(source)));
        }
    };
    let mut done: Vec<_> = std::thread::scope(|s| {
        let threads = std::thread::available_parallelism().map_or(1, |n| n.get());
        let workers: Vec<_> = (0..threads).map(|_| s.spawn(worker)).collect();
        workers.into_iter().flat_map(|w| w.join().unwrap()).collect()
    });
    done.sort_by_key(|(i, _)| *i);
    #[cfg(test)]
    KEPT.with(|k| {
        if let Some(to) = &*k.borrow() {
            for f in std::fs::read_dir(&dir.0).unwrap().map(|f| f.unwrap().path()) {
                std::fs::copy(&f, to.join(f.file_name().unwrap())).unwrap();
            }
        }
    });
    done.into_iter().map(|(_, object)| object).collect()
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
pub(super) fn c_integer(x: i64) -> String {
    if x == i64::MIN { "(-9223372036854775807LL - 1)".into() } else { format!("{x}LL") }
}

/// Lua's luaO_fb2int: a table's size as NEWTABLE has it ("floating point byte": eeeeexxx).
pub(super) fn fb2int(x: u32) -> u32 {
    if x < 8 { x } else { ((x & 7) + 8) << ((x >> 3) - 1) }
}

/// The instructions of `f` that are jumped to: by jumps and loops, and past the jump after a test.
pub(super) fn targets(f: &Function) -> BTreeSet<usize> {
    let mut targets = BTreeSet::new();
    for (pc, i) in f.code.iter().enumerate() {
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
    targets
}

/// The NEWTABLE at `pc` of one of `tables` into `to`, in the function `name`.
pub(super) fn new_table(tables: &Tables, pc: usize, to: &str, name: &str) -> String {
    match (tables.written.get(&pc), tables.records.get(&pc)) {
        (Some((w, _)), _) if w.numbers => format!("Protect(luaV_aotnumbers(L, {to}, {name}_n{pc}));"),
        (Some(_), _) => format!("Protect(luaV_aotliteral(L, {to}, strs, {name}_n{pc}));"),
        (None, Some(r)) => format!("Protect(luaV_aotrecord(L, {to}, {}, {}));", r.size, r.free),
        (None, None) => unreachable!(),
    }
}

/// `f`'s C, as function `*n` of `script` (then the functions it makes, depth first, as luaV_aotload gives them their
/// code). `env`: which of its upvalues is its script's _ENV. With `forms`, its typed form if it can have one, which goes on
/// in this one when it has to: this is among the others then.
fn function(f: &Function, env: Option<u32>, strings: &Strings, script: &str, n: &mut usize, out: &mut String, forms: &mut Option<Forms>) {
    let me = *n;
    *n += 1;
    let code = &f.code;
    let tables = literals::tables(f, &|s| strings.at(s));
    for (pc, (written, _)) in &tables.written {
        write!(out, "\nstatic const unsigned short {script}_f{me}_n{pc}[] = {{").unwrap();
        for (i, x) in written.words.iter().enumerate() {
            *out += if i % 24 == 0 { "\n  " } else { " " };
            write!(out, "{x},").unwrap();
        }
        *out += "\n};\n";
    }
    // where its typed form goes on in it (a script's own function runs but once)
    let mut resumed = BTreeSet::new();
    let mut name = format!("{script}_f{me}");
    if let Some(forms) = forms.as_mut().filter(|_| me != 0)
        && let Some((c, at)) = typed::function(f, env, &tables, &mut forms.typed, &name)
    {
        *out += &c;
        resumed = at;
        forms.has.insert(me);
        name = format!("{script}_g{me}");
    }
    let mut targets = targets(f);
    targets.extend(&resumed);
    // constant k set into the TValue at `to`
    let set = |to: &str, k: usize| match &f.constants[k] {
        Constant::Nil => format!("setnilvalue({to});"),
        Constant::Boolean(b) => format!("setbvalue({to}, {});", *b as u8),
        Constant::Integer(x) => format!("setivalue({to}, {});", c_integer(*x)),
        Constant::Float(x) => format!("setfltvalue({to}, luaV_aotfloat({:#018x}ULL));", x.to_bits()),
        Constant::String(s) => format!("setsvalue2s(L, {to}, strs[{}]);", strings.at(s)),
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
            Constant::String(s) if s.len() <= MAX_SHORT => Key::Short(strings.at(s)),
            Constant::Integer(i) => Key::Integer(*i),
            _ => Key::Other,
        },
        Rk::Register(_) => Key::Other,
    };
    // t[key] into `to`, and t[key] = value
    let get = |t: &str, x: u32, to: &str| match key(x) {
        Key::Short(s) => format!("Protect(luaV_aotgetstr(L, {t}, strs[{s}], {to}));"),
        Key::Integer(i) => format!("Protect(luaV_aotgetint(L, {t}, {}, {to}));", c_integer(i)),
        Key::Other => {
            let (declare, k) = operand(x, "kc");
            format!("{{ {declare}Protect(luaV_aotget(L, {t}, {k}, {to})); }}")
        }
    };
    let put = |t: &str, x: u32, value: u32| {
        let (declare, v) = operand(value, "kv");
        match key(x) {
            Key::Short(s) => format!("{{ {declare}Protect(luaV_aotsetstr(L, {t}, strs[{s}], {v})); }}"),
            Key::Integer(i) => format!("{{ {declare}Protect(luaV_aotsetint(L, {t}, {}, {v})); }}", c_integer(i)),
            Key::Other => {
                let (declare_k, k) = operand(x, "kk");
                format!("{{ {declare}{declare_k}Protect(luaV_aotset(L, {t}, {k}, {v})); }}")
            }
        }
    };
    let r = |x: u32| format!("base+{x}");
    let mut c = String::new();
    for (pc, &i) in code.iter().enumerate() {
        if tables.has(pc) {
            continue;
        }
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
            Op::GetTabUp => match global(f, env, i) {
                Some(s) => format!("Protect(luaV_aotglobal(L, cl->upvals[{b}]->v, strs + {}, {}));", strings.at(s), r(a)),
                None => get(&format!("cl->upvals[{b}]->v"), cc, &r(a)),
            },
            Op::GetTable => get(&r(b), cc, &r(a)),
            Op::SetTabUp => put(&format!("cl->upvals[{a}]->v"), b, cc),
            Op::SetUpval => format!("{{ UpVal *uv = cl->upvals[{b}]; setobj(L, uv->v, {}); luaC_upvalbarrier(L, uv); }}", r(a)),
            Op::SetTable => match (tables.puts.get(&pc), key(b)) {
                (Some(at), Key::Short(s)) => {
                    let (declare, v) = operand(cc, "kv");
                    format!("{{ {declare}luaV_aotput(L, {}, {at}, strs[{s}], {v}); }}", r(a))
                }
                _ => put(&r(a), b, cc),
            },
            Op::NewTable if tables.written.contains_key(&pc) || tables.records.contains_key(&pc) => new_table(&tables, pc, &r(a), &format!("{script}_f{me}")),
            Op::NewTable => format!("Protect(luaV_aotnewtable(L, {}, {}, {}));", r(a), fb2int(b), fb2int(cc)),
            Op::SelfOp => {
                let (_, (declare, rc)) = rk_bc();
                let (declare, key) = match rk(cc) {
                    Rk::Constant(k) => match &f.constants[k as usize] {
                        Constant::String(s) => (String::new(), format!("strs[{}]", strings.at(s))),
                        _ => (declare, format!("tsvalue({rc})")),
                    },
                    Rk::Register(_) => (declare, format!("tsvalue({rc})")),
                };
                format!("{{ {declare}Protect(luaV_aotself(L, {}, {}, {key})); }}", r(a), r(b))
            }
            Op::Add | Op::Sub | Op::Mul | Op::Div | Op::Mod | Op::IDiv | Op::Pow | Op::BAnd | Op::BOr | Op::BXor | Op::Shl | Op::Shr => {
                let ((db, rb), (dc, rc)) = rk_bc();
                let op = match i.op() {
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
                format!("{{ {db}{dc}Protect(luaV_aot{op}(L, {}, {rb}, {rc})); }}", r(a))
            }
            Op::Unm => format!("Protect(luaV_aotunm(L, {}, {}));", r(a), r(b)),
            Op::BNot => format!("Protect(luaV_aotbnot(L, {}, {}));", r(a), r(b)),
            Op::Not => format!("{{ int res = l_isfalse({}); setbvalue({}, res); }}", r(b), r(a)),
            Op::Len => format!("Protect(luaV_objlen(L, {}, {}));", r(a), r(b)),
            Op::Concat => format!("Protect(luaV_aotconcat(L, {a}, {b}, {cc}));"),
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
            Op::ForLoop => format!("if (luaV_aotforloop(L, {})) goto L{};", r(a), jump(pc)),
            Op::ForPrep => format!("luaV_forprep(L, {});\n  goto L{};", r(a), jump(pc)),
            Op::TForCall => format!("Protect(luaV_aottforcall(L, {}, {cc}));", r(a)),
            Op::TForLoop => format!("{{ StkId ra = {}; if (!ttisnil(ra + 1)) {{ setobjs2s(L, ra, ra + 1); goto L{}; }} }}", r(a), jump(pc)),
            Op::SetList => format!("luaV_setlist(L, ci, {}, {b}, {});", r(a), if cc != 0 { cc } else { extra() }),
            Op::Closure => format!("Protect(luaV_closure(L, cl, {}, base, {}));", i.bx(), r(a)),
            Op::VarArg => format!("luaV_vararg(L, ci, {a}, {b});\n  base = ci->u.l.base;"),
            Op::ExtraArg => String::new(),
        };
        if !s.is_empty() {
            writeln!(c, "  {s}").unwrap();
        }
    }
    let mut start = String::new();
    if me == 0 && forms.is_some() {
        start += "  luaV_aotstart(L, cl);\n";
    }
    if !resumed.is_empty() {
        start += "  if (ci->u.l.savedpc != NULL) {\n    int pc = (int)(size_t)ci->u.l.savedpc;\n    ci->u.l.savedpc = NULL;\n    switch (pc) {";
        resumed.iter().filter(|pc| **pc != 0).for_each(|pc| write!(start, " case {pc}: goto L{pc};").unwrap());
        start += " }\n  }\n";
    }
    let to = match forms {
        Some(forms) if !resumed.is_empty() => &mut forms.others,
        _ => &mut *out,
    };
    writeln!(
        to,
        "\n/* lines {}-{} */\nvoid {name} (lua_State *L, CallInfo *ci) {{\n  \
         LClosure *cl = clLvalue(ci->func);\n  StkId base = ci->u.l.base;\n  \
         TString **strs = (TString **)cl->p->k;\n  (void)strs;\n{start}{c}}}",
        f.line_defined,
        f.last_line_defined
    )
    .unwrap();
    let own = forms.as_ref().map_or(vec![], |forms| forms.typed.objects.clone());
    for g in &f.functions {
        if let Some(forms) = forms {
            forms.typed.objects = typed::objects(f, env, &own, g, forms.typed.known);
        }
        function(g, env_of(g, env), strings, script, n, out, forms);
    }
}

#[cfg(all(test, unix))]
pub(super) mod tests {
    use super::*;

    /// Lua programs of ours, each instruction's every way in them (constant folding kept out by locals).
    const PROGRAMS: &[&str] = &[
        // integers as strings (lobject.c's integer2str), about its powers of 10 and the ends of 32 and 64 bits
        r#"
        for _, i in ipairs({ 0, 9, 10, 99, 100, 1234567890, 4294967295, 4294967296, 42949672950, 10000000000, 99999999999, math.maxinteger }) do
          print(i, -i, i .. "", ~i)
        end
        print(math.mininteger)
        "#,
        // arrays with one element left, when a name comes: it's in the nodes from then on, and no array is
        r#"
        for n = 2, 40 do
          for left = 1, n do
            local t = {}
            for i = 1, n do t[i] = i * 11 end
            for i = 1, n do if i ~= left then t[i] = nil end end
            t.name = "one"
            local all = 0
            for _ in pairs(t) do all = all + 1 end
            if t[left] ~= left * 11 or t.name ~= "one" or all ~= 2 then print("wrong", n, left, t[left], t.name, all) end
          end
        end
        local few = { 11, 22, 33, 44 }
        few[1], few[2], few[4] = nil, nil, nil
        few.x = 1
        print(few[1], few[2], few[3], few[4], few.x)
        "#,
        // its globals, each looked for where it was found last (luaV_aotglobal): in _ENV, then in what its metatable has
        r#"
        local base = { a = 1, b = 2 }
        setmetatable(_ENV, { __index = base })
        local function get() return a, b, c, late end
        local function say(...) print(..., get()) print(get()) end
        say("both") base.a = 10 say("the other's changed") a = 5 say("one of its own over it") a = nil say("gone again")
        base.c = 3 say("one more there") c = 4 say("and over that") c = nil base.c = nil say("neither") c = 6 say("again")
        for i = 1, 100 do _ENV["g" .. i] = i end say("moved") print(g1, g50, g100, g101)
        for i = 1, 100 do base["h" .. i] = -i end say("moved there") print(h1, h50, h100, h101)
        base.b = nil say("without b") base.b = 7 say("with it")
        rawset(base, "late", 1) say("late") rawset(_ENV, "late", 2) say("later") late = false say("false") late = nil say("the first")
        for i = 1, 300 do base[i] = i _ENV[i] = -i end say("numbers too") print(#base, base[300], _ENV[300])
        setmetatable(_ENV, { __index = { a = "another" } }) say("another table")
        setmetatable(_ENV, { __index = setmetatable({ b = "near" }, { __index = { a = "far", b = "farther" } }) }) say("two deep")
        setmetatable(_ENV, { __index = function(t, k) return k .. "?" end }) say("a function") a = 1 say("over it")
        setmetatable(_ENV, nil) say("none")
        do
            local _ENV = { print = print, a = "its own" }
            local function inner() return a, b end
            print(inner()) b = 1 print(inner()) a = nil print(inner())
        end
        local function shared() count = (count or 0) + 1 return count end
        for i = 1, 5 do shared() end print(count, shared()) count = nil print(count, shared())
        collectgarbage() say("collected")
        "#,
        // a global that's come to have a value nearer than where it was found, two tables away, and that another _ENV gets, which isn't this one's
        r#"
        local print, setmetatable, rawset = print, setmetatable, rawset
        local far = { a = "far", b = "far" }
        local mid = setmetatable({ b = "mid" }, { __index = far })
        setmetatable(_ENV, { __index = mid })
        local function get() return a, b, c, d end
        print(get()) mid.a = "nearer" print(get()) a = "own" print(get()) mid.a = nil print(get()) a = nil print(get()) far.a = nil print(get())
        mid.a = "again" print(get()) far.a = "behind it" print(get()) mid.a = nil print(get())
        far.c = 1 print(get()) mid.c = 2 print(get()) c = 3 print(get()) c = nil print(get()) mid.c = nil print(get()) far.c = nil print(get())
        rawset(mid, "d", 4) print(get()) rawset(far, "d", 5) print(get()) rawset(mid, "d", nil) print(get())
        local one, other = {}, {}
        local function get() return e, f end
        _ENV = one print(get()) _ENV = other print(g, get()) _ENV = one print(get())
        other.e = "the other's" print(get()) other.f = 1 print(get(), other.e, other.f) one.e = "its own" print(get()) one.e = nil print(get())
        _ENV = other print(get()) other.e = nil print(get()) _ENV = one print(get())"#,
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
        // lists of whole numbers written out, which stay in the cartridge till they're looked into (n64/lua/ltable.h), each way of it first
        r##"
        local function sorted(t)
            local s = {}
            for k, v in pairs(t) do s[#s + 1] = tostring(k) .. "=" .. tostring(v) end
            table.sort(s)
            return #s .. ": " .. table.concat(s, " ")
        end
        local function ways(new)
            local n = #new()
            print(n, rawlen(new()), new()[1], new()[n], new()[n + 1], new()[0], new()[-1], new()[2.0], new()[2.5], new()["1"], new().x, new()[true])
            print(sorted(new()), next(new()), next(new(), 1), next(new(), n), select("#", table.unpack(new())), table.concat(new(), ","))
            local i = 0
            for k, v in pairs(new()) do i = i + 1 if k ~= i or v ~= new()[i] then print("not in order", k, v) end end
            for k, v in ipairs(new()) do i = i - 1 end
            print(i, rawget(new(), 3), rawequal(new(), new()), setmetatable({}, { __index = new() })[4], #setmetatable({}, { __len = new }) == nil)
            local first = {
                function(t) t[1] = "one" end, function(t) t[n] = nil end, function(t) t[n + 1] = "one more" end, function(t) t[n + 10] = "further" end,
                function(t) t[0] = "none" end, function(t) t.x = "a name" end, function(t) t.x = nil end, function(t) t[2.0] = 2.5 t[2.5] = 2 end,
                function(t) rawset(t, "y", 1) rawset(t, 2, "two") end, function(t) table.insert(t, "last") end, function(t) table.insert(t, 1, "first") end,
                function(t) print(table.remove(t), table.remove(t, 1), #t) end, function(t) table.sort(t) end, function(t) table.move(t, 1, 3, 2) end,
                function(t) print(sorted(table.move(t, 1, 3, 2, {}))) end, function(t) t[#t + 1] = #t end, function(t) collectgarbage() end,
                function(t)
                    setmetatable(t, { __index = function(_, k) return "no " .. tostring(k) end, __newindex = function(t, k, v) rawset(t, k, v .. "!") end })
                    print(t[1], t[n], t[n + 1], t.x, #t)
                    t[1] = "there" t[n + 1] = "new" t.z = "z"
                end,
            }
            for i, change in ipairs(first) do
                local t, other = new(), new()
                change(t)
                collectgarbage("step")
                print(i, #t, sorted(t), #other, other[n])
            end
        end
        ways(function() return { 3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9, 3, 65535, 0x8000 } end)
        ways(function() return { -3, 1, -4, 1, -5, 9, -2, 6, -5, 3, -5, 8, -9, 7, -9, 3, -32768, 32767 } end)
        ways(function() return { 3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9, -3, 65535, 65536, 70000, -70000, 1 << 40, math.mininteger } end)
        local function three() return 7, 8, 9 end
        ways(function() return { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, three() } end)
        ways(function() return { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, x = 5 } end)
        ways(function() return { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16.0, 17 } end)
        ways(function() return { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, nil } end)
        local function fifty(...) return { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 1, 2, 3, 4, 5, 6, 7, 8, 9, 20, 1, 2, 3, 4, 5, 6, 7, 8, 9, 30, 1, 2, 3, 4, 5, 6, 7, 8, 9, 40, 1, 2, 3, 4, 5, 6, 7, 8, 9, 50, ... } end
        ways(function() return { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 1, 2, 3, 4, 5, 6, 7, 8, 9, 20, 1, 2, 3, 4, 5, 6, 7, 8, 9, 30, 1, 2, 3, 4, 5, 6, 7, 8, 9, 40, 1, 2, 3, 4, 5, 6, 7, 8, 9, 50 } end)
        ways(fifty) ways(function() return fifty("fifty-one") end) ways(function() return fifty(51, 52, 53) end)
        local function after(t, x, y) return #t, x, y, t[50] end
        print(after({ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 1, 2, 3, 4, 5, 6, 7, 8, 9, 20, 1, 2, 3, 4, 5, 6, 7, 8, 9, 30, 1, 2, 3, 4, 5, 6, 7, 8, 9, 40, 1, 2, 3, 4, 5, 6, 7, 8, 9, 50 }, 51, 52))
        for turn = 1, 2 do
            local t = turn == 1 and { 9, 8, 7, 6, 5, 4, 3, 2, 1, 9, 8, 7, 6, 5, 4, 3, 2, 1 } or { 1, 2, 3, 4, 5, 6, 7, 8, 9, 1, 2, 3, 4, 5, 6, 7, 8, 9 }
            local sum = 0
            for i = 1, #t do sum = sum * 3 + t[i] end
            print(sum, #{ t, { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 }, t })
        end"##,
        // tables whose names are known, made with their places (literals.rs): each as Lua makes it, in the order that the same is in made one name
        // after another (a jump in its first value has it made so), then and with names after those
        r##"
        local yes = true
        local function all(t)
            local s = {}
            for k, v in pairs(t) do s[#s + 1] = tostring(k) .. "=" .. (math.type(v) or type(v)) .. " " .. (type(v) == "table" and #v or type(v) == "function" and "f" or tostring(v)) end
            table.sort(s)
            return table.concat(s, ", ")
        end
        local function order(t)
            local s = {}
            for k in pairs(t) do s[#s + 1] = tostring(k) end
            return table.concat(s, " ")
        end
        local function same(a, b)
            local s = { order(a) == order(b), all(a) == all(b) }
            for i = 1, 40 do a["n" .. i] = i b["n" .. i] = i s[1] = s[1] and order(a) == order(b) end
            print(s[1], s[2])
        end
        local function vec(x, y, z) return { x = x, y = y, z = z } end
        print(all(vec(1, 2, 3)), all(vec(1.5, "a", {})), all(vec(1, nil, 3)), all(vec(nil, nil, nil)), next(vec()))
        same(vec(1, 2, 3), { x = yes and 1, y = 2, z = 3 })
        local function matrix(c, s)
            return { m00 = c, m01 = 0, m02 = -s, m03 = 0, m10 = 0, m11 = 1, m12 = 0, m13 = 0, m20 = s, m21 = 0, m22 = c, m23 = 0, m30 = 0, m31 = 0, m32 = 0, m33 = 1 }
        end
        print(all(matrix(0.5, 0.25)))
        same(matrix(1, 2), { m00 = yes and 1, m01 = 0, m02 = -2, m03 = 0, m10 = 0, m11 = 1, m12 = 0, m13 = 0, m20 = 2, m21 = 0, m22 = 1, m23 = 0, m30 = 0, m31 = 0, m32 = 0, m33 = 1 })
        local m = matrix(1, 2)
        m.m00, m.more, m.m33 = 7, 8, nil
        for i = 1, 20 do m["k" .. i] = i end
        print(all(m), m.m22, m.m12, m.more)
        local function some(a, b, c)
            return { one = a, two = b and c or a, three = not a, four = #tostring(c), five = a == b, six = vec(a, b, c), seven = function() return a end, eight = c }
        end
        local s = some(1, 2, 3) print(s.one, s.two, s.three, s.four, s.five, all(s.six), s.seven(), s.eight, all(s))
        s = some(false, false, nil) print(s.one, s.two, s.three, s.four, s.five, s.six.x, s.seven(), s.eight)
        same(some(1, 2, 3), { one = yes and 1, two = 3, three = false, four = 1, five = false, six = {}, seven = print, eight = 3 })
        local function own(n) local t = { a = n, b = n } t.c = t t.d = { t = t, n = n } return t.c.d.t.b, t.d.n end
        print(own(5))
        local function late(n) local t = { a = n } t.b = n + 1 t.c = n + 2 t.a = n + 3 t.d = t.a t.e = "e" t.f = "f" t.g = "g" t.h = "h" t.i = "i" return t end
        print(all(late(1)))
        local kept = {}
        for i = 1, 300 do
            local t = { id = i, name = "n" .. i, pos = vec(i, i * 2, i / 3), sub = { i = i, text = tostring(i) .. "!" } }
            kept[i % 7] = t
            if i % 50 == 0 then collectgarbage("step", 10) print(t.name, t.pos.z, t.sub.text, kept[(i + 3) % 7] and kept[(i + 3) % 7].sub.text) end
        end
        print(pcall(function() local t = { a = 1, b = nil + 1, c = 3 } return t end))
        local function names(a) return { ab = a, ba = a, Ab = a, bA = a, a1 = a, a2 = a, a3 = a, b1 = a, b2 = a, b3 = a, c1 = a, c2 = a, c3 = a, longer_name_than_most = a, x = a, y = a, z = a, w = a } end
        print(all(names(3)))
        same(names(3), { ab = yes and 3, ba = 3, Ab = 3, bA = 3, a1 = 3, a2 = 3, a3 = 3, b1 = 3, b2 = 3, b3 = 3, c1 = 3, c2 = 3, c3 = 3, longer_name_than_most = 3, x = 3, y = 3, z = 3, w = 3 })
        local function objects(a, ...) local t = { n = select("#", ...), first = (...), a = a, ... } return #t, t.n, t.first, t.a end
        print(objects(1, 2, 3))
        local meta = { __index = function(_, k) return "meta " .. k end, __add = function(a, b) return a.n + b.n end, __eq = function() return true end }
        local a, b = setmetatable({ n = 1 }, meta), setmetatable({ n = 2 }, meta) print(a + b, a == b, a.other, rawget(a, "other"))
        local function vector(x) return setmetatable({ n = x }, { __add = function(a, b) return vector_of(a.n + b.n) end, __tostring = function(v) return "v" .. v.n end }) end
        function vector_of(x) return vector(x) end
        print(tostring(vector(1) + vector(2) + vector(3)))"##,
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
        // the console's string.sub and pattern search have ways of their own round Lua's (n64/lua/lstrlib.c)
        r##"local s = "abcdef"
for i = -8, 8 do
    local t = {}
    for j = -8, 8 do t[#t + 1] = s:sub(i, j) end
    print(i, table.concat(t, ","), s:sub(i))
end
print((""):sub(1), (""):sub(-1), (""):sub(0, 0), ("x"):sub("1", 1.0), string.sub(12345, 2, 3), pcall(string.sub, "x"), pcall(string.sub, "x", {}))
print(s:sub(math.maxinteger), s:sub(math.mininteger, math.maxinteger), s:sub(2, math.mininteger))
local text = "a\\#ff0000\\red\\#00FF00\\green\\#12\\ $5.00 (x) [y] ^z% --"
for _, p in ipairs({ "\\#(%x%x)(%x%x)(%x%x)\\", "\\#%x+\\", "(\\)", "((\\)#)", "()\\", "\\*#", "\\?g", "\\-r", "\\+#", "%$%d", "$5", "%(x%)",
    "(%()x", "%[(%a)%]", "%^z", "^a", "^z", "%%", "%-%-$", "-", "--", "q", "q*", "%%?x", "[r]ed", ".00", "%b()", "%f[%a]%a+", "" }) do
    print(p, text:find(p))
    print(text:match(p), text:find(p, 12), text:find(p, -5), text:find(p, #text + 1), text:find(p, #text + 2))
    print(select(2, text:gsub(p, "")), text:find(p, 1, true))
end
for _, p in ipairs({ "(.-)\\#(%x%x%x%x%x%x)\\(.*)", "(.-)\\", ".-(\\)#(.-)\\", "a.-d", "%a-%s", "(%a-)%$", "x-", "-(.-)-", ".-%d%d", "(.-)%-(.-)$", "^(.-)e", "(.-)(.-)#",
    "[^r]-e", "%a-()#", ".-$", "(%a-)()", ".-z%%", "%-.-%-" }) do
    print(p, text:match(p))
    print(text:find(p, 10), ("-a--b-"):match(p), (""):match(p), text:gsub(p, "<%0>", 2))
end
for _, p in ipairs({ "(z)", "(x)", "z+", "x+", "z$", "(z)$", "x[y]", "()z", "(y)z", "y.$", "z()" }) do
    print(p, ("xyz"):find(p), ("xyz"):match(p), ("xyz"):find(p, 3), ("zxyzz"):find(p, 2), ("x"):find(p), ("z"):find(p), (""):find(p))
end
print(("a\0b\0c"):find("\0(.)"), ("a\0b"):find("b"), ("a.b"):find("%.", 3), pcall(string.find, "aa", "a%"), pcall(string.find, "bb", "a%"), pcall(string.find, "aa", "(a"))"##,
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
for _, x in ipairs({ 0.5, 1.5, 2.5, 0.125, 0.375, 1 / 30, 29 / 30, 59.995, 59.9949999, 0.0005, 0.00048828125, 0.0004, 0.004999, 99.995, 1234567.8915, 2147483647.9995, 2147483648.5, 0.9995, 1.0005, 0.0009765625 }) do
  print(("%.0f %.1f %.2f %.3f %.4f %7.2f %+.1f"):format(x, x, x, x, x, x, -x))
end
for i = 1, 400 do local x = i * i / 30 + i / 7 print(("%.2f %.3f %.1f"):format(x, x / 64, x * 1000)) end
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

    /// Those, and a table of more than 511 SETLIST's (an EXTRAARG's), its NEWTABLE's sizes past a byte: of whole numbers, and not.
    fn programs() -> Vec<String> {
        let mut all: Vec<String> = PROGRAMS.iter().map(|s| s.to_string()).collect();
        all.extend(CONSTANTS.map(|tables| format!("{WAYS}{tables}")));
        for first in ["1", "1.5"] {
            all.push(format!("local t = {{{first}, {}}}\nprint(#t, t[1], t[2], t[26001], t[26002])", "1,".repeat(26000)));
        }
        all
    }

    /// Tables of constants, which stay in the cartridge till they're looked into, those in them too (literals.rs), and some that don't: what's in
    /// each, each way of it first, and the order it's in, which is the one of the same table made one name after another (`plain`: a jump in its
    /// first value has it made so), then and with names after those. (Several programs: a console's frame may take 3 seconds.)
    const WAYS: &str = r##"
        local yes = true
        local function show(v)
            if type(v) ~= "table" then return (math.type(v) or type(v)) .. " " .. tostring(v) end
            local s = {}
            for k, x in pairs(v) do s[#s + 1] = (math.type(k) or type(k)) .. " " .. tostring(k) .. "=" .. show_in(x) end
            table.sort(s)
            return "{" .. table.concat(s, ", ") .. "}"
        end
        function show_in(v) return show(v) end
        local function order(t)
            local s = {}
            for k in pairs(t) do s[#s + 1] = tostring(k) end
            return table.concat(s, " ")
        end
        local function same(new, plain)
            local a, b = new(), plain()
            local s = { order(a) == order(b), show(a) == show(b), #a == #b }
            for i = 1, 40 do a["n" .. i] = i b["n" .. i] = i s[1] = s[1] and order(a) == order(b) end
            for k in pairs(plain()) do
                a, b = new(), plain() a[k] = nil b[k] = nil a.new = 1 b.new = 1 a[k] = 2 b[k] = 2
                s[#s + 1] = order(a) == order(b)
            end
            for i, x in ipairs(s) do if not x then print("not the same", i) end end
            print("the same", #s)
        end
        local function ways(new, plain)
            local keys = {}
            for k in pairs(new()) do keys[#keys + 1] = k end
            table.sort(keys, function(a, b) return tostring(a) < tostring(b) end)
            print(show(new()), #new(), rawlen(new()), next(new()) ~= nil, rawequal(new(), new()))
            for _, k in ipairs(keys) do
                local t = new()
                local had, whole, own = show(t[k]), #show(t), show(rawget(new(), k))
                t = new() t[k] = "other" local set, is = #show(t), t[k]
                t = new() t[k] = nil local without, gone = #show(t), t[k]
                t = new() rawset(t, k, 5)
                local n = 0 for _ in next, new(), nil do n = n + 1 end
                print(k, had, whole, own == had, #new(), set, is, without, gone, #show(t), n, (pcall(next, new(), k)))
            end
            print(show(new().absent), show(new()[0]), show(new()[1]), show(new()[2.0]), show(new()[2.5]), show(new()[true]), show(new()[print]), show(new()["a name that is longer than forty bytes, which are kept otherwise"]), rawget(new(), "absent"))
            local first = {
                function(t) t.new = 1 end, function(t) t[1] = "one" end, function(t) t[#t + 1] = "last" end, function(t) t[100] = "far" end, function(t) t[true] = 1 end,
                function(t) t.new = nil end, function(t) table.insert(t, "in") end, function(t) print(show(table.remove(t))) end, function(t) collectgarbage() end,
                function(t) for i = 1, 40 do t["n" .. i] = i end end, function(t) for i = 1, 40 do t[i] = i end end, function(t) print(select("#", table.unpack(t))) end,
                function(t) setmetatable(t, { __index = function(_, k) return "no " .. tostring(k) end }) print(t.absent, show(t[77])) end,
                function(t) setmetatable(t, { __newindex = function(t, k, v) rawset(t, k, v .. "!") end }) t.absent = "a" end,
                function(t) local o = setmetatable({}, { __index = t }) local s = "" for _, k in ipairs(keys) do s = s .. show(o[k]) end print(#s) end,
            }
            for i, change in ipairs(first) do
                local t, other = new(), new()
                change(t)
                collectgarbage("step")
                print(i, #t, #show(t), #show(other))
            end
            if plain then same(new, plain) end
        end
"##;
    const CONSTANTS: [&str; 5] = [
        r##"
        ways(function() return { [0] = { r = 114, g = 215, b = 238 }, [1] = { r = 0, g = 123, b = 210 }, [2] = { r = 255, g = 255, b = 255 }, [7] = { r = 255, g = 39, b = 31 } } end,
             function() return { [0] = yes and { r = 114, g = 215, b = 238 } or 0, [1] = { r = 0, g = 123, b = 210 }, [2] = { r = 255, g = 255, b = 255 }, [7] = { r = 255, g = 39, b = 31 } } end)
        ways(function() return { { x = 1, y = -2, z = 3.5 }, { x = 0, y = 0, z = 0 }, { 1, 2, 3 }, {}, { {}, { a = {} } } } end)
        ways(function() return { a = 1, b = -1, c = 32767, d = 32768, e = -32768, f = -32769, g = 2147483647, h = -2147483648, i = 0.5, j = -0.0, k = 1e300, l = 1/3 } end,
             function() return { a = yes and 1 or 0, b = -1, c = 32767, d = 32768, e = -32768, f = -32769, g = 2147483647, h = -2147483648, i = 0.5, j = -0.0, k = 1e300, l = 1/3 } end)
"##,
        r##"
        ways(function() return { on = true, off = false, name = "text", other = "", nested = { on = true, list = { "a", "b", "c" }, deep = { deeper = { deepest = "yes" } } }, [-5] = "minus", [70000] = "large" } end,
             function() return { on = yes and true, off = false, name = "text", other = "", nested = { on = true, list = { "a", "b", "c" }, deep = { deeper = { deepest = "yes" } } }, [-5] = "minus", [70000] = "large" } end)
        ways(function() return { big = 1 << 40, a = 1, b = 2, c = 3, d = 4, e = 5, f = 6, g = 7, h = 8 } end, function() return { big = yes and 1 << 40, a = 1, b = 2, c = 3, d = 4, e = 5, f = 6, g = 7, h = 8 } end)
        ways(function() return { a = 1, b = 2, c = 3, d = "a text that is longer than forty bytes, which are kept otherwise", e = 5, f = 6, g = 7, h = 8, i = 9 } end)
"##,
        r##"
        ways(function() return { a = 1, b = 2, c = 3, d = nil, e = 5, f = 6, g = 7, h = 8, i = 9 } end) -- (a nil's place Lua gives to another)
        ways(function() return { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 } end)
        ways(function() return { list = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, -16, 17 }, large = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 60000, 17 }, few = { 1, 2 }, far = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 70000 } } end)
"##,
        r##"
        ways(function() return { "a", "b", "c", x = "d", y = "e", "f", "g", "h", "i", "j", [20] = "k", "l" } end, function() return { yes and "a", "b", "c", x = "d", y = "e", "f", "g", "h", "i", "j", [20] = "k", "l" } end)
        ways(function() return { [1] = "one", [2] = "two", "first", a = 1, b = 2, c = 3, d = 4, e = 5 } end)
        ways(function() return { a = 1, b = 2, a = 3, c = 4, d = 5, e = 6, f = 7, g = 8, h = 9 } end, function() return { a = yes and 1, b = 2, a = 3, c = 4, d = 5, e = 6, f = 7, g = 8, h = 9 } end)
"##,
        r##"
        ways(function() local t = { a = 1, b = 2, c = 3, d = 4, e = 5, f = 6, g = 7, h = 8 } t.i = 9 t.j = { 10 } t.a = 11 return t end,
             function() local t = { a = yes and 1, b = 2, c = 3, d = 4, e = 5, f = 6, g = 7, h = 8 } t.i = 9 t.j = { 10 } t.a = 11 return t end)
        ways(function() local t, u = { a = { 1 }, b = { 2 } }, { c = { 3 }, d = { 4 } } t.a[2] = u u.c.e = t.b return u end)
        ways(function() return { ["not a name"] = { 1 }, [""] = { 2 }, ["\0"] = { 3 }, ["ü"] = { 4 }, end_ = { 5 } } end)
        local sum = 0
        for turn = 1, 3 do
            local colors = { [0] = { r = 1, g = 2, b = 3 }, { r = 4, g = 5, b = 6 }, { r = 7, g = 8, b = 9 }, { r = 10, g = 11, b = 12 } }
            for i = 0, 3 do sum = sum * 2 + colors[i].r - colors[i].g * colors[i].b colors[i].r = sum end
            local which = turn == 2 and { a = { 1 }, b = { 2 } } or { a = { 3 }, b = { 4 } }
            sum = sum + which.a[1] * which.b[1]
        end
        print(sum)
        local names = { "x", "y", "z" }
        local v = { x = { 1 }, y = { 2 }, z = { 3 } }
        for i, n in ipairs(names) do v[n][2] = i end
        print(show(v))
        local class = { __index = { a = { 1 }, b = "in the class" }, __name = "Class" }
        local o = setmetatable({ c = 1 }, class) print(o.b, o.c, o.a[1], o.d, getmetatable(o) == class)
        local called = { __call = false, __len = false, x = { 1 } }
        print(pcall(function() return setmetatable({}, called)() end))
"##,
    ];

    /// What Lua (the app's, mlua's 5.3) prints running `source`, and its error if it ends in one.
    pub fn lua(source: &str) -> String {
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
        run.call(own(&lua, source)).unwrap()
    }

    /// `source`'s function, its globals a table of its own, as coopdx gives a mod's scripts, _G's behind it.
    pub fn own(lua: &mlua::Lua, source: &str) -> mlua::Function {
        let f = lua.load(source).set_name("=test").into_function().unwrap();
        f.set_environment(lua.load("setmetatable({}, { __index = _G })").eval().unwrap()).unwrap();
        f
    }

    /// Program `i`, `source`, made C for `target`, its entry aot_i.
    fn c_of(source: &str, i: usize, target: Target) -> String {
        let bytecode = mlua::Lua::new().load(source).set_name("=test").into_function().unwrap().dump(false);
        script(&luac::read(&bytecode).unwrap(), "=test", &format!("aot_{i}"), target, &vec![], &[], None)
    }

    pub const HERE: Target = Target { big_endian: cfg!(target_endian = "big"), size_t: std::mem::size_of::<usize>() };

    /// The console's half of what typed functions need (n64/lua/lvm.h), here without a game.
    const NO_GAME: &str = "#include \"laot.h\"\nconst void *const gN64LuaNatives[] = { 0 };\nconst unsigned int gN64LuaNativeCount = 0, gN64LuaKnown = 0;\n\
        int luaV_aotcoopdxs (const TValue *v, const char *name, const lua_AotGranted *g) { return 0; }\n\
        void luaV_aotgiveup (Proto *p, lua_AotFunction other, unsigned int size) { p->aot = other; }\nstatic void game (lua_State *L) { }\n";

    /// What `programs` compiled here print, each run by the console's Lua (n64/lua) built for this machine.
    fn printed(programs: &[String]) -> Vec<String> {
        run(NO_GAME, &programs.iter().enumerate().map(|(i, p)| c_of(p, i, HERE)).collect::<Vec<_>>(), &["-O1"])
    }

    /// What scripts' C prints, `game` (C too) giving Lua's state what it has of its own (its function `game`), all of it
    /// and the console's Lua compiled with `args`.
    pub fn run(game: &str, scripts: &[String], args: &[&str]) -> Vec<String> {
        static NEXT: AtomicUsize = AtomicUsize::new(0);
        let dir = std::env::temp_dir().join(format!("lua_c-{}-{}", std::process::id(), NEXT.fetch_add(1, Ordering::Relaxed)));
        std::fs::create_dir_all(&dir).unwrap();
        let mut main = format!("{game}\n#include <stdio.h>\n#include \"lauxlib.h\"\n#include \"lualib.h\"\n");
        let mut files = vec![];
        for (i, c) in scripts.iter().enumerate() {
            files.push(dir.join(format!("aot_{i}.c")));
            std::fs::write(&files[i], c).unwrap();
            main += &format!("int aot_{i} (lua_State *L);\n");
        }
        main += "static int (*const scripts[])(lua_State *L) = {";
        main += &(0..scripts.len()).map(|i| format!("aot_{i}")).collect::<Vec<_>>().join(", ");
        // (its globals as `own` has them)
        main += "};\nstatic void own (lua_State *L) { lua_newtable(L); lua_newtable(L); lua_pushglobaltable(L); lua_setfield(L, -2, \"__index\"); \
                 lua_setmetatable(L, -2); lua_setupvalue(L, -2, 1); }\n";
        main += &format!(
            "int main (void) {{\n  int i;\n  for (i = 0; i < {}; i++) {{\n    lua_State *L = luaL_newstate();\n    \
             luaL_requiref(L, \"_G\", luaopen_base, 1);\n    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);\n    \
             luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);\n    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);\n    \
             luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);\n    game(L);\n    lua_settop(L, 0);\n    printf(\"== %d\\n\", i);\n    \
             if (scripts[i](L) != LUA_OK || (own(L), lua_pcall(L, 0, 0, 0)) != LUA_OK)\n      printf(\"error: %s\\n\", luaL_tolstring(L, -1, NULL));\n    \
             fflush(stdout);\n    lua_close(L);\n  }}\n  return 0;\n}}\n",
            scripts.len()
        );
        files.push(dir.join("main.c"));
        std::fs::write(dir.join("main.c"), main).unwrap();
        let program = dir.join("aot");
        let objects = [objects(&files, &dir, args), runtime(args)].concat();
        let linked = Command::new("cc").args(args).args(&objects).args(["-lm", "-o"]).arg(&program).output().unwrap();
        assert!(linked.status.success(), "{}", String::from_utf8_lossy(&linked.stderr));
        // ten minutes at most: one looping for ever fails the test rather than hang it (GitHub's computers take some times as long as others)
        // (into a file: a pipe takes so much and no more till it's read)
        let to = std::fs::File::create(dir.join("out")).unwrap();
        let mut child = Command::new(&program).stdout(to).spawn().unwrap();
        let start = std::time::Instant::now();
        while child.try_wait().unwrap().is_none() {
            if start.elapsed().as_secs() > 600 {
                child.kill().unwrap();
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(20));
        }
        let ended = child.wait().unwrap();
        let out = String::from_utf8_lossy(&std::fs::read(dir.join("out")).unwrap()).into_owned();
        let last = out.rfind("== ").map_or("", |at| &out[at..]);
        assert!(ended.success(), "the compiled programs didn't end ({ended}, in {}): {last}", dir.display());
        let _ = std::fs::remove_dir_all(&dir);
        out.split("== ").skip(1).map(|s| s.split_once('\n').unwrap().1.to_string()).collect()
    }

    /// C files compiled with `args` into `dir`, as many at a time as half of the processors.
    fn objects(files: &[PathBuf], dir: &Path, args: &[&str]) -> Vec<PathBuf> {
        let next = AtomicUsize::new(0);
        let object = |i: usize| dir.join(format!("{}.o", files[i].file_stem().unwrap().to_string_lossy()));
        std::thread::scope(|s| {
            for _ in 0..std::thread::available_parallelism().map_or(1, |n| n.get().div_ceil(2)) {
                s.spawn(|| {
                    loop {
                        let i = next.fetch_add(1, Ordering::Relaxed);
                        let Some(file) = files.get(i) else { return };
                        let mut cc = Command::new("cc");
                        // (math.h first: Linux's makes names of its functions', which luaconf.h has given Lua's own)
                        cc.args(["-std=gnu99", "-w", "-c", "-include", "math.h"]).args(args).arg("-I").arg(LUA).arg(file).arg("-o").arg(object(i));
                        let built = cc.output().unwrap();
                        assert!(built.status.success(), "{}", String::from_utf8_lossy(&built.stderr));
                    }
                });
            }
        });
        (0..files.len()).map(object).collect()
    }
    const LUA: &str = concat!(env!("CARGO_MANIFEST_DIR"), "/../../n64/lua");

    /// The console's Lua compiled with `args`, once for all the tests of a run.
    fn runtime(args: &[&str]) -> Vec<PathBuf> {
        static MADE: std::sync::Mutex<Vec<(String, Vec<PathBuf>)>> = std::sync::Mutex::new(vec![]);
        let mut made = MADE.lock().unwrap_or_else(|e| e.into_inner());
        if let Some((_, objects)) = made.iter().find(|(a, _)| *a == args.join(" ")) {
            return objects.clone();
        }
        let dir = std::env::temp_dir().join(format!("lua_c-{}-runtime-{}", std::process::id(), made.len()));
        std::fs::create_dir_all(&dir).unwrap();
        let all = std::fs::read_dir(LUA).unwrap().map(|e| e.unwrap().path());
        let files: Vec<PathBuf> = all.filter(|p| p.extension().is_some_and(|e| e == "c")).collect();
        made.push((args.join(" "), objects(&files, &dir, args)));
        made.last().unwrap().1.clone()
    }

    /// `out` without what compiled code can't tell an error: where it was (its line), and the variable it was in; nor a NaN's
    /// sign, which is the computer's own (an Intel one gives 0/0 one) and which only Linux prints.
    pub fn without_wheres(out: &str) -> String {
        let mut s = out.replace("-nan", "nan");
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

    /// The console's own test of its Lua (N64_AUTOPLAY_DO=lua, n64/src/autoplay.c), into LUA_TEST_OUT: a pack of a mod
    /// whose scripts are the programs, compiled for it (MIPS_GCC the app's GCC, mips-elf-gcc), one that never stops
    /// calling itself too (stock Lua's calls go deeper) and one longer than a branch reaches, lua_test.pack; and lua_test.c,
    /// what each prints compiled here.
    #[test]
    #[ignore]
    fn programs_for_the_console() {
        let dir = std::path::PathBuf::from(std::env::var("LUA_TEST_OUT").expect("LUA_TEST_OUT: where to"));
        let gcc = std::env::var("MIPS_GCC").expect("MIPS_GCC: the app's GCC (mips-elf-gcc)");
        std::fs::create_dir_all(&dir).unwrap();
        // (its FPU's smallest number for their denormal, which is zero to it: n64/src/fpu.c)
        let mut programs: Vec<String> = programs().iter().map(|s| s.replace("2^-1074", "2^-1022")).collect();
        programs.push("local function f() return 1 + f() end\nprint(pcall(f))\nprint(pcall(f))".into());
        programs.push(longer_than_a_branch_reaches());
        let mut sources: Vec<(String, String)> = programs.iter().enumerate().map(|(i, p)| (format!("aot_{i}"), c_of(p, i, CONSOLE))).collect();
        sources.push(("prelude".into(), c_of("", 0, CONSOLE).replace("aot_0", "prelude")));
        let scripts: Vec<_> = (0..programs.len()).map(|i| (format!("{i}.lua"), format!("aot_{i}"))).collect();
        sources.push(("list".into(), list(&Header { name: Some("Lua test".into()), ..Default::default() }, "lua_test", "prelude", &scripts, &Assets::default(), &[])));
        let block = super::super::code::paged("lua_test", &super::compiled(&sources, Path::new(&gcc)).unwrap()).unwrap();
        println!("{} bytes, {} addresses", block.data.len(), block.fixes.len() - block.data.len().div_ceil(0x1000) - 1);
        let pack = super::super::pack::pack(&[], &[], &[], &[block]).unwrap();
        crate::check::pack(&pack).unwrap();
        std::fs::write(dir.join("lua_test.pack"), pack).unwrap();
        let mut c = String::from("/* made by the app's test programs_for_the_console (netplay/app/src/convert/lua_c.rs) */\n#include \"n64/src/lua_test.h\"\n\nconst char *const gN64LuaTests[] = {\n");
        for out in printed(&programs) {
            writeln!(c, "    {},", c_string(out.as_bytes())).unwrap();
        }
        write!(c, "}};\nconst int gN64LuaTestCount = {};\n", programs.len()).unwrap();
        std::fs::write(dir.join("lua_test.c"), c).unwrap();
    }

    /// A script whose code is longer than a branch reaches, 128 KB, as a mod's of its animations' numbers is, with jumps over all
    /// of it, forward and back.
    fn longer_than_a_branch_reaches() -> String {
        let numbers: Vec<String> = (0..9000).map(|i| format!("n+{}.5", i * 7919 % 65536)).collect(); // (constants, they'd be no code)
        format!(
            "local n = 0\nfor turn = 1, 3 do\nif turn == 3 then print('done') return end\nlocal t = {{{}}}\n\
             for i, v in ipairs(t) do n = (n * 31 + v * 2 * i) % 1000003 end\nprint(turn, #t, n)\nend",
            numbers.join(", ")
        )
    }

    /// Its jumps are places for the console to make right, each by its whole address and not its high half (code.rs's paged).
    #[test]
    fn a_long_script_s_jumps_are_made_right() {
        let Ok(gcc) = super::super::compiler::gcc() else { return }; // (an app built without its compiler)
        let mut sources = vec![("aot_0".to_string(), c_of(&longer_than_a_branch_reaches(), 0, CONSOLE))];
        sources.push(("prelude".into(), c_of("", 0, CONSOLE).replace("aot_0", "prelude")));
        sources.push(("list".into(), list(&Header::default(), "long", "prelude", &[("0.lua".into(), "aot_0".into())], &Assets::default(), &[])));
        let block = super::super::code::paged("long", &super::compiled(&sources, &gcc).unwrap()).unwrap();
        let (first, places) = block.fixes.split_at(block.data.len().div_ceil(0x1000) + 1);
        let mut jumps = 0;
        for (page, of) in first.windows(2).enumerate() {
            for place in places[of[0] as usize..of[1] as usize].iter().map(|&p| p as usize).filter(|p| p % 2 == 1) {
                let at = page * 0x1000 + place - 1;
                let word = u32::from_be_bytes(block.data[at..at + 4].try_into().unwrap());
                let to = ((word & 0x03FF_FFFF) << 2) as usize;
                assert_eq!(word >> 26, 2, "a j at {at:#x}");
                assert!(to < block.data.len() && to.abs_diff(at) > 0x1_0000, "from {at:#x} to {to:#x}");
                jumps += 1;
            }
        }
        assert!(jumps >= 2, "{jumps} jumps");
    }

    /// The BmFont library's part as the console has it (bmfont_private.lua, the console's own functions here in Lua) draws and
    /// measures what the library's (BMFONT: its lib/bmfont-private.lua) does.
    #[test]
    #[ignore]
    fn bmfont_as_the_library_does() {
        let library = std::fs::read(std::env::var("BMFONT").expect("BMFONT: a mod's lib/bmfont-private.lua")).unwrap();
        assert!(is_bmfont_private(&library));
        let does = |private: &str| -> String {
            let lua = mlua::Lua::new();
            lua.load(
                r#"
                local out, number, own, print_own, measure_own = {}, 0, nil, nil, nil
                local function note(...)
                    local t = {}
                    for i = 1, select('#', ...) do
                        local v = select(i, ...)
                        t[i] = type(v) == "number" and string.format("%.4f", v) or tostring(v)
                    end
                    out[#out + 1] = table.concat(t, " ")
                end
                function noted() return table.concat(out, "\n") end
                function djui_hud_set_font(f) number = f note("font", f) end
                function djui_hud_get_font() return number end
                function djui_hud_print_text(m, x, y, s) note("text", m, x, y, s) end
                function djui_hud_print_text_interpolated(m, _, _, _, x, y, s) note("text", m, x, y, s) end
                function djui_hud_measure_text(m) return #m * 8, 16 end
                function djui_hud_render_texture_tile(...) note("tile", ...) end
                function djui_hud_render_texture_tile_interpolated(t, _, _, _, _, ...) note("tile", t, ...) end
                local set, get, print, measure = djui_hud_set_font, djui_hud_get_font, djui_hud_print_text, djui_hud_measure_text
                function n64_font_functions(p, m) print_own, measure_own, own = p, m, nil end
                function n64_font_set(f)
                    own = nil
                    if type(f) == "number" then return set(f) end
                    if f ~= nil and f.texture ~= nil then own = f end
                end
                function n64_font_get() if own then return own end return get() end
                function n64_font_print(m, x, y, s)
                    if not own then return print(m, x, y, s) end
                    if type(m) == "string" then print_own(m, x, y, s) end
                end
                function n64_font_print_interpolated(m, _, _, _, x, y, s) return n64_font_print(m, x, y, s) end
                function n64_font_measure(m)
                    if not own then return measure(m) end
                    return type(m) == "string" and measure_own(m) or 0
                end"#,
            )
            .exec()
            .unwrap();
            let module: mlua::Table = lua.load(private).eval().unwrap();
            lua.globals().set("Private", module).unwrap();
            lua.load(
                r#"
                local function picture(x, w, h, advance) return { x = x, y = x // 2, width = w, height = h, xoffset = 1, yoffset = -2, xadvance = advance } end
                local font = { texture = "T", base_scale = 0.5, common = { base = 9 }, kerningMap = { [65] = { [66] = -3 }, [66] = { [65] = 2 } },
                    chars = { [65] = picture(0, 7, 14, 8), [66] = picture(8, 6, 12, 7), [63] = picture(16, 5, 10, 6), [67] = picture(0, 0, 0, 0), [0xE9] = picture(24, 8, 9, 9) } }
                local spaced = {} for k, v in pairs(font) do spaced[k] = v end
                spaced.chars = {} for k, v in pairs(font.chars) do spaced.chars[k] = v end
                spaced.chars[32] = { xadvance = 4 }
                local back = {} for k, v in pairs(spaced) do back[k] = v end
                back.right_to_left = true
                local none = { texture = "N", base_scale = 2, common = {}, kerningMap = {}, chars = {} }
                local texts = { "", "AB", "A B  BA", "ABBA AB", "\u{E9}A\u{E9}B", "CzA", " ", 5 }
                local all = 0
                for _, f in ipairs({ 3, font, spaced, back, none }) do
                    djui_hud_set_font(f)
                    all = all + (djui_hud_get_font() == f and 1 or 0)
                    for _, t in ipairs(texts) do
                        djui_hud_print_text(t, 10, 20, 1.5)
                        djui_hud_print_text_interpolated(t, 1, 2, 3, 11, 21, 0.75)
                        if type(t) == "string" or f ~= 3 then djui_hud_print_text(tostring(djui_hud_measure_text(t) + 0.0), 0, 0, 1) djui_hud_set_font(f) end
                    end
                    Private._process_text("BAB", 2, function(...) local p, a, s, i, l, more = ... djui_hud_render_texture_tile(p.x, a, s, i, l, more) end, "more")
                end
                djui_hud_set_font(nil) djui_hud_print_text("after nil", 0, 0, 1)
                djui_hud_set_font(font) djui_hud_set_font({}) djui_hud_print_text("after {}", 0, 0, 1)
                djui_hud_set_font(font) djui_hud_set_font(1) djui_hud_print_text("after 1", 0, 0, 1)
                djui_hud_render_texture_tile(all)"#,
            )
            .exec()
            .unwrap();
            lua.load("noted()").eval().unwrap()
        };
        let (theirs, ours) = (does(&String::from_utf8_lossy(&library)), does(BMFONT_PRIVATE));
        println!("{} calls", theirs.lines().count());
        for (n, (a, b)) in theirs.lines().zip(ours.lines()).enumerate() {
            assert_eq!(a, b, "call {n}");
        }
        assert_eq!(theirs, ours);
    }

    /// A header's escapes are what coopdx makes of them: a color's backslashes, a line's end.
    #[test]
    fn a_header_is_read_as_coopdx_reads_it() {
        let h = Header::read("-- name: Coop's \\\\#ffdc52\\\\Usamune é\\\\#dcdcdc\\\\ 1.3\n-- description: One line,\\nanother\\\n-- pausable: true\nlocal x\n-- category: no\n");
        assert_eq!(h.name.as_deref(), Some(r"Coop's \#ffdc52\Usamune \#dcdcdc\ 1.3"));
        assert_eq!(h.description.as_deref(), Some("One line,\nanother"));
        assert!(!h.unpausable && h.category.is_none());
    }

    /// A function of more constants than an instruction has room for loads a global's name before it gets it.
    #[test]
    fn every_global_a_script_gets_is_found() {
        let numbers: String = (0..300).map(|i| format!("x = {i}.5\n")).collect();
        let text = format!("first(1)\nlocal function f() {numbers} second(2) return a.field, 'only a string' end");
        let main = luac::read(&mlua::Lua::new().load(text).into_function().unwrap().dump(false)).unwrap();
        let mut got = HashSet::new();
        globals_got(&main, Some(0), &mut got);
        let mut got: Vec<String> = got.into_iter().map(|s| String::from_utf8(s).unwrap()).collect();
        got.sort();
        assert_eq!(got, ["a", "first", "second"]);
    }

    /// A mod's (MOD its folder) scripts' C and what GCC makes of it, into OUT, to look at.
    #[test]
    #[ignore]
    fn a_mods_c() {
        let out = PathBuf::from(std::env::var("OUT").expect("OUT: where to"));
        let gcc = std::env::var("MIPS_GCC").expect("MIPS_GCC: the app's GCC (mips-elf-gcc)");
        let folder = std::env::var("MOD").expect("MOD: a mod's folder");
        std::fs::create_dir_all(&out).unwrap();
        KEPT.with(|k| *k.borrow_mut() = Some(out));
        mod_block("mod", &Source::open(Path::new(&folder)).unwrap(), Path::new(&gcc), Select::default(), vec![]).unwrap();
    }

    /// Flood (FLOOD its folder) compiled for the console (MIPS_GCC the app's GCC, mips-elf-gcc): one block, and how big.
    #[test]
    #[ignore]
    fn flood_compiled() {
        let folder = std::env::var("FLOOD").expect("FLOOD: Flood Expanded's folder");
        let gcc = std::env::var("MIPS_GCC").expect("MIPS_GCC: the app's GCC (mips-elf-gcc)");
        let (block, issues) = mod_block("flood", &Source::open(Path::new(&folder)).unwrap(), Path::new(&gcc), Select::default(), vec![]).unwrap();
        println!("{} bytes, {} of addresses, {issues:?}", block.data.len(), block.fixes.len() * 2);
        assert!(issues.is_empty());
    }

    /// Every constant coopdx gives Lua is what it is on PC, from the console's table (BUILD its build's directory:
    /// n64gen/lua_globals.s) or coopdx's own Lua as the app compiles it: but for the console's own (its headers').
    #[test]
    #[ignore]
    fn the_console_has_coopdx_s_constants() {
        use std::collections::BTreeMap;
        type Values = BTreeMap<String, String>;
        let build = std::env::var("BUILD").expect("BUILD: the console's build's directory");
        let table = std::fs::read_to_string(format!("{build}/n64gen/lua_globals.s")).unwrap();
        // (what they call of coopdx's C is nothing here)
        let values = |text: &str| -> Values {
            let lua = mlua::Lua::new();
            lua.load("setmetatable(_G, {__index = function() return function() return 0 end end})").exec().unwrap();
            let globals = lua.globals();
            let before: Vec<String> = globals.pairs::<String, mlua::Value>().map(|p| p.unwrap().0).collect();
            lua.load(text).exec().unwrap();
            let all = globals.pairs::<String, mlua::Value>().map(|p| p.unwrap());
            let shown = |v: mlua::Value| match v {
                mlua::Value::Integer(i) => format!("{i}"),
                mlua::Value::Number(n) => format!("{n:?}"),
                mlua::Value::String(s) => format!("{:?}", s.to_str().unwrap()),
                other => other.type_name().to_string(),
            };
            all.filter(|(k, _)| !before.contains(k)).map(|(k, v)| (k, shown(v))).collect()
        };
        let mut console = values(&prelude());
        let strings: BTreeMap<&str, &str> = table.lines().filter(|l| l.starts_with(".Ls")).map(|l| l.split_once(": .asciz ").unwrap()).collect();
        let lines: Vec<&str> = table.lines().collect();
        let mut own = vec![];
        for w in lines.windows(3) {
            let (Some(value), Some(kind), Some(name)) = (w[0].strip_prefix(".word "), w[1].strip_prefix(".byte "), w[2].strip_prefix(".asciz ")) else { continue };
            let name = name.trim_matches('"').to_string();
            let value = match kind {
                "0" | "1" => value.to_string(),
                "2" => format!("{:?}", f32::from_bits(u32::from_str_radix(&value[2..], 16).unwrap()) as f64),
                "3" => strings[value].to_string(),
                "5" => {
                    own.push(name);
                    continue;
                }
                _ => continue, // a function
            };
            assert!(console.insert(name.clone(), value).is_none(), "{name} twice");
        }
        let mut pc = values(&constants());
        for name in &own {
            pc.remove(name).unwrap();
        }
        let differ: Vec<_> = pc.iter().filter(|(k, v)| console.get(*k) != Some(v)).map(|(k, v)| (k, v, console.get(k))).collect();
        assert!(differ.is_empty() && console.len() == pc.len(), "{} of {} differ (the console's {}): {:?}", differ.len(), pc.len(), console.len(), &differ[..differ.len().min(10)]);
        println!("{} the same, and the console's own {own:?}", pc.len());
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
            std::fs::write(&file, script(&luac::read(&b).unwrap(), "=script", &format!("s{i}"), native, &vec![], &[], None)).unwrap();
            sources.push(file);
            main += &format!("int s{i} (lua_State *L);\n");
        }
        main += &format!(
            "int main (void) {{\n  lua_State *L = luaL_newstate();\n  int before;\n  lua_gc(L, LUA_GCCOLLECT, 0);\n  \
             before = lua_gc(L, LUA_GCCOUNT, 0) * 1024 + lua_gc(L, LUA_GCCOUNTB, 0);\n{}  lua_gc(L, LUA_GCCOLLECT, 0);\n  \
             printf(\"%d bytes\\n\", lua_gc(L, LUA_GCCOUNT, 0) * 1024 + lua_gc(L, LUA_GCCOUNTB, 0) - before);\n  return 0;\n}}\n",
            (0..files.len()).map(|i| format!("  if (s{i}(L) != LUA_OK) return 1;\n")).collect::<String>()
        );
        std::fs::write(dir.join("main.c"), main + NO_GAME).unwrap();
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

    /// A list of whole numbers takes no memory till it's looked into, in a script and in its functions, however often it's made.
    #[test]
    fn numbers_stay_in_the_cartridge() {
        let numbers = (0..5000).map(|i| (i * 7919 % 65536).to_string()).collect::<Vec<_>>().join(", ");
        let program = format!(
            "local function took(f) collectgarbage() local before = collectgarbage('count') local t = f() local n = #t \
             return n, collectgarbage('count') - before < 1, t end\n\
             local n, few, t = took(function() return {{ {numbers} }} end)\nprint(n, few)\n\
             local sum = 0 for _, v in ipairs(t) do sum = sum + v end print(sum, collectgarbage('count') > 70)\n\
             local mine = {{ {numbers} }}\nprint((took(function() return mine end)))"
        );
        assert_eq!(printed(&[program]), [format!("5000\ttrue\n{}\ttrue\n5000\n", (0..5000u32).map(|i| i * 7919 % 65536).sum::<u32>())]);
    }

    /// A table of constants takes a table's memory till it's looked into, and is whole however little there was then: after an error for
    /// want of memory at any point of it, it's there to be looked into again.
    #[test]
    fn tables_of_constants_without_memory() {
        let game = NO_GAME.replace("static void game (lua_State *L) { }", "")
            + LEFT
            + "static void game (lua_State *L) { lua_setallocf(L, some, NULL); lua_register(L, \"left\", left); }\n";
        let script = r#"
            local function new() return { [0] = { r = 1, g = 2 }, { 3, "four" }, name = "a name", list = { 1, 2, 3 }, deep = { a = { b = { c = 5 } } }, x = 0.5, on = true } end
            local function whole(t) return t.name == "a name" and t[0].g == 2 and t[1][2] == "four" and #t.list == 3 and t.deep.a.b.c == 5 and t.x == 0.5 and t.on and #t == 1 end
            local few = collectgarbage("count")
            local t = new()
            local took = collectgarbage("count") - few
            print(took < 0.2 or took, whole(t))
            local looks = { function(t) return t.name end, function(t) return t[0] end, function(t) return #t end, function(t) return next(t) end, function(t) t.new = 1 end, whole }
            for i, look in ipairs(looks) do
                local failed, wrong = 0, 0
                for n = 0, 40 do
                    t = new()
                    left(n)
                    local ok, e = pcall(look, t)
                    left(-1)
                    if not ok then failed = failed + 1 if e ~= "not enough memory" then print(e) end end
                    if not whole(t) then wrong = wrong + 1 end
                end
                print(i, failed > 4, wrong)
            end"#;
        let out = run(&game, &[c_of(script, 0, HERE)], &["-O1"]);
        assert_eq!(out[0], "true\ttrue\n".to_string() + &(1..=6).map(|i| format!("{i}\ttrue\t0\n")).collect::<String>());
    }

    /// Lua's state with an allocator of its own for a program: `left(n)` lets it have memory `n` times more and then none (-1: always).
    const LEFT: &str = r#"
#include <stdlib.h>
#include "lauxlib.h"
static int sLeft = -1;
static void *some (void *ud, void *p, size_t had, size_t n) {
  (void)ud;
  if (n == 0) { free(p); return NULL; }
  if (sLeft == 0 && (p == NULL || n > had)) return NULL;
  if (sLeft > 0 && (p == NULL || n > had)) sLeft--;
  return realloc(p, n);
}
static int left (lua_State *L) { sLeft = (int)lua_tointeger(L, 1); return 0; }
"#;

    /// Such a list with no memory left at any point of packing it, or unpacking it: an error, and it's there as it was.
    #[test]
    fn long_lists_without_memory() {
        let game = NO_GAME.replace("static void game (lua_State *L) { }", "")
            + LEFT
            + r#"
#include "lgc.h"
#include "lrows.h"
static int packed (lua_State *L) {
  const Table *t = hvalue(L->ci->func + 1);
  int i, n = 0;
  if (isrows(t)) for (i = 0; i < rowsof(t)->blocks; i++) n += rowsof(t)->block[i].raw == NULL;
  lua_pushinteger(L, n);
  return 1;
}
static int never (lua_State *L) { luaR_never(hvalue(L->ci->func + 1)); return 0; }
static int loaded (lua_State *L) { lua_gc(L, LUA_GCCOLLECT, 0); luaC_fixaot(L); return 0; }
static void game (lua_State *L) { lua_setallocf(L, some, NULL); lua_register(L, "left", left); lua_register(L, "packed", packed); lua_register(L, "never", never); lua_register(L, "loaded", loaded); }
"#;
        let script = r#"
            local N = 420
            local function row(i) return { i, x = i * 0.5, y = "s" .. i % 9, i % 2 == 0 } end
            local function new(n)
                local t = {}
                for i = 1, n do t[i] = row(i) end
                collectgarbage() collectgarbage()
                return t
            end
            local function whole(t, n)
                for i = 1, n do
                    local r = t[i]
                    if r[1] ~= i or r.x ~= i * 0.5 or r.y ~= "s" .. i % 9 or r[2] ~= (i % 2 == 0) then return false end
                end
                return true
            end
            local few = new(N)
            print("packed", packed(few) >= N // 32 - 1, whole(few, N))
            local own = {} -- one that the game's own code looks into
            never(own)
            for i = 1, N do own[i] = i end
            collectgarbage() collectgarbage()
            print("never", packed(own))
            -- a table whose name was told as its script was loaded, which is before what scripts have for good is set apart (luaC_fixaot)
            local told = { row(1), { row(2) } }
            told.name = tostring(told)
            loaded()
            collectgarbage() whole(new(N), N) collectgarbage()
            print("told", told[1][1], told[2][1].y, tostring(told) == told.name)
            local function every(t) local s = 0 for i = 1, N do s = s + t[i][1] end return s end
            local looks = {
                function(t) return t[70].x end,
                function(t) return #t + select(2, next(t))[1] end,
                function(t) t[N + 1] = row(N + 1) end,
                function(t) for i = 1, 100 do t[#t + 1] = row(N + i) end end,
                function(t) t[N + 100] = 1 end,
                function(t) t.name = "a name" t.other = 1 t.more = 2 end,
                every,
                function(t) local s = {} for i = 1, N, 7 do s[#s + 1] = t[i].y .. i end return table.concat(s) end,
                function(t) every(t) every(t) collectgarbage() every(t) collectgarbage() every(t) collectgarbage() every(t) end,
                function(t) for i = 1, 60 do t[#t + 1] = row(N + i) end for i = 1, 60 do table.remove(t, N + 1) end end,
            }
            -- one with names, and more numbers in its nodes, that grows: what it had it has, and it grows on
            for _, more in ipairs { 0, 3 } do
                local failed, wrong = 0, 0
                for n = 0, 40 do
                    local t = { name = "a list", id = 7, of = 8 }
                    for i = 1, 256 do t[i] = row(i) end
                    for i = 1, more do t[256 + i * 40] = row(256 + i * 40) end
                    collectgarbage() collectgarbage()
                    local function grow() for i = 257, 400 do t[i] = row(i) end end
                    left(n)
                    local ok = pcall(grow)
                    left(-1)
                    if not ok then failed = failed + 1 end
                    local function count() local k = 0 for _ in pairs(t) do k = k + 1 if k > 5000 then return -1 end end return k end
                    local there, beyond = 0, 0
                    while t[there + 1] ~= nil do there = there + 1 end
                    for i = 1, more do if 256 + i * 40 > there and t[256 + i * 40] ~= nil then beyond = beyond + 1 end end
                    if there < 256 or not whole(t, there) or count() ~= there + beyond + 3 then wrong = wrong + 1 end
                    table.remove(t, 1)
                    for i = there, 420 do t[i] = row(i + 1) end
                    if t.name ~= "a list" or t.of ~= 8 or #t ~= 420 or count() ~= 423 or t[1][1] ~= 2 or t[420][1] ~= 421 then wrong = wrong + 1 end
                end
                print("grows", more, failed > 0, wrong)
            end
            for i, look in ipairs(looks) do
                local failed, wrong = 0, 0
                for n = 0, i > 6 and 900 or 60, i > 6 and 37 or 1 do
                    local t = new(N)
                    left(n)
                    local ok, e = pcall(look, t)
                    left(-1)
                    if not ok then failed = failed + 1 if e ~= "not enough memory" then print(e) end end
                    if not whole(t, N) then wrong = wrong + 1 end
                end
                print(i, failed > 0, wrong)
            end"#;
        for args in [&["-O1", "-g", "-fsanitize=address,undefined", "-DROWS_LEAST=32"][..], &["-O1", "-DROWS_LEAST=128"]] {
            let out = run(&game, &[c_of(script, 0, HERE)], args);
            assert_eq!(out[0], "packed\ttrue\ttrue\nnever\t0\ntold\t1\ts2\ttrue\ngrows\t0\ttrue\t0\ngrows\t3\ttrue\t0\n".to_string() + &(1..=10).map(|i| format!("{i}\ttrue\t0\n")).collect::<String>());
        }
    }

    /// Long lists of small tables, or of plain values, which the console's collector packs while no one looks into them (n64/lua/lrows.c): whatever's
    /// done with them and with what's in them (long_lists.lua, by chance), it's what Lua does. Here a list is a long one from 32 elements on, once
    /// with each use of memory looked at, once with all of Lua's garbage collected each time anything is made, and once with a little of a
    /// collection then, one after another, so that everything's done in the midst of one.
    #[test]
    fn long_lists_do_what_lua_s_do() {
        same(&CHECKED, lists(1, 150));
    }

    #[test]
    fn long_lists_with_all_collected_each_time() {
        same(&["-O1", "-DROWS_LEAST=32", "-DHARDMEMTESTS"], lists(100, 40));
    }

    #[test]
    fn long_lists_amid_a_collection() {
        same(&[&CHECKED[..], &["-DGCSTEPSIZE=144"]].concat(), lists(200, 60));
    }

    const CHECKED: [&str; 4] = ["-O1", "-DROWS_LEAST=32", "-g", "-fsanitize=address,undefined"];

    /// long_lists.lua with each kind of list.
    fn lists(seed: usize, steps: usize) -> Vec<String> {
        let program = |i| format!("local SEED, KIND, STEPS = {}, {}, {steps}\n{}", seed + i, i + 1, include_str!("long_lists.lua"));
        (0..20).map(program).collect()
    }

    fn same(args: &[&str], programs: Vec<String>) {
        let little = NO_GAME.replace("(lua_State *L) { }", "(lua_State *L) { lua_gc(L, LUA_GCSETPAUSE, 0); lua_gc(L, LUA_GCSETSTEPMUL, 100); }");
        let game = if args.contains(&"-DGCSTEPSIZE=144") { &little } else { NO_GAME };
        std::thread::scope(|s| {
            for half in programs.chunks(programs.len().div_ceil(2)) {
                s.spawn(move || {
                    let out = run(game, &half.iter().enumerate().map(|(i, p)| c_of(p, i, HERE)).collect::<Vec<_>>(), args);
                    for (source, got) in half.iter().zip(&out) {
                        assert_eq!(without_wheres(got), without_wheres(&lua(source)), "{args:?}, {}", source.lines().next().unwrap());
                    }
                });
            }
        });
    }

    /// What's seldom done with such lists, or while they're packed: what has them is finalized, or weak, or they're metatables themselves.
    #[test]
    fn long_lists_and_what_has_them() {
        // a list that nothing but what's being finalized has, after a cycle that was given up partway (as it is when there's no memory)
        let program = r#"
            local function made(n)
                local t = {}
                for i = 1, n do t[i] = { i, x = i * 0.5, s = "s" .. i } end
                return t
            end
            local function whole(t, n)
                for i = 1, n do
                    if t[i][1] ~= i or t[i].x ~= i * 0.5 or t[i].s ~= "s" .. i then return false end
                end
                return #t == n
            end
            local other = made(300)
            for steps = 0, 120 do
                local had
                local holder = setmetatable({ made(300) }, { __gc = function(o) had = o[1] end })
                collectgarbage() collectgarbage()
                whole(holder[1], 300) -- (all of it unpacked, and left alone since the next cycle)
                collectgarbage()
                for i = 1, 300 do local _ = other[i] end
                for _ = 1, steps do collectgarbage("step", 0) end
                holder = nil
                collectgarbage()
                local others = made(300)
                print(steps, had ~= nil and whole(had, 300), whole(others, 300))
            end
            -- names that only the rows have, as they're packed for the first time
            local named = {}
            for i = 1, 300 do named[i] = { ["name " .. (i - 1) // 32] = i } end -- (each block's its own)
            for _ = 1, 4 do collectgarbage() for i = 1, 300 do local _ = "another " .. i end end
            for i = 1, 300, 50 do print(next(named[i])) end
            -- and one that's weak from now on: it keeps none of them
            local weak = made(300)
            collectgarbage() collectgarbage()
            setmetatable(weak, { __mode = "v" })
            collectgarbage()
            print("weak", next(weak))
            local later = setmetatable(made(300), {})
            for i = 301, 600 do later[i] = i end
            collectgarbage() whole(other, 300) collectgarbage()
            getmetatable(later).__mode = "v"
            collectgarbage()
            print("weak later", next(later), later[600])
            -- rows that weak tables have, which only a weak table's entry leads to, or an object being finalized
            for _, final in ipairs { false, true } do
                local list, entries, holder, seen = made(300), setmetatable({}, { __mode = "k" }), nil, nil
                local function look(o) seen = rawequal(o.values[1], list[40]) and (o.keys[list[2]] or {}).is end
                local function fill()
                    local o = { row = list[1], keys = setmetatable({}, { __mode = "k" }), values = setmetatable({}, { __mode = "v" }) }
                    o.keys[list[2]] = { is = "the second's" }
                    o.values[1] = list[40]
                    if final then holder = setmetatable(o, { __gc = look }) else o.row = nil entries[list[1]] = o end
                end
                fill()
                collectgarbage() whole(other, 300)
                holder = nil
                collectgarbage()
                if not final then look(entries[list[1]]) end
                print("weak ones", final, seen)
            end
            -- a row that's a metatable once it was packed
            local list = {}
            for i = 1, 300 do list[i] = { i, __index = "text", __mode = "v" } end
            collectgarbage() whole(other, 300) collectgarbage()
            local of
            local function weakly() of = setmetatable({ made(1) }, list[250]) end
            weakly()
            collectgarbage()
            print("a metatable", setmetatable({}, list[5]).len == string.len, #of)
            -- one that a script has told the name of has that name
            local told, others = {}, 0
            list = made(300)
            for i = 1, 300 do told[i] = tostring(list[i]) end
            collectgarbage() whole(other, 300) collectgarbage()
            for i = 1, 300 do if tostring(list[i]) ~= told[i] then others = others + 1 end end
            print("told", others)
            -- one that was to be finalized once isn't while it's there, though it's to be again
            local early = 0
            local with = { __gc = function(r) if rawequal(list[r[1]], r) then early = early + 1 end end }
            for steps = 0, 160 do
                list = made(300)
                for i = 1, 300 do setmetatable(setmetatable(list[i], with), nil) end
                collectgarbage() whole(other, 300)
                for _ = 1, steps do collectgarbage("step", 0) end
                for i = 1, 300 do setmetatable(list[i], with) end
                collectgarbage()
            end
            print("early", early)"#;
        same(&CHECKED, vec![program.to_string()]);
    }

    #[test]
    fn compiled_does_what_lua_does() {
        let programs = programs();
        let out = printed(&programs);
        assert_eq!(out.len(), programs.len());
        for (i, (source, got)) in programs.iter().zip(&out).enumerate() {
            let expected = lua(source);
            assert!(!expected.is_empty());
            assert_eq!(without_wheres(got), without_wheres(&expected), "program {i}");
        }
    }
}
