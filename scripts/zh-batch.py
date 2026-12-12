"""Batch translation helper.

`dump <file> <batch>` writes i18n/parts/<batch>-en.txt (index|english) for everything the extractor found
in that source file and the dictionary still lacks. `merge <batch>` folds i18n/parts/<batch>-zh.txt
(index<TAB>chinese, same order) back into i18n/zh-CN.json. Working from indices keeps the English keys
byte-exact, which matters for literals with leading or trailing spaces.
"""
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PARTS = ROOT / "i18n" / "parts"


def load():
    todo = json.loads((ROOT / "i18n" / "zh-todo.json").read_text(encoding="utf-8"))
    book = json.loads((ROOT / "i18n" / "zh-CN.json").read_text(encoding="utf-8"))
    owner = {}
    for line in (ROOT / "i18n" / "zh-source.txt").read_text(encoding="utf-8").splitlines():
        where, _, text = line.partition("\t")
        owner.setdefault(text, where.rsplit(":", 1)[0])
    return todo, book, owner


def dump(source, batch):
    todo, book, owner = load()
    rows = [text for text in todo if text not in book["strings"] and owner.get(text) == source]
    PARTS.mkdir(parents=True, exist_ok=True)
    out = PARTS / f"{batch}-en.txt"
    out.write_text("".join(f"{i}|{text}\n" for i, text in enumerate(rows, 1)), encoding="utf-8")
    print(f"{len(rows)} strings -> {out.name}")


def merge(batch):
    _, book, owner = load()
    keys = []
    for line in (PARTS / f"{batch}-en.txt").read_text(encoding="utf-8").splitlines():
        _, _, text = line.partition("|")
        keys.append(text)
    translated = {}
    for line in (PARTS / f"{batch}-zh.txt").read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        index, _, chinese = line.partition("\t")
        translated[int(index)] = chinese
    missing = [i for i in range(1, len(keys) + 1) if i not in translated]
    if missing:
        print(f"missing indices: {missing[:20]}")
        return 1
    for i, text in enumerate(keys, 1):
        book["strings"][text] = translated[i]
    book["strings"] = dict(sorted(book["strings"].items()))
    (ROOT / "i18n" / "zh-CN.json").write_text(
        json.dumps(book, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"merged {len(keys)}, {len(book['strings'])} total")
    return 0


def status():
    todo, book, owner = load()
    left = [t for t in todo if t not in book["strings"] and not owner.get(t, "").startswith("i18n")]
    counts = {}
    for text in left:
        counts[owner.get(text, "?")] = counts.get(owner.get(text, "?"), 0) + 1
    print(f"{len(book['strings'])} translated, {len(left)} to go")
    for name, count in sorted(counts.items(), key=lambda kv: -kv[1]):
        print(f"{count:5} {name}")


if __name__ == "__main__":
    command = sys.argv[1] if len(sys.argv) > 1 else "status"
    if command == "dump":
        dump(sys.argv[2], sys.argv[3])
    elif command == "merge":
        sys.exit(merge(sys.argv[2]))
    else:
        status()