#!/usr/bin/env python3
"""Keep Rinse's translations in step with src/i18n/en.json, the way Folio's
scripts/i18n-sync.py does, with Claude Code (`claude -p`) as the translator.

  i18n-sync.py pending            what each language still needs
  i18n-sync.py translate CODE...  fill those languages' pending strings

A catalog maps English text to its translation, so a changed English string
is a new key. A string is pending when its key is missing or its translation
doesn't fit (a placeholder lost, the wrong plural forms). Keys en.json no
longer has are pruned. The model only returns text: this script checks every
value and writes each <code>.json itself. Pending strings show in English.
"""
import argparse
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
I18N = ROOT / "src/i18n"
MODEL = os.environ.get("RINSE_I18N_MODEL", "sonnet")
CLAUDE = os.environ.get("CLAUDE_BIN", "claude")
BATCH = 80
TIMEOUT = 900

# Omarchy's 49 translations (default/i18n/locales.json), by English name.
LANGUAGES = {
    "ar": "Arabic", "bg": "Bulgarian", "bn": "Bengali", "ca": "Catalan", "cs": "Czech", "da": "Danish",
    "de": "German", "el": "Greek", "es-MX": "Mexican Spanish", "et": "Estonian", "fa": "Persian",
    "fi": "Finnish", "fil": "Filipino", "fr": "French", "ga": "Irish", "he": "Hebrew", "hi": "Hindi",
    "hr": "Croatian", "hu": "Hungarian", "id": "Indonesian", "is": "Icelandic", "it": "Italian",
    "ja": "Japanese", "ko": "Korean", "lt": "Lithuanian", "lv": "Latvian", "ms": "Malay", "nl": "Dutch",
    "no": "Norwegian Bokmål", "pl": "Polish", "pt": "European Portuguese", "pt-BR": "Brazilian Portuguese",
    "ro": "Romanian", "ru": "Russian", "si": "Sinhala", "sk": "Slovak", "sl": "Slovenian", "sr": "Serbian",
    "sv": "Swedish", "sw": "Swahili", "ta": "Tamil", "th": "Thai", "tr": "Turkish", "uk": "Ukrainian",
    "ur": "Urdu", "uz": "Uzbek", "vi": "Vietnamese", "zh-CN": "Simplified Chinese",
    "zh-TW": "Traditional Chinese",
}

# Every plural category Translator::pluralCategory (src/translator.cpp)
# reaches for a language, plus "other"; the same table as Folio's.
PLURALS = {
    **dict.fromkeys(["ja", "ko", "zh-CN", "zh-TW", "th", "vi", "id", "ms"], ["other"]),
    **dict.fromkeys(["fr", "pt-BR", "ca", "es-MX", "it", "pt"], ["one", "many", "other"]),
    **dict.fromkeys(["cs", "sk", "hr", "sr", "lt", "ro"], ["one", "few", "other"]),
    **dict.fromkeys(["pl", "ru", "uk"], ["one", "few", "many", "other"]),
    "sl": ["one", "two", "few", "other"],
    "lv": ["zero", "one", "other"],
    "ar": ["zero", "one", "two", "few", "many", "other"],
    "he": ["one", "two", "other"],
    "ga": ["one", "two", "few", "many", "other"],
}

NOTES = {
    "pt": "Portuguese as written in Portugal (ficheiro, ecrã, utilizador, estar a fazer); Brazilian forms are a defect.",
    "sr": "Serbian in Cyrillic script.",
    "no": "Norwegian Bokmål.",
}

GUIDE = """You translate the interface of Rinse, a small desktop app for the Omarchy Linux desktop that cleans pasted text: it strips hidden characters, fixes spacing, quotes and case, and offers offline AI rewrites through Ollama.

Rules:
- Short, natural interface wording, as a native speaker's app would say it. Match the English's tone: plain and friendly.
- Keep every placeholder exactly: %1, %2, %Ln, %n.
- Keep these unchanged: Rinse, Omarchy, Ollama, Obsidian, Markdown, Unicode, ASCII, HTML, URL, JSON, emoji characters, arrows (→ ↑ ↓), keyboard keys (Ctrl, Shift, Enter, F1, Ctrl+Z), commands and code (ollama pull, omarchy pkg add, ~/.local/...), model names, and examples shown in quotes or code style that are literal text the user types or sees (like “Hello World”, 'it's', lorem ipsum, snake_case, camelCase, kebab-case, Title Case, UPPERCASE) only when they demonstrate a format the tool produces; translate surrounding words.
- Use the language's own quotation marks where English uses “ ”.
- Plural entries: the English gives "one" and "other" forms. Return an object with exactly the categories listed for that string, each a full phrase with its placeholders.

Reply with ONLY a JSON object, no code fence, no comments: each English key exactly as given, mapped to its translation (a string, or for plural entries an object of categories)."""


