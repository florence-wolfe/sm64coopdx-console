//! The window: host or join; then, for the host, the room code to share, the players in the game and an
//! accept or decline for each who asks to join; for a guest, the host's game; the game's status and log.
//! A host ticks the character packs their console's game is to have (packs.rs), of those in their folder and
//! those made of the Character Select mods in it (library.rs), a character at a time or a mod's at once.
//! It plays the game (play.rs) on another thread, which reports here through channels, with the console
//! on a SummerCart64 (Ares is for testing, from the command line).

use crate::convert::{self, Own};
use crate::download;
use crate::library::{self, Library, Listing};
use crate::link::CHAT_MAX;
use crate::net::Simulation;
use crate::packs;
use crate::play::{self, Event, NAME_MAX, Player, Setup, Ui};
use crate::relay::MAX_GUESTS;
use crate::sync::Have;
use crate::update::{self, Release};
use eframe::egui::{self, Color32, CornerRadius, FontFamily, FontId, Margin, RichText, TextStyle, Vec2};
use sm64coopdx_online_proto::{Code, DEFAULT_APP_PORT, Offered};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, mpsc};
use std::time::Duration;

pub const TITLE: &str = "sm64coopdx console online";
/// The window's icon (its title bar, and the taskbar on Windows and Linux): sm64-splitscreen-online's
/// for now, 128x128 as raw RGBA.
const ICON: &[u8] = include_bytes!("../../packaging/icon-128.rgba");
const ICON_SIZE: u32 = 128;
const LOG_LINES: usize = 500;
const CHAT_LINES: usize = 200;
/// The window's width; its height follows what's in it, as far as the screen has room.
const WIDTH: f32 = 440.0;
/// What the window leaves of the screen as it grows: a menu bar's at the top, a Dock's or taskbar's at the bottom.
const SCREEN_ABOVE: f32 = 40.0;
const SCREEN_BELOW: f32 = 80.0;
const MARGIN: i8 = 24;
const FIELD_MARGIN: Margin = Margin::symmetric(10, 8);
/// The room server new installs use: sm64-splitscreen-online's for now (its netplay/worker takes the same
/// requests as ours), until one of our own is deployed.
const DEFAULT_SERVER: &str = "https://sm64-online-rooms.simbojimbo.workers.dev";
const BAD_ROOM_CODE: &str = "A room code is 8 letters and digits, like K7QX-2M4P.";
const NO_PACKS_FOLDER: &str = "Choose a folder for mods and packs in Settings first: the host's are downloaded into it.";
/// A mod with no characters and no game.
const NOTHING_TO_USE: &str = "Nothing in it the console can use: no characters it could find, and no scripts of a game's.";
/// A mod's game that the player put in the folder, for its guests.
const GUESTS_OWN: &str = "Your guests need this mod in their own folders. Added by its page's address instead (above), their \
                          apps get it by themselves.";

const BACKGROUND: Color32 = Color32::from_rgb(0x16, 0x17, 0x1c);
const CARD: Color32 = Color32::from_rgb(0x22, 0x24, 0x2c);
const FIELD: Color32 = Color32::from_rgb(0x2e, 0x31, 0x3b);
const HOVER: Color32 = Color32::from_rgb(0x3a, 0x3e, 0x4a);
const TEXT: Color32 = Color32::from_rgb(0xec, 0xed, 0xf0);
const MUTED: Color32 = Color32::from_rgb(0x9a, 0xa0, 0xad);
const RED: Color32 = Color32::from_rgb(0xd9, 0x3a, 0x30);
const GREEN: Color32 = Color32::from_rgb(0x2f, 0x9e, 0x5b);
const WARN: Color32 = Color32::from_rgb(0xff, 0x9b, 0x8f);
/// Font weights, for the variable system fonts (macOS); others ignore them.
const BOLD: f32 = 700.0;
const SEMIBOLD: f32 = 600.0;

/// The system's interface font where it's at a known place: egui's own reads thin.
const SYSTEM_FONTS: [&str; 4] = [
    "/System/Library/Fonts/SFNS.ttf",
    "C:\\Windows\\Fonts\\segoeui.ttf",
    "/usr/share/fonts/noto/NotoSans-Regular.ttf", // SteamOS, Arch
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", // Debian, Ubuntu
];

pub fn run() -> eframe::Result {
    // After an update on Windows, the version that started this one is still quitting: its settings are
    // saved, and so read here, once it's gone.
    if let Some(install) = update::install_path() {
        update::clean_up(&install);
    }
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_title(TITLE)
            .with_inner_size([WIDTH, 420.0])
            .with_resizable(false)
            .with_icon(egui::IconData { rgba: ICON.to_vec(), width: ICON_SIZE, height: ICON_SIZE }),
        ..Default::default()
    };
    eframe::run_native(
        TITLE,
        options,
        Box::new(|cc| {
            style(&cc.egui_ctx);
            Ok(Box::new(App::new(cc)))
        }),
    )
}

fn style(ctx: &egui::Context) {
    let mut fonts = egui::FontDefinitions::default();
    if let Some(font) = SYSTEM_FONTS.iter().find_map(|path| std::fs::read(path).ok()) {
        fonts.font_data.insert("system".into(), Arc::new(egui::FontData::from_owned(font)));
        fonts.families.entry(FontFamily::Proportional).or_default().insert(0, "system".into());
    }
    // the weights' △, which of egui's own fonts only its monospace one has
    fonts.families.entry(FontFamily::Proportional).or_default().push("Hack".into());
    ctx.set_fonts(fonts);
    ctx.set_theme(egui::Theme::Dark);
    ctx.all_styles_mut(|style| {
        style.text_styles = [
            (TextStyle::Heading, FontId::proportional(24.0)),
            (TextStyle::Body, FontId::proportional(16.0)),
            (TextStyle::Button, FontId::proportional(16.0)),
            (TextStyle::Small, FontId::proportional(13.0)),
            (TextStyle::Monospace, FontId::monospace(16.0)),
        ]
        .into();
        style.spacing.item_spacing = Vec2::new(8.0, 10.0);
        style.spacing.button_padding = Vec2::new(16.0, 8.0);
        style.spacing.tooltip_width = WIDTH - 32.0; // (egui's 500 is more than the window's)
        let v = &mut style.visuals;
        v.panel_fill = BACKGROUND;
        v.extreme_bg_color = FIELD; // text fields
        v.selection.bg_fill = RED.gamma_multiply(0.6);
        v.selection.stroke.color = TEXT;
        let w = &mut v.widgets;
        for (state, fill) in [(&mut w.noninteractive, CARD), (&mut w.inactive, FIELD), (&mut w.hovered, HOVER), (&mut w.active, HOVER), (&mut w.open, FIELD)] {
            state.bg_fill = fill;
            state.weak_bg_fill = fill;
            state.fg_stroke.color = TEXT;
            state.corner_radius = CornerRadius::same(8);
        }
        w.noninteractive.bg_stroke.color = FIELD; // separators
        w.inactive.bg_stroke = egui::Stroke::NONE;
    });
}

/// A rounded panel, the full width.
fn card(ui: &mut egui::Ui, add: impl FnOnce(&mut egui::Ui)) {
    egui::Frame::new().fill(CARD).corner_radius(12).inner_margin(16).show(ui, |ui| {
        ui.set_width(ui.available_width());
        add(ui);
    });
}

/// A small label over a field or a value.
fn caption(ui: &mut egui::Ui, text: &str) {
    ui.label(RichText::new(text).small().color(MUTED));
}

/// A button filled with a colour, at least `size` (0 high: as high as a text field).
fn solid(ui: &mut egui::Ui, text: &str, fill: Color32, size: Vec2) -> bool {
    let text = RichText::new(text).color(Color32::WHITE).variation(*b"wght", SEMIBOLD);
    let button = egui::Button::new(centered(text)).fill(fill).stroke(egui::Stroke::NONE);
    ui.add(button.min_size(size)).clicked()
}

fn plain(ui: &mut egui::Ui, text: &str, size: Vec2) -> bool {
    ui.add(egui::Button::new(centered(text)).min_size(size)).clicked()
}

/// A button's text in the middle of it, whatever the layout around it.
fn centered<'a>(text: impl Into<egui::Atom<'a>>) -> (egui::Atom<'a>, egui::Atom<'a>, egui::Atom<'a>) {
    (egui::Atom::grow(), text.into(), egui::Atom::grow())
}

/// A line of text that wraps, in a colour.
fn note(ui: &mut egui::Ui, text: impl Into<String>, color: Color32) {
    ui.add(egui::Label::new(RichText::new(text).color(color)).wrap());
}

/// What of a mod the console leaves out, on hover: the first of it.
fn left_out(issues: &[String]) -> String {
    const MOST: usize = 8;
    let more = if issues.len() > MOST { format!("\nand {} more", issues.len() - MOST) } else { String::new() };
    format!("On the console:\n{}{more}", issues[..issues.len().min(MOST)].join("\n"))
}

