#!/usr/bin/env bash
set -euo pipefail

# Compare DNG metadata using exiftool and write diffs under dng_comparison/.
# Usage:
#   ./compare_dng_metadata.sh
#   DNG_DIR=./dng_comparison NATIVE=raw-native.dng NONE=raw-none.dng BRACKETS=raw-brackets.dng ./compare_dng_metadata.sh

DNG_DIR="${DNG_DIR:-./dng_comparison}"
NATIVE="${NATIVE:-raw-native.dng}"
NONE="${NONE:-raw-none.dng}"
BRACKETS="${BRACKETS:-raw-brackets.dng}"

cd "$DNG_DIR"

exiftool -a -u -G1 "$NATIVE" > metadata-native.txt
exiftool -a -u -G1 "$NONE" > metadata-none.txt
exiftool -a -u -G1 "$BRACKETS" > metadata-brackets.txt

python3 - <<'PY'
from __future__ import annotations
import re
from pathlib import Path

def parse(path: Path):
    data = {}
    for line in path.read_text().splitlines():
        if not line.startswith('['):
            continue
        m = re.match(r"\[([^\]]+)\]\s+([^:]+?)\s*:\s*(.*)$", line)
        if not m:
            continue
        group, tag, value = m.groups()
        key = f"{group}.{tag.strip()}"
        data[key] = value.strip()
    return data

native = parse(Path("metadata-native.txt"))
none = parse(Path("metadata-none.txt"))

missing = sorted(set(native) - set(none))
extra = sorted(set(none) - set(native))
changed = sorted(k for k in set(native) & set(none) if native[k] != none[k])

Path("metadata-native-vs-none-missing.txt").write_text("\n".join(missing) + ("\n" if missing else ""))
Path("metadata-native-vs-none-extra.txt").write_text("\n".join(extra) + ("\n" if extra else ""))
Path("metadata-native-vs-none-diff.txt").write_text(
    "\n".join(f"{k} | native={native[k]} | none={none[k]}" for k in changed) + ("\n" if changed else "")
)

print(f"missing: {len(missing)}")
print(f"extra: {len(extra)}")
print(f"diff: {len(changed)}")
PY
