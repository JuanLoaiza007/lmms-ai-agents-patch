#!/usr/bin/env python3
"""Validates modular projects against the schema: uv run --with jsonschema tests/schema.py <lmms> <folder>"""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import jsonschema

SCHEMA = json.loads((Path(__file__).parents[1] / "schema/project.schema.json").read_text())
binary, folder = sys.argv[1:]
count, wrong = 0, 0
with tempfile.TemporaryDirectory() as name:
    for index, project in enumerate(sorted(Path(folder).rglob("*.mmp*"))):
        out = Path(name) / f"{index}.mmp"
        subprocess.run([binary, "split", project, out], check=True, capture_output=True, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
        for file in out.with_suffix(".parts").rglob("*.json"):
            kind = "track" if file.parent.name in ("tracks", "drums") else file.stem
            error = next(jsonschema.Draft202012Validator({**SCHEMA, "$ref": f"#/$defs/{kind}"}).iter_errors(json.loads(file.read_text())), None)
            count, wrong = count + 1, wrong + bool(error)
            if error:
                print(project.name, file.name, "/".join(map(str, error.absolute_path)), error.message[:160])
print(f"{count - wrong} of {count}")
sys.exit(bool(wrong))
