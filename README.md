# Rinse

**Paste, rinse, copy.** Rinse cleans the junk you can't see out of pasted text: zero-width spaces, non-breaking spaces, stray direction marks, smart quotes where you wanted straight ones, the bars terminals and chat apps put in front of quoted lines, double spaces and extra blank lines. Then copy the clean text back out.

It's built the way Omarchy's own apps are (C++ and Qt Quick, one window, keyboard first), and it follows your Omarchy theme and language live.

![Rinse in Tokyo Night with Show hidden on, marking five hidden characters in a made-up email](docs/screenshot.png)

- **✨ Smart Clean** (Ctrl+Enter) does the usual fixes in one go. **Compact** also rejoins wrapped lines.
- **55 tools** in the sidebar: spaces and lines, quotes and punctuation, case, sort, remove, add, convert (HTML to text, URL encode and decode, emoji to words) and extract (links, emails, phone numbers). With text selected, a tool changes only the selection. One Ctrl+Z undoes any tool.
- **Show hidden** marks invisible characters and odd spaces right in the text, and the status line counts them.
- **Find and replace** with plain text or regular expressions (`$1` for a group).
- **Clean the clipboard without opening anything:** `rinse clip` runs Smart Clean on whatever you copied.

## Keys

| Keys | Action |
|---|---|
| Ctrl+Enter | Smart Clean |
| Ctrl+Shift+Enter | Clean & Compact |
| Ctrl+V | Paste at the cursor |
| Ctrl+Shift+C | Copy all the text |
| Ctrl+Shift+H | Show or hide hidden characters |
| Ctrl+K | Find a tool; Enter runs it |
| Ctrl+F / Ctrl+H | Find / find and replace |
| F3 / Shift+F3 | Next or previous match |
| Ctrl+Z / Ctrl+Shift+Z | Undo / redo |
| F1 | Show or hide the keys |
| Ctrl+Q | Quit |

## Command line

These need no window, exit 0 or 1 with errors on stderr, and take `--json`:

- `rinse clip [TOOL]`: clean the clipboard in place (Smart Clean unless you name a tool).
- `rinse run TOOL... < in > out`: clean standard input with one or more tools, in order.
- `rinse ops`: list the tools.
- `rinse` or `rinse open [FILE]`: open the window, optionally with a file's text. Rinse never writes to the file.

To clean the clipboard from any app with Super+Shift+V, add this to `~/.config/hypr/bindings.lua`:

```lua
o.bind("SUPER + SHIFT + V", "Rinse: clean the clipboard", "rinse clip")
```

## Build

```sh
bin/build     # cmake into build/
bin/test      # build, then run the tests offscreen
cmake --install build --prefix ~/.local   # put it in the app launcher
```

Needs `cmake`, a C++ compiler, Qt 6 (base, declarative, svg, wayland) and `wl-clipboard` for `rinse clip`.

## Layout

- `src/ops.{h,cpp}`: every text tool, as plain functions of the text.
- `src/backend.{h,cpp}`: runs the tools on the editor as one undoable step, counts, find and replace, the hidden-character marks, and the quote setting (`~/.config/rinse/settings.json`).
- `src/cli.{h,cpp}`: the commands that need no window.
- `src/Main.qml`: the window.
- `src/theme.*`, `src/translator.*`: follow the Omarchy theme and language (shared with every Omarchy app).

## Credit

Made by Kirk Fuson ([EchoLine](https://echoline.digital)). MIT licensed; see [LICENSE](LICENSE). Emoji names are Unicode's, by way of the [emojis](https://crates.io/crates/emojis) crate's table (MIT/Apache-2.0). Rinse began as a Rust app; this is its Omarchy-native rebuild.
