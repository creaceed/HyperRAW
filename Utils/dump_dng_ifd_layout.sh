
#!/usr/bin/env bash
set -euo pipefail

# Print the IFD layout and basic image properties for a DNG/HRAW file.
# Usage:
#   Utils/dump_dng_ifd_layout.sh path/to/file.dng
#   Utils/dump_dng_ifd_layout.sh path/to/file.hraw

if [[ $# -ne 1 ]]; then
  echo "Usage: $0 <input.dng|input.hraw>" >&2
  exit 2
fi

INPUT="$1"

if [[ ! -f "$INPUT" ]]; then
  echo "error: file not found: $INPUT" >&2
  exit 1
fi

if ! command -v tiffinfo >/dev/null 2>&1; then
  echo "error: tiffinfo is required but was not found in PATH" >&2
  exit 1
fi

if ! command -v exiftool >/dev/null 2>&1; then
  echo "error: exiftool is required but was not found in PATH" >&2
  exit 1
fi

echo "File: $INPUT"
echo
echo "TIFF / IFD layout:"
tiffinfo "$INPUT" 2>&1 | awk '
  /^=== TIFF directory/ ||
  /^--- SubIFD/ ||
  /^--- EXIF directory/ ||
  /^--- GPS directory/ ||
  /^  Subfile Type:/ ||
  /^  Image Width:/ ||
  /^  Tile Width:/ ||
  /^  Bits\/Sample:/ ||
  /^  Compression Scheme:/ ||
  /^  Photometric Interpretation:/ ||
  /^  Orientation:/ ||
  /^  Samples\/Pixel:/ ||
  /^  Rows\/Strip:/ ||
  /^  Planar Configuration:/ ||
  /^  SubIFD Offsets:/ ||
  /^  EXIFIFDOffset:/ ||
  /^  GPSIFDOffset:/ ||
  /^  DNGVersion:/ ||
  /^  DNGBackwardVersion:/ ||
  /^  UniqueCameraModel:/ ||
  /^  EP CFARepeatPatternDim:/ ||
  /^  EP CFAPattern:/ ||
  /^  CFAPlaneColor:/ ||
  /^  BlackLevel:/ ||
  /^  WhiteLevel:/ ||
  /^  DefaultCropOrigin:/ ||
  /^  DefaultCropSize:/ ||
  /^  ActiveArea:/ ||
  /^  Tag 65000:/ ||
  /^  Tag 65001:/ ||
  /^  Tag 65002:/ ||
  /^  Tag 65003:/ {
    print
  }
'

echo
echo "ExifTool grouped image summary:"
exiftool -a -u -G1 -s \
  -SubfileType \
  -ImageWidth \
  -ImageHeight \
  -BitsPerSample \
  -Compression \
  -PhotometricInterpretation \
  -Orientation \
  -SamplesPerPixel \
  -RowsPerStrip \
  -TileWidth \
  -TileLength \
  -PreviewImageStart \
  -PreviewImageLength \
  -CFARepeatPatternDim \
  -CFAPattern2 \
  -BlackLevel \
  -WhiteLevel \
  -DefaultCropOrigin \
  -DefaultCropSize \
  -ActiveArea \
  -BaselineExposure \
  -NoiseProfile \
  -DNGVersion \
  -DNGBackwardVersion \
  -UniqueCameraModel \
  -DNGPrivateData \
  -65000 \
  -65001 \
  -65002 \
  -65003 \
  "$INPUT"
