// Loopback-only HTTP server that feeds the WebKit UI (same design as Velvet).
// API calls must carry the per-launch token, so other local pages can't drive it. The
// window injects the token into its own page; it is never served over HTTP, and requests
// addressed to any other host name (DNS rebinding) are refused.

use crate::{ai, find, ops, store, theme};
use serde_json::{Value, json};
use std::io::Read;
use tiny_http::{Header, Request, Response, Server};

const INDEX: &str = include_str!("../ui/index.html");
const CSS: &str = include_str!("../ui/app.css");
const JS: &str = include_str!("../ui/app.js");
const ICON: &str = include_str!("../ui/rinse.svg");

fn font(name: &str) -> Option<&'static [u8]> {
    Some(match name {
        "Orbitron.ttf" => include_bytes!("../ui/fonts/Orbitron.ttf"),
        "Monoton.ttf" => include_bytes!("../ui/fonts/Monoton.ttf"),
        _ => return None,
    })
}

pub fn start() -> (u16, String) {
    let server = Server::http("127.0.0.1:0").expect("bind loopback");
    let port = server.server_addr().to_ip().expect("ip addr").port();
    let token = random_token();
    let tok = token.clone();
    std::thread::spawn(move || {
        for rq in server.incoming_requests() {
            let tok = tok.clone();
            std::thread::spawn(move || handle(rq, &tok, port));
        }
    });
    (port, token)
}

/// 32 random bytes from the kernel, as hex (review #1: the old token was PID + time).
pub fn random_token() -> String {
    let mut buf = [0u8; 32];
    std::fs::File::open("/dev/urandom").and_then(|mut f| f.read_exact(&mut buf)).expect("read /dev/urandom");
    buf.iter().map(|b| format!("{b:02x}")).collect()
}

fn header(k: &str, v: &str) -> Header {
    Header::from_bytes(k.as_bytes(), v.as_bytes()).expect("header")
}

fn send(rq: Request, status: u16, ctype: &str, body: Vec<u8>) {
    let resp = Response::from_data(body)
        .with_status_code(status)
        .with_header(header("Content-Type", ctype))
        .with_header(header("Cache-Control", "no-store"));
    let _ = rq.respond(resp);
}

fn serve_static(rq: Request, path: &str) {
    match path {
        "/" | "/index.html" => send(rq, 200, "text/html; charset=utf-8", INDEX.as_bytes().to_vec()),
        "/app.css" => send(rq, 200, "text/css; charset=utf-8", CSS.as_bytes().to_vec()),
        "/app.js" => send(rq, 200, "text/javascript; charset=utf-8", JS.as_bytes().to_vec()),
        "/rinse.svg" => send(rq, 200, "image/svg+xml", ICON.as_bytes().to_vec()),
        p if p.starts_with("/fonts/") => match font(&p[7..]) {
            Some(b) => send(rq, 200, "font/ttf", b.to_vec()),
            None => send(rq, 404, "text/plain", b"missing".to_vec()),
        },
        _ => send(rq, 404, "text/plain", b"not found".to_vec()),
    }
}

/// True only for requests addressed to this server itself (127.0.0.1 or localhost on our port).
fn host_ok(rq: &Request, port: u16) -> bool {
    let host = rq.headers().iter().find(|h| h.field.equiv("Host")).map(|h| h.value.as_str().to_ascii_lowercase());
    matches!(host, Some(h) if h == format!("127.0.0.1:{port}") || h == format!("localhost:{port}"))
}

fn handle(mut rq: Request, token: &str, port: u16) {
    if !host_ok(&rq, port) {
        return send(rq, 403, "text/plain", b"forbidden".to_vec());
    }
    let path = rq.url().split('?').next().unwrap_or("/").to_string();
    if !path.starts_with("/api/") {
        return serve_static(rq, &path);
    }
    let authed = rq.headers().iter().any(|h| h.field.equiv("X-Rinse-Token") && h.value.as_str() == token);
    if !authed {
        return send(rq, 403, "application/json", br#"{"error":"forbidden"}"#.to_vec());
    }
    let mut body = String::new();
    let _ = rq.as_reader().take(64_000_000).read_to_string(&mut body);
    let req: Value = serde_json::from_str(&body).unwrap_or(Value::Null);
    let reply = match api(&path, &req) {
        Ok(v) => v,
        Err(e) => json!({ "error": e }),
    };
    send(rq, 200, "application/json", reply.to_string().into_bytes());
}

fn api(path: &str, req: &Value) -> Result<Value, String> {
    let text = req["text"].as_str().unwrap_or_default();
    Ok(match path {
        "/api/init" => json!({ "ops": ops::CATALOG, "ai_tools": ai::TOOLS, "settings": store::settings(), "omarchy_theme": theme::current() }),
        "/api/ai/start" => {
            let s = store::settings();
            let model = s["ai_model"].as_str().unwrap_or(ai::DEFAULT_MODEL).to_string();
            json!({ "id": ai::start(req["tool"].as_str().unwrap_or_default(), text, &model)? })
        }
        "/api/ai/poll" => ai::poll(req["id"].as_u64().unwrap_or_default())?,
        "/api/ai/cancel" => {
            ai::cancel(req["id"].as_u64().unwrap_or_default());
            json!({ "ok": true })
        }
        "/api/ai/models" => ai::models(),
        "/api/run" => {
            let s = store::settings();
            let out = store::run_steps(text, &req["steps"], &s)?;
            json!({ "text": out, "changed": out != text })
        }
        "/api/find" => find::find(text, &find::Query::from_json(req))?,
        "/api/replace" => {
            let (q, with) = (find::Query::from_json(req), req["replace"].as_str().unwrap_or_default());
            let (out, count) = if req["once"].as_bool() == Some(true) { find::replace_first(text, &q, with)? } else { find::replace_all(text, &q, with)? };
            json!({ "text": out, "count": count })
        }
        "/api/stats" => find::stats(text),
        "/api/clip/get" => json!({ "text": store::clipboard_get()? }),
        "/api/clip/set" => {
            store::clipboard_set(text)?;
            json!({ "ok": true })
        }
        "/api/settings" => json!({ "settings": store::update_settings(&req["patch"])? }),
        _ => return Err(format!("unknown endpoint {path}")),
    })
}

#[cfg(test)]
mod tests {
    #[test]
    fn tokens_are_random_and_long() {
        let (a, b) = (super::random_token(), super::random_token());
        assert_eq!(a.len(), 64);
        assert!(a.bytes().all(|c| c.is_ascii_hexdigit()));
        assert_ne!(a, b);
    }
}
