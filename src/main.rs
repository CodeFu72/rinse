// Rinse — a text cleaner for Omarchy. Paste anything, strip the hidden junk and odd
// formatting, fix spacing, quotes and case, then copy it back out. It wears the running
// Omarchy theme (frosted like Ghostty when glassy windows are on), or its own Synthwave.
// GTK4 window hosting a WebKit view; the UI is served from a loopback server.

mod ai;
mod find;
mod ops;
mod server;
mod store;
mod theme;

use gtk4::gio;
use gtk4::prelude::*;
use serde_json::json;
use std::cell::{Cell, RefCell};
use webkit6::prelude::*;

const APP_ID: &str = "local.kirk.Rinse";

thread_local! {
    static VIEW: RefCell<Option<webkit6::WebView>> = const { RefCell::new(None) };
    /// Kept alive for the life of the window: Omarchy's theme folder and its glass switch.
    static WATCHES: RefCell<Vec<gio::FileMonitor>> = const { RefCell::new(Vec::new()) };
}

/// True for Rinse's own page (its fragment may change; any other address may not load).
fn own_page(uri: &str, home: &str) -> bool {
    uri == home || uri.starts_with(&format!("{home}#")) || uri.starts_with(&format!("{home}?"))
}

/// Rinse follows Omarchy unless Synthwave was chosen in Settings.
fn follows_omarchy() -> bool {
    store::settings()["theme"].as_str() != Some("synthwave")
}

/// The window's own background, so there's no flash of another color before the page paints.
fn window_color(bg: &str) -> gtk4::gdk::RGBA {
    gtk4::gdk::RGBA::parse(bg).unwrap_or(SYNTHWAVE)
}

const SYNTHWAVE: gtk4::gdk::RGBA = gtk4::gdk::RGBA::new(0.10, 0.04, 0.18, 1.0);

/// See-through window plus a compositor blur request (like Ghostty), only while the
/// Omarchy theme is followed and Omarchy's glassy windows are on.
fn apply_glass(win: &gtk4::Window, view: &webkit6::WebView, t: Option<&serde_json::Value>) {
    let follow = follows_omarchy();
    if follow && t.is_some_and(|t| t.get("glass").is_some()) {
        win.add_css_class("rinse-glass");
        view.set_background_color(&gtk4::gdk::RGBA::new(0.0, 0.0, 0.0, 0.0));
    } else {
        win.remove_css_class("rinse-glass");
        view.set_background_color(&match t.filter(|_| follow) {
            Some(t) => window_color(t["bg"].as_str().unwrap_or("")),
            None => SYNTHWAVE,
        });
    }
}

fn install_glass_css() {
    let Some(display) = gtk4::gdk::Display::default() else { return };
    let css = gtk4::CssProvider::new();
    css.load_from_string("window.rinse-glass { background: transparent; }");
    gtk4::style_context_add_provider_for_display(&display, &css, gtk4::STYLE_PROVIDER_PRIORITY_APPLICATION);
}

/// Pushes the running Omarchy colors into the page and matches the window to them.
/// Also used when the theme choice changes in Settings (the page posts a "rinse" script message).
fn send_theme() {
    let t = theme::current();
    VIEW.with(|v| {
        if let Some(view) = v.borrow().as_ref() {
            if let Some(win) = view.root().and_then(|r| r.downcast::<gtk4::Window>().ok()) {
                apply_glass(&win, view, t.as_ref());
            }
            let js = format!("window.rinseTheme && rinseTheme({})", t.unwrap_or(serde_json::Value::Null));
            view.evaluate_javascript(&js, None, None, None::<&gio::Cancellable>, |_| {});
        }
    });
}

/// Watches ~/.local/state/omarchy/current and Omarchy's toggles folder (inotify, no
/// polling). A theme switch makes a burst of events; one update follows 200 ms later.
fn watch_theme() {
    let pending = std::rc::Rc::new(Cell::new(false));
    let dirs = [theme::state_dir(), theme::glass_toggle().parent().map(|p| p.to_path_buf()).unwrap_or_default()];
    for dir in dirs {
        let Ok(monitor) = gio::File::for_path(&dir).monitor_directory(gio::FileMonitorFlags::WATCH_MOVES, None::<&gio::Cancellable>) else { continue };
        let pending = pending.clone();
        monitor.connect_changed(move |_, file, other, _| {
            // A rename (temp file → theme.generation) names the result in `other` (review #18).
            let names = [Some(file), other].into_iter().flatten().filter_map(|f| f.basename()).map(|b| b.to_string_lossy().into_owned()).collect::<Vec<_>>();
            if !names.iter().any(|n| matches!(n.as_str(), "theme.generation" | "theme" | "window-glassy.lua")) || pending.get() {
                return;
            }
            pending.set(true);
            let pending = pending.clone();
            gtk4::glib::timeout_add_local_once(std::time::Duration::from_millis(200), move || {
                pending.set(false);
                send_theme();
            });
        });
        WATCHES.with(|w| w.borrow_mut().push(monitor));
    }
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    match args.get(1).map(String::as_str) {
        Some("clip") => cli_clip(args.get(2).map(String::as_str)),
        Some("run") => cli_run(&args[2..]),
        Some("ops") => {
            for o in ops::CATALOG {
                println!("{:<26} {:<22} {}", o.id, o.group, o.label);
            }
        }
        Some("serve") => {
            let (port, token) = server::start();
            println!("http://127.0.0.1:{port}/#token={token}");
            loop {
                std::thread::park();
            }
        }
        Some("--help" | "-h") => println!("{USAGE}"),
        Some("--version" | "-V") => println!("rinse {}", env!("CARGO_PKG_VERSION")),
        // Unknown words print the usage instead of opening the window (review #19).
        Some(other) => {
            eprintln!("rinse: unknown command {other:?}\n\n{USAGE}");
            std::process::exit(2);
        }
        None => run_gui(),
    }
}

