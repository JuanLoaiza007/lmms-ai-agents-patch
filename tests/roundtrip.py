#!/usr/bin/env python3
"""Official project -> modular -> official: nothing may be lost.

  python3 tests/roundtrip.py <lmms binary> <project or folder> ...

The comparison is written apart from the C++ one, so that both cannot be wrong alike.
What LMMS itself writes when it upgrades the original is the reference.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

LOOSE = {"note", "pattern", "bbtco", "automationpattern"}
ENV = {**os.environ, "QT_QPA_PLATFORM": "offscreen"}


def clean(text):
    try:
        return f"{float(text):.5g}"
    except ValueError:
        return text.strip()


def flat(node):
    """A value that is equal for equal songs, whatever the order of notes and blocks."""
    skip = {"len"} if node.tag == "pattern" else {"color"} if node.tag == "bbtco" and node.get("usestyle") == "1" else set()
    kids = [flat(c) for c in node]
    fixed = [k for k in kids if k[0] not in LOOSE]
    loose = sorted((k for k in kids if k[0] in LOOSE), key=repr)
    attributes = tuple(sorted((k, clean(v)) for k, v in node.attrib.items() if k not in skip))
    return (node.tag, attributes, clean(node.text or ""), tuple(fixed), tuple(loose))


def first_difference(a, b, path=""):
    here = f"{path}/{a[0]}[{dict(a[1]).get('name', '')}]"
    if a[:3] != b[:3]:
        return f"{here}: {sorted(set(a[1]) ^ set(b[1]))[:4]} {a[2][:30]!r} {b[2][:30]!r}"
    for x, y in ((a[3], b[3]), (a[4], b[4])):
        if len(x) != len(y):
            return f"{here}: {Counter(k[0] for k in x)} {Counter(k[0] for k in y)}"
        for p, q in zip(x, y):
            if p != q:
                return first_difference(p, q, here)
    return ""


def run(binary, *arguments):
    return subprocess.run([binary, *map(str, arguments)], capture_output=True, text=True, env=ENV, timeout=60)


def try_one(binary, project):
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        whole, modular, back = folder / "whole.mmp", folder / "song.mmp", folder / "back.mmp"
        if run(binary, "upgrade", project, whole).returncode or not whole.exists():
            return project, "LMMS cannot open the original", ""
        for step in (("split", project, modular), ("check", modular), ("join", modular, back)):
            done = run(binary, *step)
            if done.returncode:
                return project, f"{step[0]}: {done.stderr.strip()[:300]}", ""
        again = folder / "again.mmp"
        run(binary, "split", project, again)
        first, second = ({f.relative_to(d): f.read_bytes() for f in d.rglob("*") if f.is_file()} for d in (folder / "song.parts", folder / "again.parts"))
        if first != second:
            return project, "two conversions of the same song differ", ""
        a, b = (flat(ET.fromstring(re.sub(r"<!DOCTYPE[^>]*>", "", p.read_text()))) for p in (whole, back))
        files = list((folder / "song.parts").rglob("*.json"))
        for file in files:
            json.loads(file.read_text())
        raw = sum('"note": "Kept' in f.read_text() for f in files)
        lines = [f.read_text().count("\n") for f in files]
        size = f"{whole.read_text().count(chr(10))} lines -> {len(files)} json, {sum(lines)} lines, longest {max(lines)}" + f", {raw} kept as xml" * bool(raw)
        return project, "" if a == b else first_difference(a, b), size


def main():
    binary, *places = sys.argv[1:]
    projects = [p for place in map(Path, places) for p in ([place] if place.is_file() else sorted([*place.rglob("*.mmp"), *place.rglob("*.mmpz")]))]
    projects = [p for p in projects if b"parts=" not in p.read_bytes()[:400]]
    failed = 0
    with ThreadPoolExecutor(6) as pool:
        for project, error, size in pool.map(lambda p: try_one(binary, p), projects):
            failed += bool(error)
            print(("FAIL " + error if error else "ok   " + size) + f"  | {project.name}")
    print(f"{len(projects) - failed} of {len(projects)}")
    sys.exit(bool(failed))


if __name__ == "__main__":
    main()