/// A row with `end` at its right end and `start` on the rest of it, cut short if it's longer.
fn row(ui: &mut egui::Ui, end: impl FnOnce(&mut egui::Ui), start: impl FnOnce(&mut egui::Ui)) {
    ui.horizontal(|ui| {
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            end(ui);
            ui.with_layout(egui::Layout::left_to_right(egui::Align::Center), |ui| {
                ui.style_mut().wrap_mode = Some(egui::TextWrapMode::Truncate);
                start(ui);
            });
        });
    });
}

/// A list's header, after the triangle that folds and opens the list: its rows are for the answer's `body`. Folded at first,
/// then as it was left, also the next time the app runs (egui's memory is kept with its settings). `header` is told which.
fn list<'a>(ui: &'a mut egui::Ui, id: &str, header: impl FnOnce(&mut egui::Ui, bool)) -> egui::collapsing_header::HeaderResponse<'a, ()> {
    let id = egui::Id::new(("list", id));
    let state = egui::collapsing_header::CollapsingState::load_with_default_open(ui.ctx(), id, false);
    let folded = !state.is_open();
    state.show_header(ui, |ui| header(ui, folded))
}

/// A row among lists' headers with no list of its own: it starts where theirs do, after the triangle.
fn listless(ui: &mut egui::Ui, add: impl FnOnce(&mut egui::Ui)) {
    ui.horizontal(|ui| {
        ui.add_space(ui.spacing().indent);
        add(ui);
    });
}

/// A color of the game's texts, by the hex digits in its code: src/pc/djui/djui_text.c's djui_text_parse_color, its alpha left out.
fn game_color(hex: &str) -> Option<Color32> {
    let digits: Vec<u8> = hex.chars().map(|c| c.to_digit(16).map(|d| d as u8)).collect::<Option<_>>()?;
    match digits[..] {
        [] => Some(TEXT),
        [r, g, b] | [r, g, b, _] => Some(Color32::from_rgb(r * 17, g * 17, b * 17)),
        [r, r2, g, g2, b, b2] | [r, r2, g, g2, b, b2, _, _] => Some(Color32::from_rgb(r << 4 | r2, g << 4 | g2, b << 4 | b2)),
        _ => None,
    }
}

/// A line of the game's chat in its colors: `\#rrggbb\` starts one, `\#\` ends it.
fn in_colors(line: &str) -> Vec<(Color32, String)> {
    let mut parts = vec![(TEXT, String::new())];
    let mut rest = line;
    while let Some((before, code)) = rest.split_once("\\#") {
        parts.last_mut().unwrap().1 += before;
        match code.split_once('\\').and_then(|(hex, after)| Some((game_color(hex)?, after))) {
            Some((color, after)) => {
                parts.push((color, String::new()));
                rest = after;
            }
            None => {
                parts.last_mut().unwrap().1 += "\\#";
                rest = code;
            }
        }
    }
    parts.last_mut().unwrap().1 += rest;
    parts.retain(|(_, text)| !text.is_empty());
    parts
}

/// The console's chat: what mods and players say in it, and a field to say something there, or run a mod's command.
fn chat(ui: &mut egui::Ui, game: &mut Game) {
    card(ui, |ui| {
        caption(ui, "CHAT");
        if !game.chat.is_empty() {
            ui.spacing_mut().scroll.dormant_handle_opacity = 0.6; // it may go on above
            egui::ScrollArea::vertical().max_height(160.0).stick_to_bottom(true).auto_shrink([false, true]).show(ui, |ui| {
                ui.spacing_mut().item_spacing.y = 4.0;
                for line in &game.chat {
                    let mut text = egui::text::LayoutJob::default();
                    for (color, part) in in_colors(line) {
                        text.append(&part, 0.0, egui::TextFormat::simple(FontId::proportional(14.0), color));
                    }
                    ui.add(egui::Label::new(text).wrap());
                }
            });
        }
        ui.horizontal(|ui| {
            let field = egui::TextEdit::singleline(&mut game.line)
                .id(egui::Id::new("chat")) // the same with lines above it as without, so that it stays the one that's typed in
                .hint_text("Say something, or /help")
                .char_limit(CHAT_MAX)
                .desired_width(ui.available_width() - 100.0)
                .margin(FIELD_MARGIN);
            let field = ui.add(field);
            let entered = field.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
            let sent = plain(ui, "Send", Vec2::new(ui.available_width(), 0.0));
            if entered || sent {
                field.request_focus(); // for the next
                let line = std::mem::take(&mut game.line).trim().to_string();
                if line.starts_with('/') {
                    game.said(format!("\\#9aa0ad\\{line}")); // (the console says only what comes of it)
                }
                if !line.is_empty() {
                    let _ = game.typed.send(line);
                }
            }
        });
        ui.label(RichText::new("Everyone in the game reads it. Mods' commands start with a /, and /help lists them.").small().color(MUTED));
    });
}

/// How many of a folded list are ticked, at its header's end.
fn ticked_of(ui: &mut egui::Ui, on: usize, of: usize) {
    ui.label(RichText::new(format!("{on} of {of}")).small().color(MUTED));
}

/// Mario's body's triangles up close, as packs.rs's weight counts them (actors/mario in the console's build; 211
/// from 600 units away, where the console draws a simpler Mario).
const MARIO_TRIANGLES: u32 = 773;

/// A count in at most three figures: 773, 1.2K, 12K.
fn abbreviated(n: u32) -> String {
    match n {
        0..1000 => n.to_string(),
        1000..9950 => format!("{:.1}K", f64::from(n) / 1000.0),
        _ => format!("{}K", (n + 500) / 1000),
    }
}

/// A pack's weight, at its row's end (in a right to left layout): its triangles and its size, each in WARN where
/// it's heavy for the console (twice Mario's triangles; half its memory for characters). `several`: its
/// characters', of which this is the heaviest's.
fn weight(ui: &mut egui::Ui, w: &packs::Weight, several: bool) {
    let memory = convert::character_memory() as u32;
    let color = |heavy: bool| if heavy { WARN } else { MUTED };
    let whose = if several { "Its heaviest character: each" } else { "Each" };
    let hover = format!(
        "{whose} frame the console draws {} triangles of it, {:.1} times Mario's {MARIO_TRIANGLES} (fewer for him \
         far off; a pack's characters stay as they are), and it takes {} KB of the {} KB the console has for the \
         players' characters (one that doesn't fit beside the others is Mario until there's room).",
        w.triangles,
        f64::from(w.triangles) / f64::from(MARIO_TRIANGLES),
        w.bytes.div_ceil(1024),
        memory / 1024
    );
    ui.label(RichText::new(format!("{} KB", w.bytes.div_ceil(1024))).small().color(color(w.bytes * 2 > memory))).on_hover_text(&hover);
    ui.label(RichText::new(format!("△ {}", abbreviated(w.triangles))).small().color(color(w.triangles >= 2 * MARIO_TRIANGLES)))
        .on_hover_text(&hover);
}

/// That a character has moves of its own, or animations, at its row's end: or that they couldn't be made, why on hover.
fn own_moves(ui: &mut egui::Ui, own: Own, made: &library::Game) {
    let (what, text) = (own.text(), RichText::new(own.text()).small());
    match &made.pack {
        Ok(_) => {
            let mut about = format!(
                "It has {what} of its own, from its mod's scripts. They're off at first: the pause menu's Player (pause, then R) has a \
                 switch for each character. A host's Mods has one that keeps them off for everyone. A guest has them only with the same \
                 version of the mod in their folder; without it they see this character play as the others do."
            );
            if !made.issues.is_empty() {
                about = format!("{about}\n\n{}", left_out(&made.issues));
            }
            ui.label(text.color(MUTED)).on_hover_text(about);
        }
        Err(why) => {
            ui.label(text.strikethrough().color(WARN)).on_hover_text(format!("Its own {what} couldn't be made, so it plays without them: {why}"));
        }
    }
}

/// The window's contents, within its margins, to scroll when it's not as high as they are: their height, margins and all.
fn contents(ui: &mut egui::Ui, add: impl FnOnce(&mut egui::Ui)) -> f32 {
    ui.spacing_mut().scroll.dormant_handle_opacity = 0.6; // a bar that's there without the pointer over it: there's more below
    let all = egui::ScrollArea::vertical().auto_shrink([false, false]).show(ui, |ui| {
        egui::Frame::new().inner_margin(MARGIN).show(ui, |ui| ui.vertical(add));
    });
    all.content_size.y
}

/// Where the window's top goes, now at `top`, and how high its inside is, under a title bar so high, for contents so high: all of
/// it on its screen (from its top to its bottom, where that's known), so up from where it is if there's too little room below.
fn placed(contents: f32, top: f32, title_bar: f32, screen: Option<egui::Rangef>) -> (f32, f32) {
    let Some(screen) = screen else { return (top, contents.ceil()) };
    let bottom = screen.max - SCREEN_BELOW;
    let height = contents.min(bottom - screen.min - SCREEN_ABOVE - title_bar).ceil();
    (top.min(bottom - height - title_bar), height)
}

