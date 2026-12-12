"""Merge translation fragments into i18n/zh-CN.json.

Each fragment is a UTF-8 TSV: one `english<TAB>chinese` pair per line, `#` starts a comment line.
Keys must match the extracted literal byte for byte; the script refuses anything the extractor never saw.
"""
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BOOK = ROOT / "i18n" / "zh-CN.json"


def main(argv):
    known = {json.loads(line)["text"] for line in (ROOT / "i18n" / "zh-source.jsonl").read_text(encoding="utf-8").splitlines()}
    book = json.loads(BOOK.read_text(encoding="utf-8"))
    strings = book["strings"]
    added = unknown = 0
    for fragment in argv:
        for raw in Path(fragment).read_text(encoding="utf-8").splitlines():
            if not raw.strip() or raw.lstrip().startswith("#"):
                continue
            english, _, chinese = raw.partition("\t")
            if not chinese.strip():
                continue
            if english not in known:
                print(f"unknown source: {english!r}")
                unknown += 1
                continue
            if strings.get(english) != chinese:
                strings[english] = chinese
                added += 1
    keys = sorted(strings)
    book["strings"] = {key: strings[key] for key in keys}
    BOOK.write_text(json.dumps(book, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"merged {added} entries, {len(book['strings'])} total, {unknown} unknown")
    return 1 if unknown else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))