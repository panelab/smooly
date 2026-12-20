#!/usr/bin/env python3
"""The English strings the app can show, for translating (src/app/i18n.h).

  python3 tools/i18n.py           write src/app/i18n/strings.json and sync every <lang>.json
                                  (new strings added as "", gone ones dropped), then report
  python3 tools/i18n.py --check   fail when strings.json is out of date or a translation
                                  lacks a string (CI)

Sources: qsTr("...") in QML; T("...") and I18N_NOOP("...") in src/app; and the option
tables in src/core/config.h that the app shows through T().
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "src" / "app"
OUT = APP / "i18n"

# config.h tables the app passes through T() (backend.cpp list(), labels, models.cpp).
CONFIG_TABLES = ["kButtonActions", "kScrollActions", "kDragActions", "kExclModes",
                 "kExclWholeName", "kShapes"]
LIT = r'"((?:[^"\\\n]|\\.)*)"'


def unescape(s):
    return re.sub(r'\\(u[0-9a-fA-F]{4}|.)',
                  lambda m: chr(int(m.group(1)[1:], 16)) if m.group(1)[0] == "u"
                  else {"n": "\n", "t": "\t"}.get(m.group(1), m.group(1)), s)


def initializer(text, name):
    """The `{ ... }` (or `= L"..."`) after `name` in a declaration."""
    m = re.search(r'\b' + name + r'\s*(?:\[\w*\])?\s*=\s*', text)
    if not m:
        sys.exit(f"i18n.py: {name} not found")
    i = m.end()
    if text[i] != "{":
        return text[i:text.index(";", i)]
    depth = 0
    for j in range(i, len(text)):
        depth += {"{": 1, "}": -1}.get(text[j], 0)
        if depth == 0:
            return text[i:j + 1]
    sys.exit(f"i18n.py: unbalanced {name}")


def collect():
    found = set()
    for f in sorted((APP / "qml").rglob("*.qml")):
        calls = r'\bqsTr\(\s*' + LIT + r'(?:\s*,\s*' + LIT + r')?'
        for source, hint in re.findall(calls, f.read_text("utf-8")):
            found.add((unescape(hint) + "::" if hint else "") + unescape(source))
    for f in sorted(list(APP.glob("*.cpp")) + list(APP.glob("*.h")) + list(APP.glob("*.mm"))):
        if f.name == "i18n.h":
            continue
        t = f.read_text("utf-8")
        found.update(unescape(s) for s in re.findall(r'\b(?:T|I18N_NOOP)\(\s*' + LIT, t))
    backend = (APP / "backend.cpp").read_text("utf-8")
    config = (ROOT / "src" / "core" / "config.h").read_text("utf-8")
    tables = set(CONFIG_TABLES) | set(re.findall(r'\blist\((k\w+)\)', backend))
    for name in sorted(tables):
        src = backend if re.search(r'\b' + name + r'\[\d*\]\s*=', backend) else config
        found.update(unescape(s) for s in re.findall(r'L' + LIT, initializer(src, name)))
    found.discard("")
    return sorted(found)


def languages():
    return sorted(p for p in OUT.glob("*.json") if p.name != "strings.json")


def placeholders(s):
    return sorted(re.findall(r'%\d', s))


def main():
    check = "--check" in sys.argv
    strings = collect()
    path = OUT / "strings.json"
    text = json.dumps(strings, ensure_ascii=False, indent=1) + "\n"
    bad = False
    if check:
        if not path.exists() or path.read_text("utf-8") != text:
            print("strings.json is out of date: run python3 tools/i18n.py")
            bad = True
    else:
        OUT.mkdir(exist_ok=True)
        path.write_text(text, "utf-8")
    for lang in languages():
        tr = json.loads(lang.read_text("utf-8"))
        missing = [s for s in strings if not tr.get(s)]
        wrong = [s for s in strings if tr.get(s) and placeholders(tr[s]) != placeholders(s)]
        if not check:
            synced = {s: tr.get(s, "") for s in strings}
            lang.write_text(json.dumps(synced, ensure_ascii=False, indent=1) + "\n", "utf-8")
        print(f"{lang.stem:6} {len(strings) - len(missing)}/{len(strings)} translated"
              + (f", {len(wrong)} with wrong placeholders" if wrong else ""))
        for s in wrong:
            print(f"  placeholders differ: {s!r}")
        if check and (missing or wrong):
            for s in missing[:5]:
                print(f"  missing: {s!r}")
            bad = True
    print(f"{len(strings)} strings")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