/// Sizes the window to its contents, which change with what it shows. (It's moved only then, not from where it's put.)
fn fit_height(ctx: &egui::Context, window: &eframe::Frame, contents: f32) {
    let (inside, whole) = ctx.input(|i| (i.viewport().inner_rect, i.viewport().outer_rect));
    let (Some(inside), Some(whole)) = (inside, whole) else { return };
    let screen = window.winit_window().and_then(|w| w.current_monitor()).map(|m| {
        let top = m.position().y as f32 / ctx.pixels_per_point();
        egui::Rangef::new(top, top + m.size().height as f32 / ctx.pixels_per_point())
    });
    let (top, height) = placed(contents, whole.top(), whole.height() - inside.height(), screen);
    if (inside.height() - height).abs() >= 1.0 {
        ctx.send_viewport_cmd(egui::ViewportCommand::InnerSize(Vec2::new(WIDTH, height)));
        if top < whole.top() {
            ctx.send_viewport_cmd(egui::ViewportCommand::OuterPosition(egui::pos2(whole.left(), top)));
        }
    }
}

struct Settings {
    name: String,
    port: String,
    /// The room server's address.
    server: String,
    /// The SummerCart64's serial port; empty to find it.
    sc64_port: String,
    /// The folder the player keeps character packs in (packs.rs); empty for none.
    packs_folder: String,
    /// The packs ticked for a game the player hosts: their files' paths in the folder (kept one a line).
    packs_ticked: Vec<String>,
}

impl Settings {
    fn load(storage: Option<&dyn eframe::Storage>) -> Settings {
        let get = |key: &str, default: String| storage.and_then(|s| s.get_string(key)).unwrap_or(default);
        Settings {
            name: play::player_name(&get("name", crate::default_name())),
            port: get("port", DEFAULT_APP_PORT.to_string()),
            server: get("server", DEFAULT_SERVER.into()),
            sc64_port: get("sc64_port", String::new()),
            packs_folder: get("packs_folder", String::new()),
            packs_ticked: get("packs_ticked", String::new()).lines().map(String::from).collect(),
        }
    }

    fn save(&self, storage: &mut dyn eframe::Storage) {
        let packs_ticked = self.packs_ticked.join("\n");
        for (key, value) in [
            ("name", &self.name),
            ("port", &self.port),
            ("server", &self.server),
            ("sc64_port", &self.sc64_port),
            ("packs_folder", &self.packs_folder),
            ("packs_ticked", &packs_ticked),
        ] {
            storage.set_string(key, value.clone());
        }
    }

    /// Whether the packs folder is one there is.
    fn packs_folder_chosen(&self) -> bool {
        let folder = self.packs_folder.trim();
        !folder.is_empty() && Path::new(folder).is_dir()
    }

    /// The files of the packs a game is to have: for a host those ticked, of those found in the folder and
    /// in their order, then the ticked characters' moves; for a guest none yet.
    fn packs(&self, found: &crate::library::Listing, host: bool) -> Vec<PathBuf> {
        if !host {
            return vec![];
        }
        let folder = Path::new(self.packs_folder.trim());
        let ticked: Vec<String> = found.all_packs().into_iter().filter(|name| self.packs_ticked.contains(name)).collect();
        let moves = found.moves(&ticked);
        ticked.into_iter().chain(moves).map(|name| folder.join(name)).collect()
    }
}

/// From the game's thread.
enum FromGame {
    Event(Event),
    Knock(String),
    CodeRejected(String),
    /// Guest: the host's character packs, to say yes or no to (which it has already).
    Offer(String, Vec<Offered>, Vec<Have>),
    Ended(Result<String, String>),
}

/// The game's side of the channels: play.rs's Ui.
struct Window {
    to_app: mpsc::Sender<FromGame>,
    answers: mpsc::Receiver<bool>,
    room_codes: mpsc::Receiver<Code>,
    typed: mpsc::Receiver<String>,
    stop: Arc<AtomicBool>,
    ctx: egui::Context,
}

impl Window {
    fn send(&self, message: FromGame) {
        let _ = self.to_app.send(message);
        self.ctx.request_repaint();
    }
}

impl Ui for Window {
    fn report(&mut self, event: Event) {
        self.send(FromGame::Event(event));
    }

    fn ask(&mut self, guest: &str) {
        self.send(FromGame::Knock(guest.into()));
    }

    fn answer(&mut self) -> Option<bool> {
        self.answers.try_recv().ok()
    }

    fn retry_code(&mut self, why: &str) -> Option<Code> {
        self.send(FromGame::CodeRejected(why.into()));
        while !self.stopped() {
            match self.room_codes.recv_timeout(Duration::from_millis(100)) {
                Ok(code) => return Some(code),
                Err(mpsc::RecvTimeoutError::Timeout) => {}
                Err(mpsc::RecvTimeoutError::Disconnected) => break,
            }
        }
        None
    }

    fn typed(&mut self) -> Option<String> {
        self.typed.try_recv().ok()
    }

    fn stopped(&self) -> bool {
        self.stop.load(Ordering::Relaxed)
    }

    fn confirm_packs(&mut self, host: &str, packs: &[Offered], have: &[Have]) {
        self.send(FromGame::Offer(host.into(), packs.to_vec(), have.to_vec()));
    }
}

/// The app's side of a game.
struct Game {
    host: bool,
    from_game: mpsc::Receiver<FromGame>,
    answers: mpsc::Sender<bool>,
    room_codes: mpsc::Sender<Code>,
    typed: mpsc::Sender<String>,
    stop: Arc<AtomicBool>,
    room: Option<Code>,
    /// Host: its packs' mods.
    mods: Vec<String>,
    /// Host: the guests.
    players: Vec<Player>,
    knock: Option<String>,
    code_rejected: Option<String>,
    /// Guest: the host's packs, waiting for a yes or a no.
    offer: Option<(String, Vec<Offered>, Vec<Have>)>,
    /// Guest: the host's name, once connected.
    playing: Option<String>,
    status: Option<String>,
    /// The console's chat's lines, and what's being typed for it.
    chat: Vec<String>,
    line: String,
    ended: Option<Result<String, String>>,
}

impl Game {
    fn said(&mut self, line: String) {
        self.chat.push(line);
        if self.chat.len() > CHAT_LINES {
            self.chat.remove(0);
        }
    }
}

/// A newer release (update.rs).
enum Update {
    Available(Release),
    Downloading(Release),
    /// Downloaded and checked: installing it is left, which quits the app.
    Ready(Release, PathBuf),
}

/// From the threads that check for and download updates.
enum FromUpdate {
    Found(Release),
    Downloaded(Release, Result<PathBuf, String>),
}

struct App {
    settings: Settings,
    /// The room code to join, as typed.
    code: String,
    game: Option<Game>,
    /// The player's folder (its path as it was given), looked in by a thread of its own, and what's in it.
    library: Option<(String, Library)>,
    listing: Listing,
    log: Vec<String>,
    problem: Option<String>,
    update: Option<Update>,
    update_to_app: mpsc::Sender<FromUpdate>,
    from_update: mpsc::Receiver<FromUpdate>,
    /// A mod's address, as typed, and those being downloaded into the folder (download.rs); and what the folder's
    /// downloaded, as its index has it.
    mod_address: String,
    downloading: Vec<String>,
    downloads_to_app: mpsc::Sender<(String, Result<download::Downloaded, String>)>,
    from_downloads: mpsc::Receiver<(String, Result<download::Downloaded, String>)>,
    downloaded: Vec<download::Downloaded>,
}

impl App {
    fn new(cc: &eframe::CreationContext) -> App {
        let (update_to_app, from_update) = mpsc::channel();
        let (downloads_to_app, from_downloads) = mpsc::channel();
        // Only installed builds update (not ones run from cargo's target folder).
        if update::install_path().is_some() {
            let (to_app, ctx) = (update_to_app.clone(), cc.egui_ctx.clone());
            std::thread::spawn(move || {
                if let Ok(Some(release)) = update::check() {
                    let _ = to_app.send(FromUpdate::Found(release));
                    ctx.request_repaint();
                }
            });
        }
        // Left by the install script if the last update couldn't be installed.
        let problem = update::take_failure_notice().map(|why| format!("The last update failed: {why}"));
        App {
            settings: Settings::load(cc.storage),
            code: String::new(),
            game: None,
            library: None,
            listing: Listing::default(),
            log: vec![],
            problem,
            update: None,
            update_to_app,
            from_update,
            mod_address: String::new(),
            downloading: vec![],
            downloads_to_app,
            from_downloads,
            downloaded: vec![],
        }
    }

