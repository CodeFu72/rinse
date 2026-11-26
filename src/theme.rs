// Rinse in the colors of the running Omarchy theme. Omarchy writes the palette to
// ~/.local/state/omarchy/current/theme/colors.toml and bumps theme.generation on every
// change; main.rs watches that folder (inotify, no polling) and pushes new colors into
// the page. With Omarchy's "glassy windows" on, the window goes see-through at Ghostty's
// opacity and Hyprland frosts what's behind it. Rinse's own Synthwave look stays available.

use serde_json::{Map, Value, json};
use std::path::PathBuf;

fn home() -> PathBuf {
    PathBuf::from(std::env::var_os("HOME").unwrap_or_default())
}

pub fn state_dir() -> PathBuf {
    let state = std::env::var_os("XDG_STATE_HOME").map(PathBuf::from).unwrap_or_else(|| home().join(".local/state"));
    state.join("omarchy/current")
}

/// The value part of `key = value  # comment`: comment dropped, then the quotes
/// ("…" or '…') around it (review #18).
fn value(v: &str) -> &str {
    let v = v.trim();
    let v = match v.chars().next() {
        Some(q @ ('"' | '\'')) => v[1..].split(q).next().unwrap_or(""),
        _ => v.split(" #").next().unwrap_or(v),
    };
    v.trim()
}

/// `key = "#rrggbb"` and `mode = "dark|light"` lines; everything else is ignored.
fn parse(text: &str) -> Map<String, Value> {
    let mut out = Map::new();
    for line in text.lines() {
        let Some((k, v)) = line.split_once('=') else { continue };
        let (k, v) = (k.trim(), value(v));
        let hex = v.len() == 7 && v.starts_with('#') && v[1..].bytes().all(|b| b.is_ascii_hexdigit());
        if hex || (k == "mode" && (v == "dark" || v == "light")) {
            out.insert(k.to_string(), json!(v.to_ascii_lowercase()));
        }
    }
    out
}

fn rgb(hex: &str) -> (f64, f64, f64) {
    let n = |i: usize| u8::from_str_radix(&hex[i..i + 2], 16).unwrap_or(0) as f64;
    (n(1), n(3), n(5))
}

fn hex((r, g, b): (f64, f64, f64)) -> String {
    format!("#{:02x}{:02x}{:02x}", r.round() as u8, g.round() as u8, b.round() as u8)
}

fn mix(a: &str, b: &str, t: f64) -> String {
    let (a, b) = (rgb(a), rgb(b));
    hex((a.0 + (b.0 - a.0) * t, a.1 + (b.1 - a.1) * t, a.2 + (b.2 - a.2) * t))
}

fn alpha(c: &str, a: f64) -> String {
    let (r, g, b) = rgb(c);
    format!("rgba({}, {}, {}, {a})", r as u8, g as u8, b as u8)
}

fn luminance(c: &str) -> f64 {
    let f = |v: f64| {
        let v = v / 255.0;
        if v <= 0.03928 { v / 12.92 } else { ((v + 0.055) / 1.055).powf(2.4) }
    };
    let (r, g, b) = rgb(c);
    0.2126 * f(r) + 0.7152 * f(g) + 0.0722 * f(b)
}

