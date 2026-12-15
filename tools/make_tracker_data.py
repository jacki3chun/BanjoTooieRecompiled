"""Fills the location kinds table of assets/tooie_tracker.html from the apworld.

Usage: python tools/make_tracker_data.py <path to worlds/banjo_tooie_recomp>

A location's kind is its group in Locations.py (LocationData's last field):
the tracker sorts checks into columns by it. The datapackage the server sends
has no groups, so the table lives in the page.
"""
import collections
import json
import pathlib
import re
import sys

PAGE = pathlib.Path(__file__).resolve().parent.parent / "assets" / "tooie_tracker.html"
BEGIN = "// BEGIN GENERATED: location kinds"
END = "// END GENERATED"


def main() -> None:
    source = (pathlib.Path(sys.argv[1]) / "Locations.py").read_text(encoding="utf-8")
    kinds = collections.defaultdict(list)
    for btid, group in re.findall(r'LocationData\(\s*(\d+)\s*,[^)\n]*?"([^"]+)"\s*\)', source):
        kinds[group].append(int(btid))
    lines = ["const KINDS = {"]
    for group in sorted(kinds):
        lines.append(f"  {json.dumps(group)}: {json.dumps(sorted(set(kinds[group])), separators=(',', ':'))},")
    lines.append("};")

    page = PAGE.read_text(encoding="utf-8")
    start = page.index(BEGIN)
    start = page.index("\n", start) + 1
    end = page.index(END, start)
    PAGE.write_text(page[:start] + "\n".join(lines) + "\n" + page[end:], encoding="utf-8", newline="\n")
    print(", ".join(f"{g} {len(v)}" for g, v in sorted(kinds.items())))


if __name__ == "__main__":
    main()