def read_json(path, default=None):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        return default


def write_catalog(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def placeholders(text):
    return sorted(re.findall(r"%(?:L?n|\d)", text))


def valid(source, value, categories):
    if isinstance(source, dict):
        if not isinstance(value, dict) or set(value) != set(categories):
            return False
        want = placeholders(source["other"])
        return all(isinstance(v, str) and v.strip() and placeholders(v) == want for v in value.values())
    return isinstance(value, str) and value.strip() != "" and placeholders(value) == placeholders(source)


def categories(code):
    return PLURALS.get(code, ["one", "other"])


def english():
    return read_json(I18N / "en.json")


def checked(code, catalog, en):
    return {k: v for k, v in catalog.items() if k in en and valid(en[k], v, categories(code))}


def pending(code):
    en = english()
    have = checked(code, read_json(I18N / f"{code}.json", {}), en)
    return [k for k in en if k not in have], have


def cmd_pending(_args):
    out = {code: len(pending(code)[0]) for code in LANGUAGES}
    print(json.dumps(out, indent=1))


def ask(prompt):
    command = [CLAUDE, "-p", "--model", MODEL, "--tools", "", "--no-session-persistence",
               "--output-format", "text"]
    result = subprocess.run(command, input=prompt, capture_output=True, text=True, timeout=TIMEOUT)
    if result.returncode != 0:
        raise RuntimeError(result.stderr.strip()[:300] or f"claude exited {result.returncode}")
    text = result.stdout.strip()
    text = re.sub(r"^```(?:json)?\s*|\s*```$", "", text)
    start, end = text.find("{"), text.rfind("}")
    return json.loads(text[start:end + 1])


def translate(code):
    en = english()
    todo, have = pending(code)
    name = LANGUAGES[code]
    for attempt in range(3):
        if not todo:
            break
        for i in range(0, len(todo), BATCH):
            batch = todo[i:i + BATCH]
            items = {}
            for key in batch:
                items[key] = ({"one": en[key]["one"], "other": en[key]["other"],
                               "categories_needed": categories(code)} if isinstance(en[key], dict) else key)
            # A few finished strings keep wording consistent across batches.
            reference = dict(list(have.items())[:40])
            prompt = (f"{GUIDE}\n\nTarget language: {name} ({code}). {NOTES.get(code, '')}\n\n"
                      f"Already translated, for consistent terms:\n{json.dumps(reference, ensure_ascii=False)}\n\n"
                      f"Translate:\n{json.dumps(items, ensure_ascii=False, indent=1)}")
            try:
                answer = ask(prompt)
            except Exception as error:  # a failed batch is retried on the next attempt
                print(f"{code}: batch failed: {error}", file=sys.stderr)
                continue
            for key in batch:
                if key in answer and valid(en[key], answer[key], categories(code)):
                    have[key] = answer[key]
            write_catalog(I18N / f"{code}.json", {k: have[k] for k in en if k in have})
        todo = [k for k in en if k not in have]
    print(f"{code}: {len(en) - len(todo)}/{len(en)}" + (f", {len(todo)} still English" if todo else ""))
    return code, len(todo)


def cmd_translate(args):
    codes = list(LANGUAGES) if args.codes == ["all"] else args.codes
    unknown = [c for c in codes if c not in LANGUAGES]
    if unknown:
        sys.exit(f"unknown language: {', '.join(unknown)}")
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(translate, codes))
    left = {c: n for c, n in results if n}
    print("all done" if not left else f"incomplete: {left}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("pending").set_defaults(func=cmd_pending)
    t = sub.add_parser("translate")
    t.add_argument("codes", nargs="+", help="language codes, or all")
    t.add_argument("--jobs", type=int, default=4)
    t.set_defaults(func=cmd_translate)
    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
