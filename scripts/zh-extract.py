#!/usr/bin/env python3
"""List the wide string literals the mod shows, so they can be translated.

Every user-visible line in Florinida FR is an L"..." literal in the mod's own sources: the menus
(*-menu.inc), the radio (radio.cpp), the patrol logic (patrol.cpp, patrol/*.inc) and the callouts.
This script reads them, decodes the escapes the compiler would, and writes the unique ones with the
first place each appears:

    python3 scripts/zh-extract.py             # report to stdout
    python3 scripts/zh-extract.py --write     # i18n/zh-source.txt
"""
import argparse
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "i18n", "zh-source.txt")
# Renderer and tests draw or assert their own English; the installer is a separate WinForms app.
SKIP_DIRS = {".git", "out", "renderer", "tests", "setup", "assets", ".github"}
LITERAL = re.compile(r'L"((?:[^"\\]|\\.)*)"')
ESCAPE = re.compile(r"\\(n|t|r|0|\\|\"|u[0-9a-fA-F]{4}|x[0-9a-fA-F]{2})")


def decode(text):
    def one(match):
        token = match.group(1)
        if token == "n":
            return "\n"
        if token == "t":
            return "\t"
        if token == "r":
            return "\r"
        if token == "0":
            return "\0"
        if token == "\\":
            return "\\"
        if token == '"':
            return '"'
        if token[0] in "ux":
            return chr(int(token[1:], 16))
        return token

    return ESCAPE.sub(one, text)


def sources():
    for dirpath, dirnames, names in os.walk(ROOT):
        rel = os.path.relpath(dirpath, ROOT)
        head = rel.split(os.sep)[0]
        dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS and not (head in SKIP_DIRS)]
        if head in SKIP_DIRS:
            continue
        for name in names:
            if name.endswith((".cpp", ".hpp", ".h", ".inc")):
                yield os.path.join(dirpath, name)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--write", action="store_true", help="write i18n/zh-source.txt")
    parser.add_argument("--json", action="store_true", help="print JSON of the unique literals")
    args = parser.parse_args()

    found = {}
    for path in sources():
        rel = os.path.relpath(path, ROOT)
        text = open(path, encoding="utf-8", errors="replace").read()
        for match in LITERAL.finditer(text):
            value = decode(match.group(1))
            if not value.strip():
                continue
            line = text.count("\n", 0, match.start()) + 1
            found.setdefault(value, f"{rel}:{line}")

    if args.json:
        print(json.dumps(found, ensure_ascii=False, indent=1))
        return
    print(f"{len(found)} unique literals in {sum(1 for _ in sources())} files")
    if args.write:
        with open(OUT, "w", encoding="utf-8", newline="\n") as f:
            for value in sorted(found, key=lambda s: (found[s].split(":")[0], s.lower())):
                f.write(f"{found[value]}\t{value.replace(chr(10), chr(92) + 'n')}\n")
        print("written", os.path.relpath(OUT, ROOT))


if __name__ == "__main__":
    main()