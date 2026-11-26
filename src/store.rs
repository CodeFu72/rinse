// Settings, saved custom tasks, and the Wayland clipboard.
// Settings live in ~/.config/rinse/settings.json.

use crate::{find, ops};
use serde_json::{Value, json};
use std::io::Write;
use std::path::PathBuf;
use std::process::{Command, Stdio};

fn path() -> PathBuf {
    let base = std::env::var_os("XDG_CONFIG_HOME")
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from(std::env::var_os("HOME").unwrap_or_default()).join(".config"));
    base.join("rinse").join("settings.json")
}

fn defaults() -> Value {
    json!({
        "tab_width": 4,
        "theme": "omarchy",
        "smart_quotes": "straight",
        "ai_model": "qwen3:4b-instruct",
        "auto_clean_on_paste": false,
        "copy_after_clean": false,
        "window_width": 1280,
        "window_height": 860,
        "window_maximized": false,
        "tasks": [
            { "name": "Email → Obsidian", "steps": [
                { "op": "remove_quote_prefix" }, { "op": "smart_clean" }, { "op": "join_paragraphs" } ] },
            { "name": "Web page → notes", "steps": [
                { "op": "html_to_text" }, { "op": "smart_clean" }, { "op": "collapse_blank_lines" } ] },
            { "name": "List tidy-up", "steps": [
                { "op": "trim_lines" }, { "op": "remove_empty_lines" }, { "op": "remove_duplicate_lines" }, { "op": "sort_lines" } ] }
        ]
    })
}

pub fn settings() -> Value {
    let mut s = defaults();
    if let Ok(raw) = std::fs::read_to_string(path()) {
        if let Ok(Value::Object(saved)) = serde_json::from_str::<Value>(&raw) {
            for (k, v) in saved {
                s[k] = v;
            }
        }
    }
    s
}

pub fn update_settings(patch: &Value) -> Result<Value, String> {
    let mut s = settings();
    if let Value::Object(p) = patch {
        for (k, v) in p {
            s[k.as_str()] = v.clone();
        }
    }
    let p = path();
    std::fs::create_dir_all(p.parent().unwrap()).map_err(|e| e.to_string())?;
    let tmp = p.with_extension("json.tmp");
    std::fs::write(&tmp, serde_json::to_string_pretty(&s).unwrap()).map_err(|e| e.to_string())?;
    std::fs::rename(&tmp, &p).map_err(|e| e.to_string())?;
    Ok(s)
}

/// Run a chain of steps: catalog operations or `{"op":"replace", find, replace, regex, case, word}`.
pub fn run_steps(text: &str, steps: &Value, opts: &Value) -> Result<String, String> {
    let mut t = text.to_string();
    for step in steps.as_array().map(Vec::as_slice).unwrap_or_default() {
        let id = step["op"].as_str().unwrap_or_default();
        t = if id == "replace" {
            let q = find::Query::from_json(step);
            find::replace_all(&t, &q, step["replace"].as_str().unwrap_or_default())?.0
        } else {
            ops::apply(id, &t, opts)?
        };
    }
    Ok(t)
}

pub fn clipboard_get() -> Result<String, String> {
    let out = Command::new("wl-paste")
        .args(["--no-newline", "--type", "text"])
        .output()
        .map_err(|e| format!("wl-paste: {e}"))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr);
        return if err.contains("No selection") || err.contains("Nothing is copied") {
            Ok(String::new())
        } else {
            Err(err.trim().to_string())
        };
    }
    Ok(String::from_utf8_lossy(&out.stdout).into_owned())
}

pub fn clipboard_set(text: &str) -> Result<(), String> {
    let mut child = Command::new("wl-copy")
        .args(["--type", "text/plain;charset=utf-8"])
        .stdin(Stdio::piped())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|e| format!("wl-copy: {e}"))?;
    child.stdin.take().unwrap().write_all(text.as_bytes()).map_err(|e| e.to_string())?;
    child.wait().map_err(|e| e.to_string())?;
    Ok(())
}