const USAGE: &str =
            "rinse                 open the window\n\
             rinse clip [NAME]     clean the clipboard in place (Smart Clean, or a task/operation by name)\n\
             rinse run OP…         clean stdin with one or more operations, print the result\n\
             rinse ops             list operation ids\n\
             rinse serve           run the UI server only (for development)\n\
             rinse --version       print the version";

/// Find a saved task by name (case-insensitive) or a catalog operation by id/label.
fn steps_for(name: &str) -> Option<serde_json::Value> {
    let s = store::settings();
    let lower = name.to_lowercase();
    if let Some(task) = s["tasks"].as_array().and_then(|t| t.iter().find(|t| t["name"].as_str().is_some_and(|n| n.to_lowercase() == lower))) {
        return Some(task["steps"].clone());
    }
    ops::CATALOG
        .iter()
        .find(|o| o.id == name || o.label.to_lowercase() == lower)
        .map(|o| json!([{ "op": o.id }]))
}

/// A desktop notification; printed instead when notify-send (libnotify) isn't there.
fn notify(summary: &str, body: &str) {
    let shown = std::process::Command::new("notify-send").args(["-a", "Rinse", "-t", "2500", summary, body]).status().is_ok_and(|s| s.success());
    if !shown {
        eprintln!("rinse: {summary}: {body}");
    }
}

fn cli_clip(name: Option<&str>) {
    let name = name.unwrap_or("smart_clean");
    let Some(steps) = steps_for(name) else {
        eprintln!("rinse: no task or operation called {name:?} (try `rinse ops`)");
        std::process::exit(2);
    };
    let result = store::clipboard_get().and_then(|text| {
        let hidden = |t: &str| find::stats(t)["hidden"].as_u64().unwrap_or(0);
        let out = store::run_steps(&text, &steps, &store::settings())?;
        if out != text {
            store::clipboard_set(&out)?;
        }
        // Only what was actually removed (review #19).
        let removed = hidden(&text).saturating_sub(hidden(&out));
        Ok((text, out, removed))
    });
    match result {
        Ok((before, _, _)) if before.is_empty() => notify("Rinse", "The clipboard has no text."),
        Ok((before, after, _)) if before == after => notify("Rinse", "Clipboard was already clean."),
        Ok((_, after, hidden)) => {
            let extra = match hidden {
                0 => String::new(),
                1 => " · 1 hidden character removed".to_string(),
                n => format!(" · {n} hidden characters removed"),
            };
            notify("Clipboard rinsed ✨", &format!("{} characters{extra}", after.chars().count()));
        }
        Err(e) => {
            notify("Rinse couldn't clean the clipboard", &e);
            eprintln!("rinse: {e}");
            std::process::exit(1);
        }
    }
}

fn cli_run(names: &[String]) {
    // Unreadable input (not UTF-8, or a read error) is an error, not empty text (review #7).
    let text = match std::io::read_to_string(std::io::stdin()) {
        Ok(t) => t,
        Err(e) => {
            eprintln!("rinse: couldn't read the input as UTF-8 text: {e}");
            std::process::exit(1);
        }
    };
    let mut steps = Vec::new();
    for n in if names.is_empty() { vec!["smart_clean".to_string()] } else { names.to_vec() } {
        match steps_for(&n) {
            Some(s) => steps.extend(s.as_array().cloned().unwrap_or_default()),
            None => {
                eprintln!("rinse: unknown operation {n:?} (try `rinse ops`)");
                std::process::exit(2);
            }
        }
    }
    match store::run_steps(&text, &json!(steps), &store::settings()) {
        Ok(out) => print!("{out}"),
        Err(e) => {
            eprintln!("rinse: {e}");
            std::process::exit(1);
        }
    }
}

