//! A mod's characters, from its scripts run as coopdx runs them (src/pc/lua/smlua.c in this repository) in a Lua
//! of their own: coopdx's (5.3) with its libraries but the system's (no files, no programs, no loading of code
//! but the mod's own scripts, and those as text), its functions each doing nothing but those its scripts' loading
//! needs (sandbox.lua), its constants' script, and Character Select, whose calls it records. A script that fails
//! is reported and the next one run, as coopdx does; a mod's scripts are given so much memory and so many
//! instructions, past which they fail.

use mlua::chunk::ChunkMode;
use mlua::{HookTriggers, Lua, LuaOptions, MultiValue, StdLib, Table, Value, VmState};
use std::cell::{Cell, RefCell};
use std::collections::BTreeMap;
use std::rc::Rc;

const FUNCTIONS: &str = include_str!(concat!(env!("OUT_DIR"), "/coopdx_functions.txt"));
pub(super) const CONSTANTS: &str = include_str!(concat!(env!("OUT_DIR"), "/coopdx_constants.lua"));
const SANDBOX: &str = include_str!("sandbox.lua");
const MEMORY: usize = 256 << 20;
/// Instructions, in thousands.
const INSTRUCTIONS: u32 = 200_000;

/// A character a mod adds to Character Select (each costume one of its own).
#[derive(Clone, Debug, PartialEq)]
pub struct Character {
    pub name: String,
    /// The character it's a costume of.
    pub costume_of: Option<String>,
    /// The coopdx character it plays as (CT_*).
    pub base: u8,
    /// Its model's geo layout (the mod's actors/NAME.bin), if it's one of the mod's.
    pub model: Option<String>,
    /// Its caps' (normal, metal, wing, metal wing).
    pub caps: [Option<String>; 4],
    /// Its voices: each CharacterSound's (by its name but CHAR_SOUND_) sound files (the mod's sound/NAME).
    pub voices: Vec<(String, Vec<String>)>,
    /// Its first palette: each part's RGB (PANTS to EMBLEM).
    pub palette: Option<[u32; 8]>,
    /// Its life icon's texture (the mod's textures/NAME.png or .tex).
    pub icon: Option<String>,
}

/// What a mod's scripts added, and what failed in them.
pub struct Found {
    pub characters: Vec<Character>,
    pub errors: Vec<String>,
}

/// The scripts' state as they load: which is running, and each one's result (`loading` while it runs).
struct Loader {
    files: BTreeMap<String, Vec<u8>>,
    env: Table,
    results: Table,
    loading: Table,
    running: Vec<String>,
    errors: Vec<String>,
}

/// The folder of a mod's file (relative to the mod's, with /).
fn folder(path: &str) -> &str {
    path.rfind('/').map_or("", |i| &path[..i])
}

/// A module's path from the folder of the file requiring it: its . and .. resolved.
fn resolve(base: &str, name: &str) -> String {
    let mut parts: Vec<&str> = base.split('/').filter(|p| !p.is_empty()).collect();
    for p in name.split(['/', '\\']) {
        match p {
            "" | "." => {}
            ".." => {
                parts.pop();
            }
            p => parts.push(p),
        }
    }
    parts.join("/")
}

/// Runs one of the mod's scripts (once: its result kept), in the mod's environment; its result, or nil if it
/// failed or is running.
fn run(lua: &Lua, loader: &Rc<RefCell<Loader>>, path: &str) -> mlua::Result<Value> {
    let (source, env, results, loading) = {
        let l = loader.borrow();
        (l.files[path].clone(), l.env.clone(), l.results.clone(), l.loading.clone())
    };
    match results.get::<Value>(path)? {
        Value::Nil => {}
        Value::Table(t) if t == loading => return Ok(Value::Nil),
        v => return Ok(v),
    }
    results.set(path, loading)?;
    if path.ends_with(".luac") {
        loader.borrow_mut().errors.push(format!("{path}: a compiled script, which the app doesn't run"));
        return Ok(Value::Nil);
    }
    loader.borrow_mut().running.push(path.to_string());
    let result = lua.load(&source[..]).set_name(format!("@{path}")).set_mode(ChunkMode::Text).set_environment(env).call::<MultiValue>(());
    loader.borrow_mut().running.pop();
    match result {
        Ok(values) => {
            let v = values.into_iter().next().filter(|v| !v.is_nil()).unwrap_or(Value::Boolean(true));
            results.set(path, v.clone())?;
            Ok(v)
        }
        Err(e) => {
            loader.borrow_mut().errors.push(e.to_string());
            Ok(Value::Nil)
        }
    }
}

