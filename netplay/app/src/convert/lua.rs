//! A mod's characters, from its scripts run as coopdx runs them (src/pc/lua/smlua.c in this repository) in a Lua
//! of their own: coopdx's (5.3) with its libraries but the system's (no files, no programs, no loading of code
//! but the mod's own scripts, and those as text), its functions each doing nothing but those its scripts' loading
//! needs (sandbox.lua), its constants' script, and Character Select, whose calls it records. A script that fails
//! is reported and the next one run, as coopdx does; a mod's scripts are given so much memory and so many
//! instructions, past which they fail.

use super::luac::{self, Constant, Op, Rk};
use mlua::chunk::ChunkMode;
use mlua::{HookTriggers, Lua, LuaOptions, MultiValue, StdLib, Table, Value, VmState};
use std::cell::{Cell, RefCell};
use std::collections::{BTreeMap, HashSet};
use std::rc::Rc;

const FUNCTIONS: &str = include_str!(concat!(env!("OUT_DIR"), "/coopdx_functions.txt"));
pub(super) const CONSTANTS: &str = include_str!(concat!(env!("OUT_DIR"), "/coopdx_constants.lua"));
const SANDBOX: &str = include_str!("sandbox.lua");
const MEMORY: usize = 256 << 20;
/// Instructions, in thousands.
const INSTRUCTIONS: u32 = 200_000;

/// What the mod's scripts give a character of its own, which is what they're run for on the console: moves, or animations alone
/// (as numbers, laot_Character's `moves`).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Own {
    #[default]
    Nothing,
    Moves,
    Animations,
}

impl Own {
    pub fn any(self) -> bool {
        self != Own::Nothing
    }

    /// What it's called, in the app's window and the mod's index: nothing if there's none.
    pub fn text(self) -> &'static str {
        match self {
            Own::Nothing => "",
            Own::Moves => "moves",
            Own::Animations => "animations",
        }
    }

    pub fn of(text: &str) -> Own {
        [Own::Moves, Own::Animations].into_iter().find(|o| o.text() == text).unwrap_or_default()
    }
}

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
    pub own: Own,
    /// Whether they go through its model's nodes by their places in it, which are left as they are then.
    pub walked: bool,
}