fn run_gui() {
    let (port, token) = server::start();
    let app = gtk4::Application::builder().application_id(APP_ID).build();
    app.connect_activate(move |app| {
        if let Some(w) = app.active_window() {
            w.present();
            return;
        }
        build_window(app, port, &token);
    });
    app.run_with_args(&["rinse"]);
}

fn build_window(app: &gtk4::Application, port: u16, token: &str) {
    let s = store::settings();
    let size = |k: &str, d: i64| s[k].as_i64().unwrap_or(d) as i32;
    let window = gtk4::ApplicationWindow::builder()
        .application(app)
        .title("Rinse")
        .icon_name("local.kirk.Rinse")
        .default_width(size("window_width", 1280))
        .default_height(size("window_height", 860))
        .build();
    if s["window_maximized"].as_bool().unwrap_or(false) {
        window.maximize();
    }
    window.connect_close_request(|w| {
        let (width, height) = w.default_size();
        let _ = store::update_settings(&json!({ "window_width": width, "window_height": height, "window_maximized": w.is_maximized() }));
        gtk4::glib::Propagation::Proceed
    });

    // The API token goes straight into Rinse's own page before any script runs, and only
    // for Rinse's own address, so it is never served over HTTP. (The script checks the
    // address itself; WebKit's allow-list patterns can't name a port.)
    let content = webkit6::UserContentManager::new();
    let origin = format!("http://127.0.0.1:{port}");
    content.add_script(&webkit6::UserScript::new(
        &format!("if (location.origin === {}) window.RINSE_TOKEN = {};", json!(origin), json!(token)),
        webkit6::UserContentInjectedFrames::TopFrame,
        webkit6::UserScriptInjectionTime::Start,
        &[],
        &[],
    ));
    // The page says "theme changed" through this message handler.
    content.register_script_message_handler("rinse", None);
    content.connect_script_message_received(Some("rinse"), |_, _| send_theme());
    let view = webkit6::WebView::builder().user_content_manager(&content).build();
    install_glass_css();
    apply_glass(window.upcast_ref::<gtk4::Window>(), &view, theme::current().as_ref());
    let dev = std::env::var_os("RINSE_DEV").is_some();
    if let Some(settings) = webkit6::prelude::WebViewExt::settings(&view) {
        settings.set_enable_developer_extras(dev);
        settings.set_enable_back_forward_navigation_gestures(false);
        settings.set_javascript_can_access_clipboard(true);
    }
    // Keep the right-click menu: it has Cut/Copy/Paste for the text area.
    // The window only ever shows Rinse's own page: no new windows, and no navigating
    // away (a file or link dropped outside the text box used to replace the page and
    // lose the text, review #5).
    let home = format!("http://127.0.0.1:{port}/");
    view.connect_decide_policy(move |_, decision, kind| {
        let leaving = match kind {
            webkit6::PolicyDecisionType::NewWindowAction => true,
            webkit6::PolicyDecisionType::NavigationAction => decision
                .downcast_ref::<webkit6::NavigationPolicyDecision>()
                .and_then(|d| d.navigation_action())
                .and_then(|a| a.request())
                .and_then(|r| r.uri())
                .is_none_or(|uri| !own_page(&uri, &home)),
            _ => false,
        };
        if leaving {
            decision.ignore();
        }
        leaving
    });
    // Screenshots and tests: RINSE_TEST_SCRIPT names a JS file run once the page loads.
    if let Some(script) = std::env::var_os("RINSE_TEST_SCRIPT").and_then(|p| std::fs::read_to_string(p).ok()) {
        view.connect_load_changed(move |v, e| {
            if e == webkit6::LoadEvent::Finished {
                v.evaluate_javascript(&script, None, None, None::<&gio::Cancellable>, |_| {});
            }
        });
    }
    view.load_uri(&format!("http://127.0.0.1:{port}/"));
    // Swallow touchpad pinches so the page can never zoom.
    let no_pinch = gtk4::GestureZoom::new();
    no_pinch.set_propagation_phase(gtk4::PropagationPhase::Capture);
    no_pinch.connect_begin(|g, _| { g.set_state(gtk4::EventSequenceState::Claimed); });
    window.add_controller(no_pinch);
    window.set_child(Some(&view));
    VIEW.with(|v| *v.borrow_mut() = Some(view));
    watch_theme();
    window.present();
}

#[cfg(test)]
mod tests {
    #[test]
    fn only_rinses_own_page_may_load() {
        let home = "http://127.0.0.1:4100/";
        assert!(super::own_page(home, home));
        assert!(super::own_page("http://127.0.0.1:4100/#token=x", home));
        assert!(!super::own_page("file:///home/me/notes.txt", home));
        assert!(!super::own_page("https://example.com/", home));
        assert!(!super::own_page("http://127.0.0.1:4100/../x", "http://127.0.0.1:41/"));
    }
}
