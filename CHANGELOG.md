# Changelog

## 0.2.1 — 2026-11-26

Before announcing Rinse, Gemini 4 Neon High read the whole code without changing anything and reported 21 findings. Claude checked each one against the code and fixed all of them in two batches, with tests (33 pass, up from 27).

**Safety and your text**
- Pasting text with Windows line breaks could double the whole document, or delete text after a selection. Fixed; line breaks are converted first.
- Dropping a file or link outside the text box replaced the whole window (and your text). Now nothing happens, and the window refuses to leave its own page.
- The local server's secret was made from the process number and the time. It's now 32 random bytes.
- The offline AI now ignores proxy settings, so your text can't be routed through a proxy by accident.
- Settings are written one at a time, and a damaged settings file is set aside instead of being replaced (your saved tasks can be recovered).
- "Copied" now means copied: a failed clipboard write shows an error, and a missing wl-clipboard says how to install it.
- A tool or Replace that finishes after you've kept typing no longer pastes over the wrong spot.
- Ctrl+Enter in the Replace box no longer also runs Smart Clean; shortcuts don't reach the editor while a dialog is open.
- The installer works on a brand-new account and checks for the build tools first.

**Correctness and polish**
- HTML → text no longer leaks a page's title or swallows text after an unclosed style block.
- Find with ^, $ or .*? (from the Patterns menu) shows "N spots" instead of a broken counter; Replace one replaces once.
- The hidden-character count, the highlights and Smart Clean now agree (stray zero-width joiners, Hangul fillers).
- Light themes: the Smart Clean button, the logo and gold accents are readable.
- The neon grid pauses while Rinse isn't the active window. Idle CPU in the background went from 47 to 16 ticks per 10 seconds (measured).
- Long texts: moving between find matches no longer redraws everything; hidden-character marking switches off above 200,000 characters.
- `rinse run` reports unreadable input instead of printing nothing; unknown commands print help instead of opening the window; `rinse --version`.
- `rinse clip` reports only the hidden characters it actually removed.
- Theme files with comments or single quotes are read correctly; theme updates done by renaming a file are noticed.
- Sorting, upside-down text with emoji, and AI replies that contain quoted dialogue are handled better.
- Ollama is found on PATH; empty XDG folders are ignored; README lists every package needed.

## 0.2.0 — 2026-11-26 (first public release)

Rinse is a text cleaner for Omarchy: paste anything, take out the hidden junk and odd formatting, copy it back out. 55 tools, your own one-click tasks, `rinse clip` for cleaning the clipboard from a key, and optional offline AI rewrites through Ollama.

**New in this release**
- **Wears your Omarchy theme.** Rinse takes its colors from the running Omarchy theme and changes with it live when you switch (file watches, no polling).
- **Frosted glass, like Ghostty.** With Omarchy's glassy windows on, Rinse is see-through at the same level your theme gives Ghostty, and the compositor frosts what shows behind it. With glassy windows off, it stays solid.
- **Synthwave** (the original look) is one click away in Settings → Look.
- **Safer local server.** It answers only requests addressed to itself, and its secret goes straight into Rinse's window instead of being served in the page.
- Plain installer (`scripts/install.sh`) with a launcher entry and a "Rinse the clipboard" action.

## 0.1.0 — 2026-11-03

First version, for my own desktop: Smart Clean, the tool sidebar, Show hidden, Find & Replace, tasks, `rinse clip`, and offline AI rewrites.