/// A mod's characters: its files by path (relative to its folder, with /).
pub fn read(files: BTreeMap<String, Vec<u8>>) -> Result<Found, String> {
    let fail = |e: mlua::Error| format!("the mod's scripts couldn't be run ({e})");
    let libs = StdLib::MATH | StdLib::STRING | StdLib::TABLE | StdLib::COROUTINE | StdLib::UTF8;
    let lua = Lua::new_with(libs, LuaOptions::default()).map_err(fail)?;
    lua.set_memory_limit(MEMORY).map_err(fail)?;
    let count = Cell::new(0u32);
    lua.set_hook(HookTriggers::new().every_nth_instruction(1000), move |_, _| {
        count.set(count.get() + 1);
        if count.get() > INSTRUCTIONS { Err(mlua::Error::runtime("the mod's scripts ran too long")) } else { Ok(VmState::Continue) }
    })
    .map_err(fail)?;
    let globals = lua.globals();
    for name in ["load", "loadfile", "loadstring", "collectgarbage", "dofile"] {
        globals.raw_set(name, Value::Nil).map_err(fail)?;
    }
    let names: Vec<&str> = FUNCTIONS.lines().collect();
    let (after_constants, hooks, report): (mlua::Function, Table, mlua::Function) =
        lua.load(SANDBOX).set_name("=sandbox.lua").call(names).map_err(fail)?;
    lua.load(CONSTANTS).set_name("=coopdx's constants").exec().map_err(fail)?;
    after_constants.call::<()>(()).map_err(fail)?;

    // the mod's own globals (each file's _ENV), which go on to everyone's
    let env = lua.create_table().map_err(fail)?;
    let meta = lua.create_table().map_err(fail)?;
    meta.set("__index", globals.clone()).map_err(fail)?;
    env.set_metatable(Some(meta)).map_err(fail)?;
    for name in ["gGlobalSyncTable", "gPlayerSyncTable"] {
        env.set(name, globals.get::<Value>("gMarioStates").map_err(fail)?).map_err(fail)?;
    }
    let loader = Rc::new(RefCell::new(Loader {
        files,
        env,
        results: lua.create_table().map_err(fail)?,
        loading: lua.create_table().map_err(fail)?,
        running: vec![],
        errors: vec![],
    }));
    let require = {
        let loader = loader.clone();
        lua.create_function(move |lua, name: String| {
            let path = {
                let l = loader.borrow();
                let current = l.running.last().cloned().unwrap_or_default();
                let path = resolve(folder(&current), &name);
                [format!("{path}.lua"), format!("{path}.luac")].into_iter().find(|p| *p != current && l.files.contains_key(p))
            };
            match path {
                Some(path) => run(lua, &loader, &path),
                None => Ok(Value::Nil),
            }
        })
        .map_err(fail)?
    };
    globals.set("require", require).map_err(fail)?;

    // its scripts in its folder, in their names' order, then what they hooked for once all are loaded
    let scripts: Vec<String> =
        loader.borrow().files.keys().filter(|p| !p.contains('/') && (p.ends_with(".lua") || p.ends_with(".luac"))).cloned().collect();
    for path in scripts {
        run(&lua, &loader, &path).map_err(fail)?;
    }
    for hook in hooks.sequence_values::<mlua::Function>() {
        if let Err(e) = hook.map_err(fail)?.call::<()>(()) {
            loader.borrow_mut().errors.push(e.to_string());
        }
    }

    let mut characters = vec![];
    for r in report.call::<Table>(()).map_err(fail)?.sequence_values::<Table>() {
        let r = r.map_err(fail)?;
        let get = |key: &str| r.get::<Option<String>>(key).map_err(fail);
        let caps = r.get::<Option<Table>>("caps").map_err(fail)?;
        let cap = |i: usize| caps.as_ref().map_or(Ok(None), |c| c.get::<Option<String>>(i + 1)).map_err(fail);
        let mut voices = vec![];
        if let Some(v) = r.get::<Option<Table>>("voices").map_err(fail)? {
            for entry in v.sequence_values::<Table>() {
                let entry = entry.map_err(fail)?;
                let files: Vec<String> = entry.get::<Table>(2).map_err(fail)?.sequence_values::<String>().collect::<mlua::Result<_>>().map_err(fail)?;
                voices.push((entry.get::<String>(1).map_err(fail)?, files));
            }
        }
        let palette = match r.get::<Option<Table>>("palette").map_err(fail)? {
            Some(p) => {
                let mut rgb = [0; 8];
                for (i, v) in rgb.iter_mut().enumerate() {
                    *v = p.get::<f64>(i + 1).map_err(fail)? as u32;
                }
                Some(rgb)
            }
            None => None,
        };
        characters.push(Character {
            name: get("name")?.unwrap_or_default(),
            costume_of: get("costume_of")?,
            base: r.get::<f64>("base").map_err(fail)?.clamp(0.0, 255.0) as u8,
            model: get("model")?,
            caps: [cap(0)?, cap(1)?, cap(2)?, cap(3)?],
            voices,
            palette,
            icon: get("icon")?,
        });
    }
    let errors = std::mem::take(&mut loader.borrow_mut().errors);
    Ok(Found { characters, errors })
}