/// What a mod's scripts added, and what failed in them.
pub struct Found {
    pub characters: Vec<Character>,
    /// coopdx's own characters that they give moves (CT_*).
    pub own_moves: Vec<u8>,
    /// The sounds they play themselves (files in the mod's sound/).
    pub sounds: HashSet<String>,
    /// Those of them that they give Character Select's menu to play, which the console hasn't.
    pub menu: HashSet<String>,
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
    /// Whether one of them moves Mario.
    moves: bool,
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
    let script = lua.load(&source[..]).set_name(format!("@{path}")).set_mode(ChunkMode::Text).set_environment(env).into_function();
    let result = script.and_then(|script| {
        loader.borrow_mut().moves |= luac::read(&script.dump(false)).is_ok_and(|f| moves_mario(&f));
        script.call::<MultiValue>(())
    });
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

/// Whether a function moves Mario, or one in it does: it has an action of its own, or sets his, or his speed.
fn moves_mario(f: &luac::Function) -> bool {
    let named = |rk: u32, names: &[&str]| match luac::rk(rk) {
        Rk::Constant(k) => matches!(f.constants.get(k as usize), Some(Constant::String(s)) if names.iter().any(|n| n.as_bytes() == s)),
        Rk::Register(_) => false,
    };
    let mut speed = None; // the register with his vel, until it has something else
    for i in &f.code {
        match i.op() {
            Op::SetTable if named(i.b(), &["forwardVel", "slideVelX", "slideVelZ"]) => return true,
            Op::SetTable if speed == Some(i.a()) && named(i.b(), &["x", "y", "z"]) => return true,
            Op::SetTable | Op::SetTabUp | Op::SetUpval => {}
            Op::GetTable if named(i.c(), &["vel"]) => speed = Some(i.a()),
            _ if speed == Some(i.a()) => speed = None,
            _ => {}
        }
    }
    let own = |k: &Constant| matches!(k, Constant::String(s) if s.ends_with(b"set_mario_action") || s == b"hook_mario_action" || s == b"mario_set_forward_vel");
    f.constants.iter().any(own) || f.functions.iter().any(moves_mario)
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

    let has = |text: &[u8]| files.values().any(|f| f.windows(text.len()).any(|w| w == text));
    let walked = has(b"sharedChild");
    // (whether they look which character a player is)
    let whose = has(b"character_get_current_") || has(b"gCSPlayers");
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
        moves: false,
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
    let (report, own, played, menu): (Table, Table, Table, Table) = report.call(whose && loader.borrow().moves).map_err(fail)?;
    let own_moves = own.sequence_values().collect::<mlua::Result<_>>().map_err(fail)?;
    let sounds = played.sequence_values().collect::<mlua::Result<_>>().map_err(fail)?;
    let menu = menu.sequence_values().collect::<mlua::Result<_>>().map_err(fail)?;
    for r in report.sequence_values::<Table>() {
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
            own: Own::of(&get("own")?.unwrap_or_default()),
            walked,
        });
    }
    let errors = std::mem::take(&mut loader.borrow_mut().errors);
    Ok(Found { characters, own_moves, sounds, menu, errors })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn found(script: &str) -> Found {
        let found = read(BTreeMap::from([("main.lua".to_string(), script.as_bytes().to_vec())])).unwrap();
        assert_eq!(found.errors, Vec::<String>::new());
        found
    }

    /// Each character's name, and whether it has moves of its own; and coopdx's that have.
    fn moves(script: &str) -> (Vec<(String, Own)>, Vec<u8>) {
        let found = found(script);
        (found.characters.into_iter().map(|c| (c.name, c.own)).collect(), found.own_moves)
    }

    #[test]
    fn the_songs_of_character_select_s_menu() {
        let found = found(
            r#"
            local menu, own = audio_stream_load("menu.ogg"), audio_stream_load("own.ogg")
            local one = charSelect.character_add("One", "", "", "ffffff", smlua_model_util_get_id("one_geo"), CT_MARIO)
            charSelect.character_add_menu_instrumental(one, menu)
            charSelect.character_add_menu_instrumental(one, nil)
            audio_stream_play(own, false, 1)
        "#,
        );
        assert_eq!(found.menu, HashSet::from(["menu.ogg".into()]));
        assert_eq!(found.sounds, HashSet::from(["menu.ogg".into(), "own.ogg".into()]));
    }

    /// Character Select's functions as the console has them (character_select.lua, whose console's part is n64/src/moves.c), on a
    /// console made up here.
    #[test]
    fn character_select_s_functions_for_the_console() {
        let lua = Lua::new();
        lua.load("function get_time() return 0 end").exec().unwrap();
        lua.load(CONSTANTS).exec().unwrap_or_else(|e| panic!("{e}"));
        let select = lua.load(include_str!("character_select.lua")).set_name("=character_select.lua").into_function().unwrap();
        lua.globals().set("select_with", select).unwrap();
        let run = lua.load(
            r#"
            MAX_PLAYERS = 3
            local log = {}
            local function say(...)
                local t = table.pack(...)
                for i = 1, t.n do t[i] = tostring(t[i]) end
                log[#log + 1] = table.concat(t, " ")
            end
            local drawn = {}
            network_global_index_from_local = function(i) return i end
            network_is_server = function() return true end
            djui_hud_render_texture = function(t, x, y, w, h) drawn[#drawn + 1] = string.format("%s %g %g %g %g", t.name, x, y, w * t.width, h * t.height) end
            get_texture_info = function(name) return { name = name, width = 32, height = 32 } end
            gTextures = { star = { name = "star" } }
            gMarioStates = { [0] = { controller = {}, character = { hudHeadTexture = { name = "icon", width = 16, height = 16 } } } }
            local console = { restricted = function() return false end, animations = function(i, a, e, h) say("animations", i, a and a.run, e and e.run, h and h.run) end,
                meter = function(on) say("meter", on) end, hook = function(n, hook, f) say("hook", n, hook, f()) end, model = function(i, id) say("model", i, id) end }
            local rows, press, stored = {}, {}, { ["option Kept_one"] = "2" }
            console.option = function(name, text, f) rows[#rows + 1], press[#press + 1] = name .. " (" .. text .. ")", f return #rows end
            update_mod_menu_element_name = function(row, name) rows[row] = name end
            mod_storage_load = function(name) return stored[name] end
            mod_storage_save = function(name, value) stored[name] = value end
            select_with(console)
            local function check(what, ...) say(what, ...) end

            -- numbers after coopdx's five, a global for each, a costume of its own model; what isn't given is its character's
            local one = charSelect.character_add("Miss One", { "a", "b" }, "Us", "ff8000", 1001, CT_LUIGI, "O")
            local two = charSelect.character_add("A name that is longer than the console's 31", nil, nil, nil, 1002)
            check("added", one, two, CT_MISS_ONE, charSelect.character_add_costume(one, "One's other", nil, nil, nil, 1003), #charSelect.character_get_full_table())
            local t = charSelect.character_get_current_table(one, 2)
            check("costume", t.name, t.credit, t.color.r, t.color.g, t.model, t.baseChar, t.lifeIcon, t.camScale, t.description)
            check("by name", charSelect.character_get_number_from_string("Miss_One"), charSelect.character_get_number_from_model(1003), charSelect.character_get_number_from_string("none"))
            charSelect.character_add_animations(1003, { run = "one_run" }, nil, { run = 2 })
            charSelect.character_hook_moveset(one, HOOK_MARIO_UPDATE, function() return "moves" end)
            charSelect.character_hook_moveset(CT_TOAD, HOOK_MARIO_UPDATE, function() return "toad's" end)
            check("hooked", charSelect.character_get_full_table()[one].hasMoveset, charSelect.character_get_full_table()[two].hasMoveset)

            -- players: by a character's model and name, with its moves on; coopdx's own without
            charSelect.hook_on_character_change(function(was, now) say("change", was, now) end)
            check("before", charSelect.character_get_current_number(), charSelect.gCSPlayers[0].movesetToggle, charSelect.character_is_vanilla())
            check("other", console.changed(1, true, 0, 1003, "One's other"), charSelect.character_get_current_costume(1), charSelect.gCSPlayers[1].modelId, charSelect.gCSPlayers[1].baseChar)
            check("own", console.changed(0, true, 0, 1002, "A name that is longer than the "), charSelect.character_get_current_number(), charSelect.character_get_current_number(1), charSelect.gCSPlayers[0].saveName)
            check("off", console.changed(1, false, CT_LUIGI), charSelect.gCSPlayers[1].movesetToggle, charSelect.gCSPlayers[1].modelId == E_MODEL_LUIGI)

            -- a health meter, of textures and by a function; and the model changed as it plays
            local function texture(name, w, h) return { name = name, width = w, height = h } end
            charSelect.character_add_health_meter(two, { label = { left = texture("left", 32, 64), right = texture("right", 64, 128) }, pie = { texture("one", 32, 32) } })
            console.draw_meter(0x1FF, 100, 50, 64, 64) console.draw_meter(0xFF, 0, 0, 32, 32) console.draw_meter(0x200, 0, 0, 64, 64) -- (of its pie's eighths only one)
            check("drawn", table.concat(drawn, ", "))
            charSelect.character_add_health_meter(two, function(i, health, ...) say("its own", i, health, ...) end)
            console.draw_meter(0x880, 1, 2, 3, 4)
            charSelect.character_edit(two, nil, nil, nil, nil, 1005) check("edited", charSelect.gCSPlayers[0].modelId)
            charSelect.character_edit(two, nil, nil, nil, nil, 1002) check("and back", charSelect.gCSPlayers[0].modelId, charSelect.character_get_current_table().name)
            check("found still", console.changed(0, true, 0, 1002, "A name that is longer than the "))

            -- options, and what does nothing
            local option = charSelect.add_option("An option", 1, 3)
            check("option", charSelect.get_options_status(option), charSelect.get_option(option).name, charSelect.get_options_status(charSelect.optionTableRef.localMoveset))
            charSelect.set_options_status(option, 2)
            check("set", charSelect.get_options_status(option), charSelect.character_get_voice(1) == nil, charSelect.voice.sound(1, 2) == nil, charSelect.version_get_full().major)
            -- each a row of the mod's menu, which goes round what it can be, says what it's at or why it's locked, and is saved but if it's not to be
            local why
            local kept = charSelect.add_option("Kept one", 0, 2, { "None", "Some", "All" }, { "What it's", "for" }, true)
            local locked = charSelect.add_option("Not kept", 1, 1, nil, nil, false)
            charSelect.get_option(locked).lock = function() return why end
            check("rows", table.concat(rows, ", ")) console.options() check("open", table.concat(rows, ", "))
            press[kept]() press[locked]() check("pressed", rows[kept], rows[locked], charSelect.get_options_status(kept), stored["option Kept_one"], stored["option Not_kept"])
            why = "Locked" press[locked]() press[option]() check("locked", rows[locked], charSelect.get_options_status(locked), rows[option], stored["option An_option"])
            return table.concat(log, "\n")
            "#,
        );
        let said: String = run.eval().unwrap_or_else(|e| panic!("{e}"));
        let expected = "added 5 6 5 2 6\ncostume One's other Us 255 128 1003 1 O 1 a b\nby name 5 5\n\
            animations 0 nil nil nil\nmeter false\nanimations 1 nil nil nil\nanimations 2 nil nil nil\nhook 5 1 moves\nhook 2 1 toad's\nhooked true false\n\
            before 0 false true\nanimations 1 one_run nil 2\nother 5 2 1003 1\nanimations 0 nil nil nil\nmeter false\nchange 0 6\n\
            own 6 6 5 A_name_that_is_longer_than_the_console_s_31_Unknown\nanimations 1 nil nil nil\noff 1 false true\n\
            animations 0 nil nil nil\nmeter true\ndrawn left 100 50 32 64, right 131 50 32 64, one 115 66 32 32, left 0 0 16 32, right 15.5 0 16 32, \
            left 0 0 32 64, right 31 0 32 64, char_select_custom_meter_pie2 15 16 32 32\n\
            animations 0 nil nil nil\nmeter true\nits own 0 2176 1 2 3 4 1 2 3 4\nmodel 0 1005\nanimations 0 nil nil nil\nmeter true\nedited 1005\n\
            model 0 nil\nanimations 0 nil nil nil\nmeter true\nand back 1002 A name that is longer than the console's 31\n\
            animations 0 nil nil nil\nmeter true\nfound still 6\noption 1 An option 1\nset 2 true true 17\n\
            rows An option (), Kept one (What it's for), Not kept ()\nopen An option: 2, Kept one: All, Not kept: On\n\
            pressed Kept one: None Not kept: Off 0 0 nil\nlocked Not kept: Locked 0 An option: 3 3";
        assert_eq!(said.lines().collect::<Vec<_>>(), expected.lines().collect::<Vec<_>>());
    }

    /// Moves are what the player plays otherwise with: a moveset, or actions of the mod's own; not looks, sounds or what's everyone's.
    #[test]
    fn a_character_has_moves_if_its_mod_s_scripts_give_it_some() {
        use Own::{Animations, Moves, Nothing};
        let has = |names: [Own; 3]| ["A", "B", "B2"].iter().zip(names).map(|(n, m)| (n.to_string(), m)).collect::<Vec<_>>();
        // (as most mods add theirs, and their voices)
        let add = "local VOICES, loaded = { [CHAR_SOUND_HAHA] = 'haha.ogg' }\n\
            A, B = smlua_model_util_get_id('a_geo'), smlua_model_util_get_id('b_geo')\n\
            hook_event(HOOK_ON_MODS_LOADED, function()\n\
              a = charSelect.character_add('A', nil, nil, nil, A) b = charSelect.character_add('B', nil, nil, nil, B)\n\
              charSelect.character_add_costume(b, 'B2', nil, nil, nil, smlua_model_util_get_id('b2_geo'))\n\
              charSelect.character_add_voice(A, VOICES) loaded = true\n\
            end)\n\
            hook_event(HOOK_CHARACTER_SOUND, function(m, sound)\n\
              if charSelect.character_get_voice(m) == VOICES then return charSelect.voice.sound(m, sound) end\n\
            end)\n\
            hook_event(HOOK_MARIO_UPDATE, function(m)\n\
              if not loaded then return end\n\
              if charSelect.character_get_voice(m) == VOICES then return charSelect.voice.snore(m) end\n\
            end)\n";
        let with = |more: &str| moves(&format!("{add}{more}"));
        assert_eq!(with(""), (has([Nothing, Nothing, Nothing]), vec![]));
        // a moveset is a character's and its costumes', and can be one of coopdx's
        let hooked = "hook_event(HOOK_ON_MODS_LOADED, function() charSelect.character_hook_moveset(b, HOOK_MARIO_UPDATE, function() end)\n\
            charSelect.character_hook_moveset(CT_LUIGI, HOOK_BEFORE_PHYS_STEP, function() end) end)";
        assert_eq!(with(hooked), (has([Nothing, Moves, Moves]), vec![1]));
        // its actions theirs
        let action = "hook_mario_action(allocate_mario_action(0), function() end)";
        let whose = "local function is_a() return charSelect.character_get_current_number(0) == a end";
        assert_eq!(with(&format!("{hooked}\n{whose}\n{action}")), (has([Nothing, Moves, Moves]), vec![1]));
        // animations are a model's, with moves or alone; a health meter's a picture
        let drawn = "hook_event(HOOK_ON_MODS_LOADED, function() charSelect.character_add_animations(A, { [CHAR_ANIM_RUNNING] = 'run' })\n\
            charSelect.character_add_animations(B) charSelect.character_add_health_meter(b, function() end) end)";
        assert_eq!(with(drawn), (has([Animations, Nothing, Nothing]), vec![]));
        assert_eq!(with(&format!("{drawn}\n{hooked}")), (has([Animations, Moves, Moves]), vec![1]));
        // without a moveset, what its scripts have Mario do can be any's of its characters, if they look who's who
        let jumps = "hook_event(HOOK_MARIO_UPDATE, function(m) charSelect.voice.snore(m) if m.action == ACT_JUMP then set_mario_action(m, ACT_IDLE, 0) end end)";
        let runs = "hook_event(HOOK_BEFORE_PHYS_STEP, function(m) if m.playerIndex == 0 then m.forwardVel = m.forwardVel * 2 end end)";
        let flies = "hook_event(HOOK_MARIO_UPDATE, function(m) if m.playerIndex == 0 then m.vel.y = 9 end end)";
        let helped = "local function spin(m) set_mario_action(m, ACT_IDLE, 0) end\n\
            hook_event(HOOK_MARIO_UPDATE, function(m) if m.action == ACT_JUMP then spin(m) end end)";
        for own in [action, jumps, runs, flies, helped] {
            assert_eq!(with(&format!("{whose}\n{own}")), (has([Moves, Moves, Moves]), vec![]), "{own}");
            assert_eq!(with(own), (has([Nothing, Nothing, Nothing]), vec![]), "everyone's: {own}");
        }
        // looks, sounds, objects and the health aren't moves, whoever's (as Fazbear 64's, the Triple Baka Pack's and Spongebob's)
        for own in ["hook_event(HOOK_ON_INTERACT, function(m) audio_sample_play(S, m.pos, 1) end)", "hook_behavior(nil, OBJ_LIST_GENACTOR, true, function() end, nil)",
            "hook_event(HOOK_MARIO_UPDATE, function(m) if m.vel.y > 10 then m.marioBodyState.eyeState = 6 end end)",
            "hook_event(HOOK_MARIO_UPDATE, function(m) m.health = m.health + 1 end)",
            "hook_event(HOOK_MARIO_UPDATE, function(m) if m.action == ACT_WALKING then smlua_anim_util_set_animation(m.marioObj, 'walk') end end)"] {
            assert_eq!(with(&format!("{whose}\n{own}")), (has([Nothing, Nothing, Nothing]), vec![]), "{own}");
        }
    }
}
