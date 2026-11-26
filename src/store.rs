// Settings, saved custom tasks, and the Wayland clipboard.
// Settings live in ~/.config/rinse/settings.json.

use crate::{find, ops};
use serde_json::{Value, json};
use std::io::Write;
use std::path::PathBuf;
use std::process::{Command, Stdio};

fn path() -> PathBuf {
    // An empty XDG_CONFIG_HOME counts as unset (review #21).
    let base = std::env::var_os("XDG_CONFIG_HOME")
        .filter(|v| !v.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from(std::env::var_os("HOME").unwrap_or_default()).join(".config"));
    base.join("rinse").join("settings.json")
}

/// One settings write at a time: the window and the page's requests run on different
/// threads (review #4).
static WRITE: std::sync::Mutex<()> = std::sync::Mutex::new(());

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
    let _guard = WRITE.lock().unwrap_or_else(|e| e.into_inner());
    let p = path();
    // A settings file that can't be read is set aside, never silently replaced, so
    // custom tasks in it can be recovered (review #4).
    if let Ok(raw) = std::fs::read_to_string(&p) {
        if !matches!(serde_json::from_str::<Value>(&raw), Ok(Value::Object(_))) {
            let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0);
            std::fs::rename(&p, p.with_extension(format!("json.unreadable-{stamp}"))).map_err(|e| e.to_string())?;
        }
    }
    let mut s = settings();
    if let Value::Object(p) = patch {
        for (k, v) in p {
            s[k.as_str()] = v.clone();
        }
    }
    std::fs::create_dir_all(p.parent().unwrap()).map_err(|e| e.to_string())?;
    let tmp = p.with_extension(format!("json.{}.tmp", std::process::id()));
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
        .map_err(|e| clipboard_tool_error("wl-paste", e))?;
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

fn clipboard_tool_error(tool: &str, e: std::io::Error) -> String {
    if e.kind() == std::io::ErrorKind::NotFound {
        "wl-clipboard isn't installed (on Omarchy/Arch: sudo pacman -S wl-clipboard).".into()
    } else {
        format!("{tool}: {e}")
    }
}

/// Puts text on the clipboard and reports a failure instead of claiming success (review #8).
pub fn clipboard_set(text: &str) -> Result<(), String> {
    let mut child = Command::new("wl-copy")
        .args(["--type", "text/plain;charset=utf-8"])
        .stdin(Stdio::piped())
        .stdout(Stdio::null())
        .stderr(Stdio::piped())
        .spawn()
        .map_err(|e| clipboard_tool_error("wl-copy", e))?;
    let written = child.stdin.take().unwrap().write_all(text.as_bytes());
    let out = child.wait_with_output().map_err(|e| e.to_string())?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr);
        return Err(format!("Couldn't copy to the clipboard. {}", err.trim()));
    }
    written.map_err(|e| format!("Couldn't copy to the clipboard: {e}"))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// One test owns XDG_CONFIG_HOME for the whole process.
    #[test]
    fn settings_writes_are_safe() {
        let dir = std::env::temp_dir().join(format!("rinse-test-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        unsafe { std::env::set_var("XDG_CONFIG_HOME", &dir) };

        // Many writers at once: every key lands, nothing fails (review #4).
        let handles: Vec<_> = (0..8).map(|i| std::thread::spawn(move || update_settings(&json!({ format!("k{i}"): i })))).collect();
        for h in handles {
            h.join().unwrap().unwrap();
        }
        let s = settings();
        for i in 0..8 {
            assert_eq!(s[format!("k{i}")], i);
        }

        // An unreadable file is set aside, not silently replaced.
        std::fs::write(path(), "{ \"tasks\": [ broken").unwrap();
        update_settings(&json!({ "tab_width": 2 })).unwrap();
        let kept = std::fs::read_dir(path().parent().unwrap()).unwrap().filter_map(|e| e.ok())
            .any(|e| e.file_name().to_string_lossy().contains("unreadable"));
        assert!(kept, "the broken file should be kept beside the new one");
        assert_eq!(settings()["tab_width"], 2);
        let _ = std::fs::remove_dir_all(&dir);
    }
}
