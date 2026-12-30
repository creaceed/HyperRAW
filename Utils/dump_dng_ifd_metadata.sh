#!/usr/bin/env bash
set -euo pipefail

# Dump metadata for all IFDs (main + SubIFDs) into a text file.
# Usage:
#   ./dump_dng_ifd_metadata.sh path/to/file.dng [output.txt]
# Optional:
#   DNG_DIR=./dng_comparison ./dump_dng_ifd_metadata.sh raw-none.dng

if [[ $# -lt 1 ]]; then
  echo "Usage: $0 <input.dng> [output.txt]" >&2
  exit 2
fi

INPUT="$1"
OUT="${2:-}"

if [[ -n "${DNG_DIR:-}" ]]; then
  INPUT="$DNG_DIR/$INPUT"
  if [[ -z "$OUT" ]]; then
    OUT="$DNG_DIR/$(basename "${INPUT%.*}")-ifd.txt"
  fi
else
  if [[ -z "$OUT" ]]; then
    OUT="$(dirname "$INPUT")/$(basename "${INPUT%.*}")-ifd.txt"
  fi
fi

exiftool -a -u -G1 -n -struct -ee "$INPUT" > "$OUT"
echo "Wrote $OUT"