/// Rinse's CSS variables from an Omarchy palette, plus `mode` and the window `bg`.
/// None when there is no usable palette (no Omarchy, or an old/odd colors file).
pub fn from_palette(text: &str) -> Option<Value> {
    let p = parse(text);
    let get = |k: &str| p.get(k).and_then(Value::as_str).map(str::to_string);
    let (bg, fg, accent) = (get("background")?, get("foreground")?, get("accent")?);
    let light = get("mode").as_deref() == Some("light") || (get("mode").is_none() && luminance(&bg) > 0.5);
    let raised = get("lighter_background").unwrap_or_else(|| mix(&bg, &fg, 0.06));
    let deep = get("darker_background").unwrap_or_else(|| if light { mix(&bg, "#ffffff", 0.5) } else { mix(&bg, "#000000", 0.3) });
    let pink = get("magenta").or_else(|| get("red")).unwrap_or_else(|| mix(&accent, &fg, 0.4));
    let orange = get("orange").or_else(|| get("yellow")).unwrap_or_else(|| mix(&accent, &fg, 0.3));
    let gold = get("yellow").unwrap_or_else(|| orange.clone());
    let violet = get("blue").unwrap_or_else(|| mix(&pink, &accent, 0.5));
    let danger = get("red").unwrap_or_else(|| "#ff4d6d".into());
    let middle = mix(&pink, &orange, 0.5);
    // Dark text on a bright sunset button, white on a dark one.
    let on_sunset = match (luminance(&middle) > 0.35, light) {
        (true, true) => mix(&fg, "#000000", 0.4),
        (true, false) => mix(&bg, "#000000", 0.5),
        _ => "#ffffff".into(),
    };
    // On light themes, bright yellow text and a white-chrome logo wash out (review #14).
    let gold = if light { mix(&gold, &fg, 0.55) } else { gold };
    let chrome = if light {
        format!("linear-gradient(180deg, {} 0%, {fg} 45%, {} 55%, {accent} 100%)", mix(&fg, &accent, 0.35), mix(&accent, &fg, 0.3))
    } else {
        format!("linear-gradient(180deg, #ffffff 0%, {} 36%, {} 50%, {} 62%, {} 100%)",
            mix(&fg, "#ffffff", 0.6), mix(&accent, &bg, 0.45), accent, mix(&pink, "#ffffff", 0.6))
    };
    Some(json!({
        "mode": if light { "light" } else { "dark" },
        "bg": bg,
        "vars": {
            "color-scheme": if light { "light" } else { "dark" },
            "--night": bg,
            "--night-deep": deep,
            "--panel-base": raised,
            "--panel-solid": raised,
            "--panel": alpha(&raised, 0.86),
            "--shadow-base": if light { "#5a5a5a".to_string() } else { mix(&bg, "#000000", 0.7) },
            "--sky-a": mix(&bg, &deep, 0.6),
            "--sky-b": bg,
            "--sky-c": mix(&bg, &accent, 0.06),
            "--sky-d": mix(&bg, &pink, 0.10),
            "--line": alpha(&accent, 0.24),
            "--line-pink": alpha(&pink, 0.3),
            "--teal": accent,
            "--pink": pink,
            "--orange": orange,
            "--gold": gold,
            "--violet": violet,
            "--danger": danger,
            "--text": fg,
            "--muted": mix(&fg, &bg, 0.35),
            "--sunset": format!("linear-gradient(90deg, {pink} 0%, {middle} 45%, {orange} 100%)"),
            "--on-sunset": on_sunset,
            "--chrome": chrome,
            "--logo-edge": mix(&pink, &bg, 0.5),
        }
    }))
}

/// Omarchy's "glassy windows" switch (Appearance), the one that frosts Ghostty.
pub fn glass_toggle() -> PathBuf {
    let state = std::env::var_os("XDG_STATE_HOME").map(PathBuf::from).unwrap_or_else(|| home().join(".local/state"));
    state.join("omarchy/toggles/hypr/window-glassy.lua")
}

/// Ghostty's `background-opacity` (0.85 if the theme doesn't say), kept 0.45 to 0.95 so
/// text stays readable; None when it's solid.
pub fn opacity_from(ghostty: &str) -> Option<f64> {
    let value = ghostty
        .lines()
        .filter_map(|l| l.split_once('='))
        .find(|(k, _)| k.trim() == "background-opacity")
        .and_then(|(_, v)| value(v).parse::<f64>().ok())
        .unwrap_or(0.85);
    (value < 1.0).then(|| value.clamp(0.45, 0.95))
}

/// How see-through Rinse is: Ghostty's opacity while Omarchy's glassy windows are on.
pub fn glass() -> Option<f64> {
    glass_toggle().exists().then(|| opacity_from(&std::fs::read_to_string(state_dir().join("theme/ghostty.conf")).unwrap_or_default())).flatten()
}

/// Turns a palette into its glass version. The sky and the panels on it stack, so the
/// sky sits a bit under Ghostty's opacity and the panels add a light tint: together the
/// text area ends up about as see-through as a Ghostty terminal.
pub fn with_glass(mut t: Value, a: f64) -> Value {
    if let Some(vars) = t["vars"].as_object_mut() {
        for k in ["--sky-a", "--sky-b", "--sky-c", "--sky-d"] {
            if let Some(c) = vars.get(k).and_then(Value::as_str).map(str::to_string) {
                vars.insert(k.into(), json!(alpha(&c, round2((a - 0.15).max(0.3)))));
            }
        }
        if let Some(c) = vars.get("--panel-base").and_then(Value::as_str).map(str::to_string) {
            vars.insert("--panel".into(), json!(alpha(&c, 0.3)));
        }
    }
    t["glass"] = json!(a);
    t
}

