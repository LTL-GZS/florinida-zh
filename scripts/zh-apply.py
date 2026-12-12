#!/usr/bin/env python3
"""Wraps the mod's wide string literals in ZW(...) so they go through the Chinese table.

A literal with no entry in the pack comes back unchanged, so wrapping is safe for technical strings
too: an ini key or a dll name is handed through untouched. Three kinds of line are left alone:

  * comments,
  * the ini-key tables (controlNames, siteNames, imageName, dialCharacters), which are matched
    against settings rather than shown,
  * anything already inside ZW(...).

A `constexpr` initialiser cannot call the table, so a line that gets wrapped loses `constexpr`
(it keeps `const`, so the table is still built once, at load instead of at compile time).

    python3 scripts/zh-apply.py            # dry run
    python3 scripts/zh-apply.py --apply    # rewrite the sources
"""
import argparse
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PACK = os.path.join(ROOT, "i18n", "zh-CN.json")
TARGETS = ["radio.cpp", "gps.cpp", "patrol.cpp", "callouts.hpp", "patrol.hpp", "mdt.hpp", "gps.hpp", "patrol-audio.hpp"]
INCLUDE_OWNERS = ["radio.cpp", "gps.cpp", "patrol.cpp", "callouts.hpp", "patrol.hpp", "mdt.hpp", "gps.hpp"]
INCLUDE = '#include "i18n/zh.hpp"'

RUN = re.compile(r'L"(?:[^"\\]|\\.)*"(?:\s*L"(?:[^"\\]|\\.)*")*')
SINGLE = re.compile(r'L"((?:[^"\\]|\\.)*)"')
ESCAPE = re.compile(r"\\(n|t|r|0|\\|\"|u[0-9a-fA-F]{4}|x[0-9a-fA-F]{2})")
# Settings, not text: these tables are compared with the ini file.
SKIP = (re.compile(r"\b(controlNames|siteNames|imageName|dialCharacters)\b"),)


def decode(text):
    def one(match):
        token = match.group(1)
        if token in ("n", "t", "r", "0"):
            return {"n": "\n", "t": "\t", "r": "\r", "0": "\0"}[token]
        if token in ("\\", '"'):
            return token
        if token[0] in "ux":
            return chr(int(token[1:], 16))
        return token

    return ESCAPE.sub(one, text)


def targets():
    for name in TARGETS:
        path = os.path.join(ROOT, name)
        if os.path.exists(path):
            yield path
    # Menu fragments at the repository root pull their literals into radio.cpp / patrol.cpp verbatim.
    for name in sorted(os.listdir(ROOT)):
        if name.endswith(".inc"):
            yield os.path.join(ROOT, name)
    folder = os.path.join(ROOT, "patrol")
    for name in sorted(os.listdir(folder)):
        if name.endswith((".inc", ".hpp", ".h")):
            yield os.path.join(folder, name)


def in_comment(line, index):
    head = line[:index]
    return "//" in head and head.count('"') % 2 == 0


def wrap_line(line, pack):
    if any(pattern.search(line) for pattern in SKIP):
        return line, 0
    pieces = []
    last = 0
    changed = 0
    for match in RUN.finditer(line):
        if in_comment(line, match.start()) or line[: match.start()].rstrip().endswith(("ZW(", "zh(")):
            continue
        pieces.append(line[last:match.start()])
        pieces.append("ZW(" + match.group(0) + ")")
        last = match.end()
        changed += 1
    if not changed:
        return line, 0
    pieces.append(line[last:])
    out = "".join(pieces)
    if "constexpr" in out:
        out = out.replace("constexpr", "const")
        while "const const" in out:
            out = out.replace("const const", "const")
    return out, changed


def scan_scopes(lines):
    """Innermost open brace owner per line, so a declaration can tell class member from function body."""
    stack, pending, owners = [], "", []
    for line in lines:
        owners.append(stack[-1] if stack else "")
        pending = ""
        for char in line:
            if char == "{":
                stack.append(pending.strip())
                pending = ""
            elif char == "}":
                pending = ""
                if stack:
                    stack.pop()
            elif char == ";":
                pending = ""
            else:
                pending += char
    return owners


def class_scope(owners, number):
    """A static member keeps its initialiser, so it needs `inline`; a block-scope local does not."""
    return bool(re.match(r"(struct|class)\s", owners[number]))


def relax_blocks(lines, path):
    """`constexpr T table[]{...}` spanning lines: drop constexpr when any of its entries is wrapped.

    C++ evaluates a constexpr initialiser at compile time, and the table is a run-time lookup, so the
    declaration becomes `const`: still built once, just at load instead of at compile time. A table
    inside a class needs `inline static const`, and one that pulls its rows in with #include needs the
    included file read to find the wrapped rows.
    """
    folder = os.path.dirname(path)
    owners = scan_scopes(lines)
    changed = 0
    for number, line in enumerate(lines):
        if "constexpr" not in line:
            continue
        depth = 0
        wrapped = "ZW(" in line
        for probe in lines[number : number + 400]:
            depth += probe.count("{") - probe.count("}")
            wrapped = wrapped or "ZW(" in probe
            include = re.search(r'#include\s+"([^"]+\.(?:inc|hpp|h))"', probe)
            if include and not wrapped:
                target = os.path.join(folder, include.group(1))
                if os.path.exists(target) and "ZW(" in open(target, encoding="utf-8").read():
                    wrapped = True
            if depth <= 0 and ";" in probe:
                break
        if not wrapped:
            continue
        if "static constexpr" in line and class_scope(owners, number):
            line = line.replace("static constexpr", "inline static const")
        else:
            line = line.replace("constexpr", "const")
        while "const const" in line:
            line = line.replace("const const", "const")
        while "inline inline" in line:
            line = line.replace("inline inline", "inline")
        lines[number] = line
        changed += 1
    return changed


def add_include(text):
    if INCLUDE in text:
        return text
    lines = text.splitlines(keepends=True)
    index = next((n for n, line in enumerate(lines) if line.lstrip().startswith("#include")), -1)
    if index < 0:
        lines.insert(0, INCLUDE + "\n")
        return "".join(lines)
    while index + 1 < len(lines) and lines[index + 1].lstrip().startswith("#include"):
        index += 1
    lines.insert(index + 1, INCLUDE + "\n")
    return "".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--apply", action="store_true", help="rewrite the files")
    args = parser.parse_args()

    pack = {decode(k): v for k, v in json.load(open(PACK, encoding="utf-8"))["strings"].items()}

    total = files = 0
    for path in targets():
        text = open(path, encoding="utf-8").read()
        out = []
        changed = 0
        for line in text.splitlines(keepends=True):
            new, count = wrap_line(line, pack)
            changed += count
            out.append(new)
        if changed:
            files += 1
            total += changed
            relax_blocks(out, path)
            if args.apply:
                open(path, "w", encoding="utf-8", newline="\n").write("".join(out))

    for name in INCLUDE_OWNERS:
        path = os.path.join(ROOT, name)
        if not os.path.exists(path):
            continue
        text = open(path, encoding="utf-8").read()
        if INCLUDE not in text:
            if args.apply:
                open(path, "w", encoding="utf-8", newline="\n").write(add_include(text))
            print(("added" if args.apply else "would add"), "include:", name)

    print(("wrapped" if args.apply else "would wrap"), total, "literals in", files, "files")


if __name__ == "__main__":
    main()