    /// Mods downloaded, or not.
    fn receive_downloads(&mut self) {
        while let Ok((page, result)) = self.from_downloads.try_recv() {
            self.downloading.retain(|p| *p != page);
            match result {
                Ok(d) => self.log(format!("Downloaded {} ({}).", d.page, d.file)),
                Err(why) => self.problem = Some(format!("The mod couldn't be downloaded: {why}")),
            }
            self.downloaded = download::index(Path::new(self.settings.packs_folder.trim()));
        }
    }

    /// The field for a mod's address and its button, and the downloads going on.
    fn add_mod(&mut self, ui: &mut egui::Ui) {
        caption(ui, "ADD A MOD BY ITS PAGE'S ADDRESS");
        ui.horizontal(|ui| {
            let field = egui::TextEdit::singleline(&mut self.mod_address)
                .hint_text("https://mods.sm64coopdx.com/mods/...")
                .desired_width(ui.available_width() - 100.0)
                .margin(FIELD_MARGIN);
            let field = ui.add(field);
            let entered = field.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
            let page = self.mod_address.trim().to_string();
            let add = ui.add_enabled_ui(!page.is_empty(), |ui| plain(ui, "Add", Vec2::new(ui.available_width(), 0.0))).inner;
            if !page.is_empty() && (add || entered) && !self.downloading.contains(&page) {
                let folder = PathBuf::from(self.settings.packs_folder.trim());
                let (to_app, ctx) = (self.downloads_to_app.clone(), ui.ctx().clone());
                self.downloading.push(page.clone());
                self.mod_address.clear();
                std::thread::spawn(move || {
                    let result = download::add(&page, &folder);
                    let _ = to_app.send((page, result));
                    ctx.request_repaint();
                });
            }
        });
        for page in &self.downloading {
            ui.horizontal(|ui| {
                ui.spinner();
                ui.label(RichText::new(format!("Downloading {page}...")).small().color(MUTED));
            });
        }
    }

    fn receive_update(&mut self) {
        while let Ok(message) = self.from_update.try_recv() {
            self.update = Some(match message {
                FromUpdate::Found(release) => Update::Available(release),
                FromUpdate::Downloaded(release, Ok(path)) => Update::Ready(release, path),
                FromUpdate::Downloaded(release, Err(why)) => {
                    self.problem = Some(format!("Update failed: {why}"));
                    Update::Available(release)
                }
            });
        }
    }

    /// The update button: download (and check) an available update, or install a downloaded one by
    /// quitting.
    fn update_clicked(&mut self, ctx: &egui::Context) {
        let Some(install) = update::install_path() else { return };
        match self.update.take() {
            Some(Update::Available(release)) => {
                self.update = Some(Update::Downloading(release.clone()));
                let (to_app, ctx) = (self.update_to_app.clone(), ctx.clone());
                std::thread::spawn(move || {
                    let result = update::download(&release, &install);
                    let _ = to_app.send(FromUpdate::Downloaded(release, result));
                    ctx.request_repaint();
                });
            }
            Some(Update::Ready(release, path)) => match update::install(&path, &install) {
                // The new version opens once this one has quit (on Windows, it has been started).
                Ok(()) => ctx.send_viewport_cmd(egui::ViewportCommand::Close),
                Err(why) => {
                    self.problem = Some(format!("Update failed: {why}"));
                    self.update = Some(Update::Ready(release, path));
                }
            },
            other => self.update = other,
        }
    }

