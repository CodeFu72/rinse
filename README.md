# Rinse

**Paste, rinse, copy.** A text cleaner for [Omarchy](https://omarchy.org). Paste in text from an email, a web page, a PDF or a chat, and Rinse takes out the junk you can't see: zero-width spaces, non-breaking spaces, stray direction marks, smart quotes where you wanted straight ones, double spaces, lines broken in the middle of sentences. Then copy the clean text back out.

It wears your running Omarchy theme and changes with it live. With Omarchy's glassy windows on, it's frosted glass at the same see-through level as Ghostty. Rinse's own Synthwave look is one click away in Settings.

![Rinse in the Retro 82 theme with glassy windows on, showing hidden characters in a made-up email](docs/screenshot-glass.png)

- **✨ Smart Clean** (Ctrl+Enter) does the usual fixes in one go: hidden characters, odd spaces, quote bars from terminals and chat apps, quotes (straight, curly or left alone, your choice), trailing spaces and extra blank lines. **Compact** also rejoins wrapped lines.
- **55 tools** in the sidebar: spaces and lines, quotes and punctuation, case, sort, remove, add, convert (HTML to text, URL encode/decode, emoji to words) and extract (links, emails, phone numbers). With text selected, a tool changes only the selection. Ctrl+Z undoes any tool.
- **Show hidden** marks invisible characters and odd spaces right in the text, so you can see what Smart Clean is about to remove.
- **Find & Replace** with plain text or regular expressions, plus a menu of common patterns.
- **Your own tasks:** chain tools into a one-click task, such as "Web page → notes".
- **Clean the clipboard without opening anything:** `rinse clip` runs Smart Clean on whatever you copied (or `rinse clip "Task name"`). Bind it to a key and you never have to open the window.
- **Offline AI, optional:** fix grammar and spelling, make it professional, friendly or shorter, turn it into bullets, or summarize. It runs through Ollama on your own computer (default model `qwen3:4b-instruct`), shows the before and after side by side, and nothing leaves the computer. Without Ollama, everything else works.
- **Private by design:** the window talks to its own local server (127.0.0.1 only, a fresh secret per launch, and it refuses anything not addressed to it).

| Tokyo Night | Catppuccin | Synthwave |
|---|---|---|
| ![Rinse in Tokyo Night](docs/screenshot-tokyo-night.png) | ![Rinse in Catppuccin after Smart Clean](docs/screenshot-catppuccin.png) | ![Rinse in its own Synthwave look](docs/screenshot-synthwave.png) |

## Install

On Omarchy (Arch):

```sh
omarchy pkg add rust base-devel gtk4 webkitgtk-6.0 wl-clipboard libnotify curl
git clone https://github.com/CodeFu72/rinse && cd rinse && bash scripts/install.sh
```

Then open **Rinse** from the app launcher, or run `rinse`.

To clean the clipboard from any app with Super+Shift+V, add this line to `~/.config/hypr/bindings.lua`:

```lua
o.bind("SUPER + SHIFT + V", "Rinse: clean the clipboard", "rinse clip")
```

Optional AI helpers: `omarchy pkg add ollama`, then `ollama pull qwen3:4b-instruct`.

**Tested on:** Omarchy on a ThinkPad T14 Gen 1. This is an early version, so tell me how it goes on yours.

## Command line

- `rinse`: open the window.
- `rinse clip [NAME]`: clean the clipboard in place (Smart Clean, or a saved task or tool by name).
- `rinse run OP… < in > out`: clean stdin with one or more tools. `rinse ops` lists them.

## Keys

Ctrl+Enter Smart Clean · Ctrl+Shift+V paste · Ctrl+Shift+C copy all · Ctrl+F find · Ctrl+H replace · Ctrl+Z undo · Ctrl+Shift+Z redo.

## Layout

- `src/ops.rs`: every text tool (plain functions plus the list the sidebar shows) and their tests.
- `src/find.rs`: find and replace (plain or regex) and the word/character counts.
- `src/store.rs`: settings and your tasks (`~/.config/rinse/settings.json`), and the Wayland clipboard (`wl-copy`/`wl-paste`).
- `src/theme.rs`: maps the running Omarchy palette (`~/.local/state/omarchy/current/theme/colors.toml`) onto Rinse's colors, and Ghostty's opacity onto the glass. `main.rs` watches the theme folder and the glassy-windows switch with inotify (no polling) and recolors the window when either changes.
- `src/server.rs`, `src/main.rs`: the local server, the GTK/WebKit window and the command line. The server answers only requests addressed to `127.0.0.1:<port>` (or `localhost:<port>`). `main.rs` places the token straight into Rinse's own window, so it is never served in the page.
- `src/ai.rs`: offline helpers through Ollama on 127.0.0.1, with Ollama's cloud models switched off.
- `ui/`: `index.html`, `app.js`, `app.css`, fonts and icon, compiled into the binary.

Tests: `cargo test`. Development: `rinse serve` prints an address to open in a browser; `RINSE_DEV=1 rinse` turns on the WebKit inspector.

## Credit

Made by Kirk Fuson ([EchoLine](https://echoline.digital)). MIT licensed; see [LICENSE](LICENSE). Fonts: Monoton and Orbitron (SIL Open Font License, see `ui/fonts`). Inspired by Clean Text on the Mac.
