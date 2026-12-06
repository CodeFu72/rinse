#!/usr/bin/env python3
"""Rebuilds src/i18n/en.json from every qsTr()/tr() text in src/.

Keeps the English plural forms already written for counted strings; a new
counted string gets its "other" form copied into "one", to be fixed by hand.
The tests check the result (englishCatalogListsEveryString).
"""
import glob
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CATALOG = os.path.join(ROOT, "src", "i18n", "en.json")


def strip_comments(code):
    out, i, n = [], 0, len(code)
    while i < n:
        if code.startswith("//", i):
            i = code.find("\n", i)
            i = n if i < 0 else i
        elif code.startswith("/*", i):
            i = code.find("*/", i + 2)
            i = n if i < 0 else i + 2
        elif code[i] in "\"'":
            quote, j = code[i], i + 1
            while j < n and code[j] != quote:
                j += 2 if code[j] == "\\" else 1
            out.append(code[i:j + 1])
            i = j + 1
        else:
            out.append(code[i])
            i += 1
    return "".join(out)


def unescape(raw):
    return re.sub(r"\\(u[0-9a-fA-F]{4}|.)", lambda m: {"n": "\n", "t": "\t"}.get(m.group(1), chr(int(m.group(1)[1:], 16)) if m.group(1).startswith("u") else m.group(1)), raw)


found = {}
for path in sorted(glob.glob(os.path.join(ROOT, "src", "*.*"))):
    if not path.endswith((".qml", ".js", ".cpp", ".h")):
        continue
    code = strip_comments(open(path, encoding="utf-8").read())
    for m in re.finditer(r"\b(?:qsTr|tr)\s*\(\s*((?:\"(?:[^\"\\]|\\.)*\"\s*)+)", code):
        text = "".join(unescape(p) for p in re.findall(r"\"((?:[^\"\\]|\\.)*)\"", m.group(1)))
        depth, commas, i = 0, 0, m.end()
        while i < len(code):
            c = code[i]
            if c in "\"'":
                j = i + 1
                while j < len(code) and code[j] != c:
                    j += 2 if code[j] == "\\" else 1
                i = j + 1
                continue
            if c in "([{":
                depth += 1
            elif c in ")]}":
                if depth == 0:
                    break
                depth -= 1
            elif c == "," and depth == 0:
                commas += 1
            i += 1
        found[text] = found.get(text, False) or commas >= 2

old = json.load(open(CATALOG, encoding="utf-8")) if os.path.exists(CATALOG) else {}
catalog = {}
for text in sorted(found):
    if found[text]:
        kept = old.get(text)
        catalog[text] = kept if isinstance(kept, dict) else {"one": text, "other": text}
    else:
        catalog[text] = text
with open(CATALOG, "w", encoding="utf-8") as f:
    json.dump(catalog, f, ensure_ascii=False, indent=2)
    f.write("\n")
new = sorted(set(catalog) - set(old))
gone = sorted(set(old) - set(catalog))
print(f"{len(catalog)} strings; {len(new)} new, {len(gone)} removed")
for text in new:
    print("  +", text)
