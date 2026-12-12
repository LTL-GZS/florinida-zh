"""Coverage self-check for the Chinese language layer.

Walks the same files `zh-apply.py` rewrites, collects every wrapped literal, and compares the set with
`i18n/zh-CN.json`. Anything wrapped but missing is shown in English at run time, so a non-zero exit here
means the translation is incomplete rather than that the build is broken.
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TARGETS = [
    "radio.cpp", "gps.cpp", "patrol.cpp",
    "callouts.hpp", "patrol.hpp", "mdt.hpp", "gps.hpp", "patrol-audio.hpp",
]
WRAPPED = re.compile(r'ZW\(\s*((?:L?"(?:[^"\\]|\\.)*"\s*)+)\)', re.S)
ESCAPE = re.compile(r'\\(u[0-9a-fA-F]{4}|x[0-9a-fA-F]{1,4}|.)')
SIMPLE = {"n": "\n", "t": "\t", "r": "\r", "0": "\0"}


def literal(text):
    """Joined value of one or more adjacent wide literals, with the escapes C++ would resolve."""
    def unescape(match):
        token = match.group(1)
        if token[0] in "ux":
            return chr(int(token[1:], 16))
        return SIMPLE.get(token, token)

    return "".join(
        ESCAPE.sub(unescape, piece)
        for piece in re.findall(r'L?"((?:[^"\\]|\\.)*)"', text))


def sources():
    files = [ROOT / name for name in TARGETS if (ROOT / name).exists()]
    files += sorted(ROOT.glob("*.inc"))
    for folder in ("patrol", "renderer"):
        for suffix in ("*.inc", "*.hpp", "*.h"):
            files += sorted((ROOT / folder).glob(suffix))
    return files


def main():
    book = json.loads((ROOT / "i18n" / "zh-CN.json").read_text(encoding="utf-8"))["strings"]
    todo = set(json.loads((ROOT / "i18n" / "zh-todo.json").read_text(encoding="utf-8")))
    skip = {line.split("\t")[2] for line in
            (ROOT / "i18n" / "zh-skip.txt").read_text(encoding="utf-8").splitlines() if line.count("\t") >= 2}
    seen, missing, unsure = set(), {}, set()
    for path in sources():
        for match in WRAPPED.finditer(path.read_text(encoding="utf-8")):
            text = literal(match.group(1))
            seen.add(text)
            if not text or text in book or text in skip:
                continue
            if text in todo:
                missing.setdefault(path.relative_to(ROOT).as_posix(), []).append(text)
            else:
                unsure.add(text)
    unused = sorted(set(book) - seen)
    total = sum(len(items) for items in missing.values())
    print(f"{len(seen)} wrapped literals, {len(book)} translations, "
          f"{total} untranslated, {len(unsure)} not classified, {len(unused)} unused")
    for path, items in sorted(missing.items()):
        print(f"\n{path}: {len(items)}")
        for item in items[:10]:
            print(f"  {item}")
    if unsure:
        print("\nwrapped but never classified (new upstream text?):")
        for item in sorted(unsure)[:20]:
            print(f"  {item}")
    if unused:
        print("\nunused keys (upstream wording may have changed):")
        for item in unused[:20]:
            print(f"  {item}")
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main())