    /// A newer release, on the menu only: installing it quits the app, which would end a game. A release
    /// is the app and the ROM, and the ROM is the player's to put on the SD card: the offer says so.
    fn update_offer(&mut self, ui: &mut egui::Ui) {
        let (release, text, button) = match &self.update {
            None => return,
            Some(Update::Available(r)) => (r, format!("Version {} is out.", r.version), Some(("Update", FIELD))),
            Some(Update::Downloading(r)) => (r, format!("Downloading version {}...", r.version), None),
            Some(Update::Ready(r, _)) => (r, format!("Version {} is ready.", r.version), Some(("Restart to update", GREEN))),
        };
        let page = release.page.clone();
        let mut clicked = false;
        let height = 36.0;
        card(ui, |ui| {
            ui.horizontal(|ui| {
                ui.set_min_height(height); // the button's, so the text centers beside it
                ui.label(RichText::new(text).color(TEXT));
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| match button {
                    Some((label, fill)) => clicked = solid(ui, label, fill, Vec2::new(0.0, height)),
                    None => {
                        ui.spinner();
                    }
                });
            });
            ui.horizontal_wrapped(|ui| {
                ui.spacing_mut().item_spacing.x = 0.0;
                ui.label(RichText::new("Every console needs this version's ROM too. ").small().color(MUTED));
                ui.hyperlink_to(RichText::new("Get its patch").small(), page);
            });
        });
        if clicked {
            self.update_clicked(ui.ctx());
        }
    }

    fn log(&mut self, line: String) {
        self.log.push(line);
        if self.log.len() > LOG_LINES {
            self.log.remove(0);
        }
    }

    fn start(&mut self, host: bool, ctx: &egui::Context) {
        self.problem = None;
        let name = self.settings.name.trim().to_string();
        if name.is_empty() {
            self.problem = Some("Type your name first.".into());
            return;
        }
        let server = self.settings.server.trim().to_string();
        if server.is_empty() {
            self.problem = Some("Set the room server in Settings first.".into());
            return;
        }
        if !host && !self.settings.packs_folder_chosen() {
            self.problem = Some(NO_PACKS_FOLDER.into());
            return;
        }
        let code = if host {
            None
        } else {
            match Code::parse(&self.code) {
                Some(code) => Some(code),
                None => {
                    self.problem = Some(BAD_ROOM_CODE.into());
                    return;
                }
            }
        };
        let Ok(port) = self.settings.port.trim().parse() else {
            self.problem = Some("Check the UDP port in Settings.".into());
            return;
        };
        if let Some(game) = &self.game {
            game.stop.store(true, Ordering::Relaxed);
        }

        let setup = Setup {
            host,
            server,
            code,
            name,
            accept_all: false,
            ares_port: 0, // not used with the SummerCart64
            ares_symbols: None,
            port,
            sim: Simulation::default(),
            sc64: true,
            sc64_port: (!self.settings.sc64_port.is_empty()).then(|| self.settings.sc64_port.clone()),
            isv_log: None,
            packs: self.settings.packs(&self.listing, host),
            packs_folder: (!host).then(|| PathBuf::from(self.settings.packs_folder.trim())),
        };
        let (to_app, from_game) = mpsc::channel();
        let (answers, answers_in) = mpsc::channel();
        let (room_codes, room_codes_in) = mpsc::channel();
        let (typed, typed_in) = mpsc::channel();
        let stop = Arc::new(AtomicBool::new(false));
        let mut window = Window { to_app, answers: answers_in, room_codes: room_codes_in, typed: typed_in, stop: stop.clone(), ctx: ctx.clone() };
        std::thread::spawn(move || {
            let end = play::play(&setup, &mut window);
            window.send(FromGame::Ended(end));
        });
        self.log.clear();
        self.game = Some(Game {
            host,
            from_game,
            answers,
            room_codes,
            typed,
            stop,
            room: None,
            mods: vec![],
            players: vec![],
            knock: None,
            code_rejected: None,
            offer: None,
            playing: None,
            status: None,
            chat: vec![],
            line: String::new(),
            ended: None,
        });
    }

    /// What the game's thread has said since the last frame.
    fn receive(&mut self) {
        let Some(game) = &mut self.game else { return };
        let mut lines = vec![];
        while let Ok(message) = game.from_game.try_recv() {
            match message {
                FromGame::Event(Event::Log(line)) => lines.push(line),
                FromGame::Event(Event::Room(code)) => game.room = Some(code),
                FromGame::Event(Event::Mods(mods)) => game.mods = mods,
                FromGame::Event(Event::Players(players)) => game.players = players,
                FromGame::Event(Event::Playing(name)) => {
                    lines.push(format!("Playing in {name}'s game."));
                    game.playing = Some(name);
                }
                FromGame::Event(Event::Status(line)) => game.status = Some(line),
                FromGame::Event(Event::Chat(line)) => game.said(line),
                FromGame::Knock(name) => {
                    lines.push(format!("{name} wants to join."));
                    game.knock = Some(name);
                }
                FromGame::CodeRejected(why) => {
                    lines.push(why.clone());
                    game.code_rejected = Some(why);
                }
                FromGame::Offer(host, packs, have) => {
                    lines.push(format!("{host}'s game has {} pack{}.", packs.len(), if packs.len() == 1 { "" } else { "s" }));
                    game.offer = Some((host, packs, have));
                }
                FromGame::Ended(end) => {
                    lines.push(match &end {
                        Ok(why) | Err(why) => why.clone(),
                    });
                    game.ended = Some(end);
                }
            }
        }
        for line in lines {
            self.log(line);
        }
    }

    fn menu(&mut self, ui: &mut egui::Ui) {
        self.update_offer(ui);
        note(ui, "Start the game from your SummerCart64's SD card, with the cartridge's USB plugged into this computer.", MUTED);
        ui.add_space(4.0);
        caption(ui, "YOUR NAME");
        ui.horizontal(|ui| {
            let field = egui::TextEdit::singleline(&mut self.settings.name).char_limit(NAME_MAX).desired_width(120.0).margin(FIELD_MARGIN);
            if ui.add(field).changed() {
                self.settings.name = play::player_name(&self.settings.name);
            }
            ui.label(RichText::new(format!("Up to {NAME_MAX} letters, digits, - or _")).small().color(MUTED));
        });
        self.packs_list(ui);
        ui.add_space(4.0);
        if solid(ui, "Host a game", RED, Vec2::new(ui.available_width(), 44.0)) {
            self.start(true, ui.ctx());
        }
        {
            ui.add_space(4.0);
            ui.separator();
            caption(ui, "OR JOIN WITH A ROOM CODE");
            // a guest gets the host's packs into their folder: none chosen, no joining
            let can_join = self.settings.packs_folder_chosen();
            ui.horizontal(|ui| {
                let field = egui::TextEdit::singleline(&mut self.code)
                    .hint_text("K7QX-2M4P")
                    .font(TextStyle::Monospace)
                    .desired_width(ui.available_width() - 100.0)
                    .margin(FIELD_MARGIN);
                let field = ui.add(field);
                let entered = field.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
                let join = ui.add_enabled_ui(can_join, |ui| plain(ui, "Join", Vec2::new(ui.available_width(), 0.0))).inner;
                if can_join && (join || entered) {
                    self.start(false, ui.ctx());
                }
            });
            if !can_join {
                ui.label(RichText::new(NO_PACKS_FOLDER).small().color(WARN));
            }
        }
        let ended = self.game.as_ref().and_then(|g| g.ended.as_ref());
        if let Some(why) = self.problem.as_ref().or(ended.and_then(|e| e.as_ref().err())) {
            ui.add_space(4.0);
            let why = why.clone();
            let mut cleared = false;
            card(ui, |ui| {
                // its button to clear it first, at the right: the text wraps in what's left of it
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Min), |ui| {
                    cleared = ui.button("×").on_hover_text("Clear").clicked();
                    ui.with_layout(egui::Layout::top_down(egui::Align::Min), |ui| note(ui, why, WARN));
                });
            });
            if cleared {
                // with the game that ended on it; the log stays
                self.problem = None;
                self.game = None;
            }
        }
    }

    /// The packs in the player's folder and the mods' characters, each with its tick (a mod's too, for all of its),
    /// as the folder's thread finds them; what it's making, and what it couldn't.
    fn packs_list(&mut self, ui: &mut egui::Ui) {
        let folder = self.settings.packs_folder.trim().to_string();
        if self.library.as_ref().map(|l| &l.0) != (!folder.is_empty()).then_some(&folder) {
            let ctx = ui.ctx().clone();
            self.library = (!folder.is_empty()).then(|| (folder.clone(), Library::watch(PathBuf::from(&folder), move || ctx.request_repaint())));
            self.listing = Listing::default();
        }
        if let Some((_, library)) = &self.library {
            self.listing = library.listing();
            if self.downloaded.is_empty() {
                self.downloaded = download::index(Path::new(&folder));
            }
        }
        if !self.settings.packs_folder_chosen() {
            return;
        }
        ui.add_space(4.0);
        self.add_mod(ui);
        let mods: Vec<&library::Mod> = self.listing.mods.iter().collect();
        if self.listing.packs.is_empty() && mods.is_empty() && self.listing.received.is_empty() {
            return;
        }
        ui.add_space(4.0);
        let all = self.listing.all_packs();
        let ticked = all.iter().filter(|path| self.settings.packs_ticked.contains(path)).count();
        caption(ui, &format!("PACKS WHEN YOU HOST: {ticked} OF {}", all.len()));
        let ticks = &mut self.settings.packs_ticked;
        let tick = |ticks: &mut Vec<String>, path: &String, on: bool| {
            ticks.retain(|other| other != path);
            if on {
                ticks.push(path.clone());
            }
        };
        let mut delete: Option<String> = None; // a received pack
        let mut remove: Option<String> = None; // a downloaded mod's file
        let downloaded = &self.downloaded;
        let weights = &self.listing.weights;
        ui.scope(|ui| {
            // Boxes to tick (as round as the window's buttons they'd read as pick one), and for a list too
            // long to show whole, a scroll bar that's there without the pointer over it, beside the rows' ends.
            let widgets = &mut ui.visuals_mut().widgets;
            for state in [&mut widgets.inactive, &mut widgets.hovered, &mut widgets.active] {
                state.corner_radius = CornerRadius::same(4);
            }
            ui.spacing_mut().scroll.dormant_handle_opacity = 0.6;
            ui.spacing_mut().scroll.floating_allocated_width = 8.0;
            egui::ScrollArea::vertical().max_height(200.0).auto_shrink([false, true]).show(ui, |ui| {
                for m in &mods {
                    let game_pack = m.game.as_ref().and_then(|g| g.pack.as_ref().ok());
                    let packs: Vec<&String> = m.characters.iter().filter_map(|c| c.pack.as_ref().ok()).chain(game_pack).collect();
                    let on = packs.iter().filter(|p| ticks.contains(p)).count();
                    let mut all_on = !packs.is_empty() && on == packs.len();
                    let empty = m.characters.is_empty() && m.game.is_none();
                    // one with nothing the console can use struck out, why on hover
                    let nothing = m.state == library::State::Done && empty;
                    let mut name = RichText::new(&m.name).variation(*b"wght", SEMIBOLD);
                    if nothing {
                        name = name.strikethrough();
                    }
                    let from = downloaded.iter().find(|d| d.file == m.file);
                    let header = |ui: &mut egui::Ui, folded: bool| {
                        let end = |ui: &mut egui::Ui| {
                            if let Some(d) = from
                                && ui.small_button("×").on_hover_text(format!("Delete it (from {})", d.page)).clicked()
                            {
                                remove = Some(d.file.clone());
                            }
                            if folded && packs.len() > 1 {
                                ticked_of(ui, on, packs.len());
                            }
                        };
                        let start = |ui: &mut egui::Ui| {
                            let header = egui::Checkbox::new(&mut all_on, name).indeterminate(on > 0 && on < packs.len());
                            let mut header = ui.add_enabled(!packs.is_empty(), header);
                            let mut why = vec![];
                            if nothing {
                                why.push(NOTHING_TO_USE.to_string());
                            }
                            if !m.errors.is_empty() {
                                why.push(format!("Some of its scripts failed:\n{}", m.errors.join("\n")));
                            }
                            if let Some(d) = from {
                                why.push(format!("From {}\n{}\nSHA-256 {}", d.page, d.from, d.sha256));
                            }
                            if !why.is_empty() {
                                header = header.on_hover_text(why.join("\n\n")).on_disabled_hover_text(why.join("\n\n"));
                            }
                            if header.changed() {
                                for p in &packs {
                                    tick(ticks, p, all_on);
                                }
                            }
                        };
                        ui.vertical(|ui| {
                            row(ui, end, start);
                            match &m.state {
                                library::State::Converting { done, of } => {
                                    ui.horizontal(|ui| {
                                        ui.spinner();
                                        let what = if *of == 0 { "Reading it...".to_string() } else { format!("Making its packs: {} of {of}...", done + 1) };
                                        ui.label(RichText::new(what).small().color(MUTED));
                                    });
                                }
                                library::State::Failed(why) => note(ui, format!("Its packs couldn't be made: {why}"), WARN),
                                library::State::Done => {}
                            }
                        });
                    };
                    if empty {
                        listless(ui, |ui| header(ui, false));
                        continue;
                    }
                    list(ui, &m.file, header).body(|ui| {
                        if let Some(g) = &m.game {
                            let what = match g.levels.len() {
                                0 => "Its game".to_string(),
                                1 => "Its game, with its level".into(),
                                n => format!("Its game, with its {n} levels"),
                            };
                            match &g.pack {
                                Ok(path) => {
                                    let mut about = vec!["Your console has it, switched off: the pause menu's Mods (pause, then R) turns it on.".to_string()];
                                    if from.is_none() {
                                        about.push(GUESTS_OWN.into());
                                    }
                                    if !g.levels.is_empty() {
                                        about.push(format!("Its levels: {}", g.levels.join(", ")));
                                    }
                                    if !g.issues.is_empty() {
                                        about.push(left_out(&g.issues));
                                    }
                                    let mut on = ticks.contains(path);
                                    if ui.checkbox(&mut on, what).on_hover_text(about.join("\n\n")).changed() {
                                        tick(ticks, path, on);
                                    }
                                }
                                Err(why) => {
                                    let mut off = false;
                                    let row = egui::Checkbox::new(&mut off, RichText::new(what).strikethrough());
                                    ui.add_enabled(false, row).on_disabled_hover_text(format!("Its pack couldn't be made: {why}"));
                                }
                            }
                        }
                        for c in &m.characters {
                            let name = match &c.costume_of {
                                Some(of) => format!("{} ({of})", c.name),
                                None => c.name.clone(),
                            };
                            match &c.pack {
                                Ok(path) => row(
                                    ui,
                                    |ui| {
                                        if let Some(w) = weights.get(path) {
                                            weight(ui, w, false);
                                        }
                                        if let Some(made) = m.moves.as_ref().filter(|_| c.own.any()) {
                                            own_moves(ui, c.own, made);
                                        }
                                    },
                                    |ui| {
                                        let mut on = ticks.contains(path);
                                        let mut check = ui.checkbox(&mut on, name);
                                        if !c.issues.is_empty() {
                                            check = check.on_hover_text(format!("On the console:\n{}", c.issues.join("\n")));
                                        }
                                        if check.changed() {
                                            tick(ticks, path, on);
                                        }
                                    },
                                ),
                                Err(why) => {
                                    // struck out (too big for the console, most often), why on hover
                                    let mut off = false;
                                    let row = egui::Checkbox::new(&mut off, RichText::new(name).strikethrough());
                                    ui.add_enabled(false, row).on_disabled_hover_text(format!("Its pack couldn't be made: {why}"));
                                }
                            }
                        }
                    });
                }
                for name in &self.listing.packs {
                    let end = |ui: &mut egui::Ui| {
                        if let Some(w) = weights.get(name) {
                            weight(ui, w, true);
                        }
                    };
                    let start = |ui: &mut egui::Ui| {
                        let mut on = ticks.contains(name);
                        if ui.checkbox(&mut on, name.strip_suffix(".pack").unwrap_or(name)).changed() {
                            tick(ticks, name, on);
                        }
                    };
                    listless(ui, |ui| row(ui, end, start));
                }
                let received = &self.listing.received;
                if !received.is_empty() {
                    let on = received.iter().filter(|r| ticks.contains(&r.pack)).count();
                    let mut all_on = on == received.len();
                    let start = |ui: &mut egui::Ui| {
                        let header = egui::Checkbox::new(&mut all_on, RichText::new("Received from other hosts").variation(*b"wght", SEMIBOLD))
                            .indeterminate(on > 0 && on < received.len());
                        if ui.add(header).changed() {
                            for r in received {
                                tick(ticks, &r.pack, all_on);
                            }
                        }
                    };
                    let end = |ui: &mut egui::Ui, folded: bool| {
                        if folded && received.len() > 1 {
                            ticked_of(ui, on, received.len());
                        }
                    };
                    list(ui, "/received", |ui, folded| row(ui, |ui| end(ui, folded), start)).body(|ui| {
                        for r in received {
                            let name = if r.characters.is_empty() { r.pack.clone() } else { r.characters.join(", ") };
                            // its × at the row's end, and a long list of characters cut short (whole on hover)
                            row(
                                ui,
                                |ui| {
                                    if ui.small_button("×").on_hover_text("Delete it (a host who has it sends it again)").clicked() {
                                        delete = Some(r.pack.clone());
                                    }
                                    if let Some(w) = weights.get(&r.pack) {
                                        weight(ui, w, r.characters.len() > 1);
                                    }
                                },
                                |ui| {
                                    let mut on = ticks.contains(&r.pack);
                                    if ui.checkbox(&mut on, &name).on_hover_text(&name).changed() {
                                        tick(ticks, &r.pack, on);
                                    }
                                },
                            );
                        }
                    });
                }
            });
        });
        if let Some(file) = remove {
            if let Err(why) = download::remove(Path::new(&folder), &file) {
                self.problem = Some(why);
            }
            self.downloaded = download::index(Path::new(&folder));
        }
        if let Some(pack) = delete
            && let Some((_, library)) = &self.library
        {
            match library.delete(&pack) {
                Ok(()) => {
                    self.settings.packs_ticked.retain(|p| *p != pack);
                    self.listing = library.listing();
                }
                Err(why) => self.problem = Some(why),
            }
        }
        ui.label(RichText::new("Each guest's app is sent them as the guest joins, once the guest says yes.").small().color(MUTED));
    }

    fn playing(&mut self, ui: &mut egui::Ui) {
        let step = self.log.last().cloned().unwrap_or_default();
        let Some(game) = &mut self.game else { return };
        if game.host {
            if let Some(code) = game.room {
                card(ui, |ui| {
                    caption(ui, "ROOM CODE");
                    ui.horizontal(|ui| {
                        ui.label(RichText::new(code.to_string()).monospace().size(30.0).color(TEXT));
                        if ui.button("Copy").clicked() {
                            ui.ctx().copy_text(code.to_string());
                        }
                    });
                    note(ui, "Send it to the others: they join with it, now or while you play.", MUTED);
                    if !game.mods.is_empty() {
                        note(ui, play::switch_on(&game.mods), TEXT);
                    }
                    ui.add_space(4.0);
                    caption(ui, &format!("PLAYERS · {} OF {}", game.players.len() + 1, MAX_GUESTS + 1));
                    ui.label(RichText::new(format!("{} (you)", self.settings.name)).color(TEXT));
                    for p in &game.players {
                        let how = match (p.connected, p.lost, p.ping_ms, p.fetch) {
                            (false, ..) => "connecting...".to_string(),
                            (true, true, ..) => "connection lost".to_string(),
                            (true, false, _, Some(fetch)) => crate::sync::fetch_text(fetch),
                            (true, false, Some(ms), None) => format!("{ms:.0} ms"),
                            (true, false, None, None) => String::new(),
                        };
                        ui.horizontal(|ui| {
                            ui.label(RichText::new(&p.name).color(TEXT));
                            ui.label(RichText::new(how).small().color(if p.lost { WARN } else { MUTED }));
                        });
                    }
                });
            }
        } else if let Some(name) = &game.playing {
            card(ui, |ui| {
                caption(ui, "PLAYING IN THE GAME OF");
                ui.label(RichText::new(name).size(26.0).variation(*b"wght", BOLD).color(TEXT));
                if let Some(status) = &game.status {
                    ui.label(RichText::new(status).small().color(MUTED));
                }
            });
        }
        if game.room.is_some() || game.playing.is_some() {
            chat(ui, game);
        }
        // The latest step, so it doesn't look stuck while it waits (for the console, the other players).
        if game.playing.is_none() && game.room.is_none() {
            ui.horizontal(|ui| {
                ui.spinner();
                note(ui, step, MUTED);
            });
        } else {
            note(ui, step, MUTED);
        }
        if let Some((host, packs, have)) = game.offer.clone() {
            card(ui, |ui| {
                let s = if packs.len() == 1 { "" } else { "s" };
                ui.label(RichText::new(format!("{host}'s game has {} pack{s}:", packs.len())).variation(*b"wght", SEMIBOLD).color(TEXT));
                ui.spacing_mut().scroll.dormant_handle_opacity = 0.6; // a list that may go on below
                egui::ScrollArea::vertical().max_height(120.0).auto_shrink([false, true]).show(ui, |ui| {
                    for (p, have) in packs.iter().zip(&have) {
                        // one made of a mod the host downloaded: made here of the same file, from the mod's page
                        let size = match (*have, &p.source) {
                            (Have::Yes, _) => "you have it".to_string(),
                            (Have::Without, _) => "you play without them: your folder needs the same version of the mod".to_string(),
                            (Have::No, Some(_)) => "made here of its mod, from mods.sm64coopdx.com".to_string(),
                            (Have::No, None) => crate::sync::size_text(p.size as usize),
                        };
                        ui.horizontal_wrapped(|ui| {
                            ui.label(RichText::new(&p.description).color(TEXT));
                            ui.label(RichText::new(size).small().color(MUTED));
                        });
                    }
                });
                let bytes: usize = packs.iter().zip(&have).filter(|(p, h)| **h == Have::No && p.source.is_none()).map(|(p, _)| p.size as usize).sum();
                let kept = have.iter().filter(|&&h| h == Have::Yes).count();
                let what = match (bytes, kept) {
                    (0, _) => "Only its mods to download, from mods.sm64coopdx.com.".to_string(), // (with none to get there's no question)
                    (_, 0) => format!("{} to download, into your packs folder.", crate::sync::size_text(bytes)),
                    (_, k) => format!("{} to download, into your packs folder ({k} you have already).", crate::sync::size_text(bytes)),
                };
                note(ui, what, MUTED);
                ui.horizontal(|ui| {
                    let half = Vec2::new((ui.available_width() - 8.0) / 2.0, 0.0);
                    for (accept, clicked) in [(true, solid(ui, "Accept and join", GREEN, half)), (false, plain(ui, "Decline", half))] {
                        if clicked {
                            let _ = game.answers.send(accept);
                            game.offer = None;
                        }
                    }
                });
            });
        }
        if let Some(name) = game.knock.clone() {
            card(ui, |ui| {
                ui.label(RichText::new(format!("{name} wants to join.")).variation(*b"wght", SEMIBOLD).color(TEXT));
                ui.horizontal(|ui| {
                    let half = Vec2::new((ui.available_width() - 8.0) / 2.0, 0.0);
                    for (accept, clicked) in [(true, solid(ui, "Accept", GREEN, half)), (false, plain(ui, "Decline", half))] {
                        if clicked {
                            let _ = game.answers.send(accept);
                            game.knock = None;
                        }
                    }
                });
            });
        }
        if let Some(why) = game.code_rejected.clone() {
            card(ui, |ui| {
                note(ui, why, WARN);
                ui.horizontal(|ui| {
                    let field = egui::TextEdit::singleline(&mut self.code)
                        .hint_text("K7QX-2M4P")
                        .font(TextStyle::Monospace)
                        .desired_width(ui.available_width() - 120.0)
                        .margin(FIELD_MARGIN);
                    ui.add(field);
                    if plain(ui, "Try again", Vec2::new(ui.available_width(), 0.0)) {
                        match Code::parse(&self.code) {
                            Some(code) => {
                                let _ = game.room_codes.send(code);
                                game.code_rejected = None;
                            }
                            None => game.code_rejected = Some(BAD_ROOM_CODE.into()),
                        }
                    }
                });
            });
        }
        ui.add_space(4.0);
        if plain(ui, "Leave", Vec2::new(120.0, 0.0)) {
            game.stop.store(true, Ordering::Relaxed);
        }
    }

    fn settings(&mut self, ui: &mut egui::Ui, window: &eframe::Frame) {
        egui::CollapsingHeader::new(RichText::new("Settings").color(MUTED)).show(ui, |ui| {
            caption(ui, "ROOM SERVER");
            ui.add(egui::TextEdit::singleline(&mut self.settings.server).desired_width(f32::INFINITY).margin(FIELD_MARGIN));
            caption(ui, "UDP PORT");
            ui.add(egui::TextEdit::singleline(&mut self.settings.port).desired_width(120.0).margin(FIELD_MARGIN));
            caption(ui, "SUMMERCART64 PORT");
            let chosen = &mut self.settings.sc64_port;
            let shown = if chosen.is_empty() { "Automatic".to_string() } else { chosen.clone() };
            egui::ComboBox::from_id_salt("sc64_port").selected_text(shown).width(ui.available_width()).show_ui(ui, |ui| {
                ui.selectable_value(chosen, String::new(), "Automatic");
                for port in crate::sc64::usb_ports() {
                    ui.selectable_value(chosen, port.clone(), port);
                }
            });
            caption(ui, "MODS AND PACKS FOLDER");
            ui.horizontal(|ui| {
                let field = egui::TextEdit::singleline(&mut self.settings.packs_folder);
                let mut changed = ui.add(field.desired_width(ui.available_width() - 120.0).margin(FIELD_MARGIN)).changed();
                // the system's folder chooser, over the window
                if plain(ui, "Choose...", Vec2::new(ui.available_width(), 0.0))
                    && let Some(folder) = rfd::FileDialog::new().set_parent(window).pick_folder()
                {
                    self.settings.packs_folder = folder.display().to_string();
                    changed = true;
                }
                if changed {
                    // looked in, and listed above, from the next frame on
                    ui.ctx().request_repaint();
                }
            });
            let folder = Path::new(self.settings.packs_folder.trim());
            if !folder.as_os_str().is_empty() && !folder.is_dir() {
                ui.label(RichText::new("That folder isn't there.").small().color(WARN));
            } else if folder.is_dir() && self.listing.packs.is_empty() && self.listing.mods.is_empty() {
                ui.label(RichText::new("No mods or character packs in it (folders or zips).").small().color(MUTED));
            } else if folder.is_dir() {
                let made = folder.join(library::CONVERTED);
                ui.label(RichText::new(format!("The mods' packs are made into {}.", made.display())).small().color(MUTED));
            }
            caption(ui, &format!("VERSION {}", env!("CARGO_PKG_VERSION")));
        });
    }

    fn log_view(&self, ui: &mut egui::Ui) {
        if self.log.is_empty() {
            return;
        }
        egui::CollapsingHeader::new(RichText::new("Log").color(MUTED)).show(ui, |ui| {
            egui::ScrollArea::vertical().max_height(180.0).stick_to_bottom(true).auto_shrink([false, true]).show(ui, |ui| {
                for line in &self.log {
                    ui.add(egui::Label::new(RichText::new(line).small().color(MUTED)).wrap());
                }
            });
            // To send along when something doesn't work.
            if ui.button("Copy log").clicked() {
                ui.ctx().copy_text(self.log.join("\n"));
            }
        });
    }
}