fn round2(v: f64) -> f64 {
    (v * 100.0).round() / 100.0
}

/// The running Omarchy theme, ready for the page; None without Omarchy.
pub fn current() -> Option<Value> {
    let t = from_palette(&std::fs::read_to_string(state_dir().join("theme/colors.toml")).ok()?)?;
    Some(match glass() {
        Some(a) => with_glass(t, a),
        None => t,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    const DARK: &str = "mode = \"dark\"\naccent = \"#52E5D5\"\nbackground = \"#061018\"\nlighter_background = \"#10232E\"\nforeground = \"#C7E4E5\"\norange = \"#FF8A3D\"\nmagenta = \"#9D86C8\"\n# a comment\nname = \"not a color\"\n";

    #[test]
    fn a_dark_palette_becomes_rinse_colors() {
        let t = from_palette(DARK).unwrap();
        assert_eq!(t["mode"], "dark");
        assert_eq!(t["bg"], "#061018");
        let v = &t["vars"];
        assert_eq!(v["--sky-b"], "#061018");
        assert_eq!(v["--text"], "#c7e4e5");
        assert_eq!(v["--teal"], "#52e5d5");
        assert_eq!(v["--pink"], "#9d86c8");
        assert_eq!(v["color-scheme"], "dark");
        assert!(v["--sunset"].as_str().unwrap().starts_with("linear-gradient"));
    }

    #[test]
    fn comments_and_single_quotes_are_read() {
        let t = from_palette("background = '#101010' # night\nforeground = \"#eeeeee\"  # text\naccent = #ff00aa # pink\n").unwrap();
        assert_eq!(t["bg"], "#101010");
        assert_eq!(t["vars"]["--teal"], "#ff00aa");
    }

    #[test]
    fn light_themes_keep_readable_accents() {
        let light = "mode = \"light\"\nbackground = \"#fbf1c7\"\nforeground = \"#3c3836\"\naccent = \"#076678\"\nyellow = \"#ffd75f\"\norange = \"#ffaf00\"\nmagenta = \"#ff87af\"\n";
        let v = &from_palette(light).unwrap()["vars"];
        assert!(luminance(v["--gold"].as_str().unwrap()) < 0.35, "gold text must be dark enough on cream");
        assert!(luminance(v["--on-sunset"].as_str().unwrap()) < 0.1, "button text must be dark on a bright button");
        assert!(!v["--chrome"].as_str().unwrap().contains("#ffffff"));
    }

    #[test]
    fn light_themes_are_detected_by_mode_or_brightness() {
        let light = "mode = \"light\"\nbackground = \"#fbf1c7\"\nforeground = \"#3c3836\"\naccent = \"#076678\"\n";
        assert_eq!(from_palette(light).unwrap()["vars"]["color-scheme"], "light");
        let unmarked = "background = \"#ffffff\"\nforeground = \"#222222\"\naccent = \"#0055aa\"\n";
        assert_eq!(from_palette(unmarked).unwrap()["mode"], "light");
    }

    #[test]
    fn glass_follows_ghostty_and_stays_readable() {
        assert_eq!(opacity_from("background-opacity = 0.65\n"), Some(0.65));
        assert_eq!(opacity_from("background-opacity = 1\n"), None);
        assert_eq!(opacity_from("background-opacity = 0.1\n"), Some(0.45));
        assert_eq!(opacity_from(""), Some(0.85));
        assert_eq!(opacity_from("background-opacity = 0.8 # glass\n"), Some(0.8));
        let g = with_glass(from_palette(DARK).unwrap(), 0.65);
        assert_eq!(g["glass"], 0.65);
        assert!(g["vars"]["--sky-b"].as_str().unwrap().ends_with("0.5)"));
        assert!(g["vars"]["--panel"].as_str().unwrap().ends_with("0.3)"));
    }

    #[test]
    fn missing_or_odd_palettes_fall_back_to_synthwave() {
        assert!(from_palette("").is_none());
        assert!(from_palette("background = \"#000000\"\n").is_none(), "needs foreground and accent");
        assert!(from_palette("background = \"red\"\nforeground = \"#fff\"\naccent = \"#00ff00\"\n").is_none());
    }
}