impl eframe::App for App {
    fn ui(&mut self, ui: &mut egui::Ui, window: &mut eframe::Frame) {
        self.receive();
        self.receive_update();
        self.receive_downloads();
        let height = egui::CentralPanel::default()
            .frame(egui::Frame::new().fill(BACKGROUND))
            .show(ui, |ui| {
                contents(ui, |ui| {
                    ui.label(RichText::new(TITLE).heading().variation(*b"wght", BOLD).color(TEXT));
                    ui.add_space(4.0);
                    if self.game.as_ref().is_some_and(|g| g.ended.is_none()) {
                        self.playing(ui);
                    } else {
                        self.menu(ui);
                        self.settings(ui, window);
                    }
                    self.log_view(ui);
                })
            })
            .inner;
        fit_height(ui.ctx(), window, height);
    }

    fn save(&mut self, storage: &mut dyn eframe::Storage) {
        self.settings.save(storage);
    }

    fn on_exit(&mut self, _gl: Option<&eframe::glow::Context>) {
        if let Some(game) = &self.game {
            game.stop.store(true, Ordering::Relaxed);
            std::thread::sleep(Duration::from_millis(100)); // time to tell the other player
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_host_s_game_has_the_packs_ticked_and_a_guest_s_none() {
        let settings = Settings {
            name: String::new(),
            port: String::new(),
            server: String::new(),
            sc64_port: String::new(),
            packs_folder: " /packs ".into(),
            packs_ticked: ["wario.pack", "gone.pack", "luigi.pack", "a/Sonic.pack", "a/Peach.pack", "b/Miku.pack"].map(String::from).into(),
        };
        // (Miku has no moves of her own; Teto, of the same mod, has, and isn't ticked)
        let of = |file: &str, characters: &[(&str, Own)]| crate::library::Mod {
            file: file.into(),
            name: file.into(),
            state: crate::library::State::Done,
            characters: characters
                .iter()
                .map(|(name, own)| crate::library::Character { name: (*name).into(), costume_of: None, pack: Ok(format!("{file}/{name}.pack")), issues: vec![], own: *own })
                .collect(),
            game: None,
            moves: Some(crate::library::Game { levels: vec![], pack: Ok(format!("{file}/_moves.pack")), issues: vec![] }),
            errors: vec![],
        };
        let found = crate::library::Listing {
            packs: ["luigi.pack", "toad.pack", "wario.pack"].map(String::from).into(),
            mods: vec![of("a", &[("Sonic", Own::Moves), ("Peach", Own::Animations), ("Daisy", Own::Moves)]), of("b", &[("Miku", Own::Nothing), ("Teto", Own::Animations)])],
            ..Default::default()
        };
        let packs = ["luigi.pack", "wario.pack", "a/Sonic.pack", "a/Peach.pack", "b/Miku.pack", "a/_moves.pack"].map(|p| Path::new("/packs").join(p));
        assert_eq!(settings.packs(&found, true), packs);
        assert!(settings.packs(&found, false).is_empty());
    }

    #[test]
    fn the_chat_s_lines_are_in_the_game_s_colors() {
        let (yellow, sky) = (Color32::from_rgb(0xff, 0xff, 0), Color32::from_rgb(0, 0xb3, 0xff));
        assert_eq!(in_colors("hi"), [(TEXT, "hi".to_string())]);
        assert_eq!(
            in_colors("\\#00b3ff\\Flo\\#\\: \\#ff0\\go\\#ff08\\!"),
            [(sky, "Flo".to_string()), (TEXT, ": ".into()), (yellow, "go".into()), (yellow, "!".into())]
        );
        // not colors: as they are
        for text in ["\\#12345\\x", "\\#zzz\\x", "\\#ff0", "a\\b", "\\#"] {
            assert_eq!(in_colors(text), [(TEXT, text.to_string())]);
        }
        assert!(in_colors("").is_empty());
    }

    #[test]
    fn lines_typed_in_the_chat_go_to_the_console_one_after_another() {
        let (ctx, window) = (egui::Context::default(), egui::Rect::from_min_size(egui::Pos2::ZERO, Vec2::new(WIDTH, 600.0)));
        let (typed, console) = mpsc::channel();
        let mut game = Game {
            host: true,
            from_game: mpsc::channel().1,
            answers: mpsc::channel().0,
            room_codes: mpsc::channel().0,
            typed,
            stop: Arc::new(AtomicBool::new(false)),
            room: None,
            mods: vec![],
            players: vec![],
            knock: None,
            code_rejected: None,
            offer: None,
            playing: None,
            status: None,
            chat: vec![],
            line: String::new(),
            ended: None,
        };
        let key = |key| egui::Event::Key { key, physical_key: None, pressed: true, repeat: false, modifiers: egui::Modifiers::NONE };
        let text = |text: &str| egui::Event::Text(text.into());
        // to the field, a command, what's to be said, and nothing
        let events = [key(egui::Key::Tab), text("/flood start"), key(egui::Key::Enter), text(" hi, all "), key(egui::Key::Enter), text(" "), key(egui::Key::Enter)];
        for (frame, event) in events.into_iter().flat_map(|e| [Some(e), None, None]).enumerate() {
            let input = egui::RawInput { screen_rect: Some(window), time: Some(frame as f64 / 60.0), events: event.into_iter().collect(), ..Default::default() };
            let _ = ctx.run_ui(input, |ui| chat(ui, &mut game));
        }
        assert_eq!(console.try_iter().collect::<Vec<_>>(), ["/flood start", "hi, all"]);
        assert_eq!(game.line, "");
        // the command seen again there, as the console says only what comes of it; it says the other itself
        assert_eq!(game.chat.iter().map(|l| in_colors(l)[0].1.clone()).collect::<Vec<_>>(), ["/flood start"]);
    }

    /// So many lines in a window 600 high, the wheel turned that far over it: how high the contents are, and where the last line is.
    fn lines_in_a_window(lines: u32, turned: f32) -> (f32, egui::Rect) {
        let (ctx, window) = (egui::Context::default(), egui::Rect::from_min_size(egui::Pos2::ZERO, Vec2::new(WIDTH, 600.0)));
        let mut drawn = (0.0, egui::Rect::NOTHING);
        for frame in 0..60 {
            let wheel = egui::Event::MouseWheel {
                unit: egui::MouseWheelUnit::Point,
                delta: Vec2::new(0.0, -turned),
                phase: egui::TouchPhase::Move,
                modifiers: egui::Modifiers::NONE,
            };
            let events = if frame == 1 { vec![egui::Event::PointerMoved(window.center()), wheel] } else { vec![] };
            let input = egui::RawInput { screen_rect: Some(window), time: Some(f64::from(frame) / 60.0), events, ..Default::default() };
            let _ = ctx.run_ui(input, |ui| {
                let mut last = egui::Rect::NOTHING;
                let height = contents(ui, |ui| (0..lines).for_each(|n| last = ui.label(format!("Line {n}")).rect));
                drawn = (height, last);
            });
        }
        drawn
    }

    /// What's said of a row as the pointer's over it: all of it in the window, words longer than that too.
    #[test]
    fn a_text_over_the_window_is_no_wider_than_it() {
        let (ctx, window) = (egui::Context::default(), egui::Rect::from_min_size(egui::Pos2::ZERO, Vec2::new(WIDTH, 600.0)));
        style(&ctx);
        let why = format!("Its pack couldn't be made: {}\nSHA-256 {}", "a reason of some words ".repeat(12), "0123456789abcdef".repeat(4));
        let mut said = egui::Rect::NOTHING;
        for frame in 0..90 {
            let events = if frame == 1 { vec![egui::Event::PointerMoved(egui::pos2(WIDTH / 2.0, 60.0))] } else { vec![] };
            let input = egui::RawInput { screen_rect: Some(window), time: Some(f64::from(frame) / 60.0), events, ..Default::default() };
            let drawn = ctx.run_ui(input, |ui| {
                ui.add_space(40.0);
                ui.add_sized(Vec2::new(WIDTH, 40.0), egui::Label::new("A mod")).on_hover_text(&why);
            });
            let text = drawn.shapes.iter().find_map(|s| match &s.shape {
                egui::Shape::Text(t) if t.galley.text() == why => Some(t.galley.rect.translate(t.pos.to_vec2())),
                _ => None,
            });
            said = text.unwrap_or(said);
        }
        assert!(said.is_positive() && window.contains_rect(said), "{said:?}");
    }

    #[test]
    fn what_a_window_has_no_room_for_can_be_scrolled_to() {
        let (height, last) = lines_in_a_window(60, 0.0);
        assert!(last.bottom() > 600.0, "more lines than there's room for");
        assert!((height - (last.bottom() + f32::from(MARGIN))).abs() < 1.0, "their height is all of theirs: {height}, the last to {}", last.bottom());
        let (scrolled, last) = lines_in_a_window(60, 5000.0);
        assert!(last.top() > 0.0 && last.bottom() <= 600.0, "the last line is in the window: {last:?}");
        assert_eq!(scrolled, height);
        // fewer than there's room for: the window goes down to them again
        let (height, last) = lines_in_a_window(10, 0.0);
        assert!(height < 400.0 && (height - (last.bottom() + f32::from(MARGIN))).abs() < 1.0, "{height}");
    }

    #[test]
    fn a_window_is_as_high_as_its_contents_but_all_on_its_screen() {
        let (bar, screen) = (32.0, Some(egui::Rangef::new(0.0, 1107.0)));
        assert_eq!(placed(511.6, 190.0, bar, screen), (190.0, 512.0), "room below: where it is");
        assert_eq!(placed(700.0, 500.0, bar, screen), (295.0, 700.0), "too little: up, to end above the Dock");
        let (top, height) = placed(1400.0, 190.0, bar, screen);
        assert!(top >= 38.0 && top + bar + height <= 1107.0 - 78.0 && height > 900.0, "all there's room for, under the menu bar: {top}, {height}");
        // a screen beside it, that begins higher
        assert_eq!(placed(1100.0, -187.0, bar, Some(egui::Rangef::new(-577.0, 1343.0))), (-187.0, 1100.0));
        assert_eq!(placed(1400.0, 190.0, bar, None), (190.0, 1400.0));
    }

    #[test]
    fn a_list_is_folded_until_its_triangle_is_pressed_and_its_box_ticks_it_folded() {
        let (ctx, window) = (egui::Context::default(), egui::Rect::from_min_size(egui::Pos2::ZERO, Vec2::new(WIDTH, 600.0)));
        let (mut frame, mut ticked) = (0, false);
        // half a second, a click at first if there's to be one: where the header's box is, and whether the row's seen
        let mut run = |click: Option<egui::Pos2>, ticked: &mut bool| {
            let (mut header, mut seen) = (egui::Rect::NOTHING, false);
            for n in 0..30 {
                let button = |pos, pressed| egui::Event::PointerButton { pos, button: egui::PointerButton::Primary, pressed, modifiers: egui::Modifiers::NONE };
                let events = match (n, click) {
                    (0, Some(at)) => vec![egui::Event::PointerMoved(at), button(at, true)],
                    (1, Some(at)) => vec![button(at, false)],
                    _ => vec![],
                };
                frame += 1;
                let input = egui::RawInput { screen_rect: Some(window), time: Some(f64::from(frame) / 60.0), events, ..Default::default() };
                let _ = ctx.run_ui(input, |ui| {
                    seen = false;
                    list(ui, "a mod.zip", |ui, folded| row(ui, |ui| if folded { ticked_of(ui, 1, 27) }, |ui| header = ui.checkbox(ticked, "A mod").rect))
                        .body(|ui| {
                            let row = ui.label("One of its packs").rect;
                            seen = ui.is_rect_visible(row);
                        });
                });
            }
            (header, seen)
        };
        let (header, seen) = run(None, &mut ticked);
        assert!(!seen, "folded at first");
        let triangle = egui::pos2(header.left() / 2.0, header.center().y);
        assert!(!run(Some(header.left_center() + Vec2::new(6.0, 0.0)), &mut ticked).1 && ticked, "its box ticks it, and doesn't open it");
        assert!(run(Some(triangle), &mut ticked).1 && ticked, "opened by the triangle, which doesn't tick it");
        assert!(run(None, &mut ticked).1, "as it was left");
        assert!(!run(Some(triangle), &mut ticked).1, "folded again");
    }

    #[test]
    fn counts_are_shown_in_three_figures_at_most() {
        let shown: Vec<String> = [0, 773, 999, 1000, 1358, 3663, 9949, 9950, 12_345].into_iter().map(abbreviated).collect();
        assert_eq!(shown, ["0", "773", "999", "1.0K", "1.4K", "3.7K", "9.9K", "10K", "12K"]);
    }
}
