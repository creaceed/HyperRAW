# HyperRAW

`HyperRAW` is a DNG encoder/decoder library built around Adobe `dng_sdk` 1.7.1, with a cross-platform C++ core and C / Swift / Kotlin facing APIs layered on top of it.

Its main goal is not just producing plain single-image DNG files, but also defining a structured container format on top of valid DNG so additional RAW-related content can be stored while keeping the reference RAW image readable by DNG-aware software.

## Platform projects

The Swift package remains at this repository's root (`Package.swift`). Open the
root in Xcode, or build with `swift build`. Shared C++ and C API sources live in
`Sources/HyperRawC`; the Swift API lives in `Sources/HyperRaw`.

The Android library and sample form a separate Gradle build in `Android/`.
Open **Android/** in Android Studio, or run `./gradlew :sample:assembleDebug`
from that directory. Android CMake compiles the same shared sources directly.
See [Android setup](Android/README.md), [native setup and verification](Android/README_MORE.md),
and [Kotlin ownership/API notes](Android/KOTLIN_API.md).

Apple and Android use separate local precompiled dependency packages. Shared
source changes should be checked with both platform builds. Keep the complete
repository checkout when consuming Android via `includeBuild("path/to/HyperRAW/Android")`.

## Apple Binary Dependency Setup

This package expects the third-party `xcframework` binaries to be installed locally as symlinks under `Vendor/` before building.

Expected symlinks:

- `Vendor/libdng.xcframework`
- `Vendor/libjxl.xcframework`

Current versions used by this repo:

- `libdng`: Adobe `dng_sdk` `1.7.1`
- `libjxl`: `jxl 0.11.1`

Example setup:

```sh
ln -s /path/to/libdng.xcframework Vendor/libdng.xcframework
ln -s /path/to/libjxl.xcframework Vendor/libjxl.xcframework
```

The symlink targets are intentionally not committed, so each user must provide compatible local builds of these binaries.

## What It Offers

### Encoding

The encoder can write:

- a standard single mosaiced RAW DNG
- a bracket container:
  - one primary RAW image for standard DNG readers
  - additional bracketed RAW frames as SubIFDs
- a fusion container:
  - primary RAW
  - exactly one accumulation processed image
- a developed container:
  - primary RAW
  - processed / developed image(s)

Supported features include:

- mosaiced RAW input
- quad-bayer support
- optional rendered preview embedding
- RAW compression:
  - uncompressed
  - legacy lossless JPEG
  - deflate
  - JPEG XL lossless
- processed-image embedding with explicit sample type and layout
- auxiliary application metadata through `DNGPrivateData`

### Decoding

The decoder can:

- probe a DNG without decoding image payloads
- extract preview only
- decode full image content
- decode by streaming events / callbacks rather than forcing all frames into memory at once
- decode both standard single-image files and HyperRAW extended containers

It can expose:

- global container information
- per-frame probe information
- optional per-frame metadata during probe

## File Model

### Standard Compatibility

The reference RAW image remains a normal DNG RAW image. When a rendered preview is provided, the preview is written as the top-level IFD and the reference RAW is written as the first SubIFD. When no preview is provided, the reference RAW is written as the top-level IFD.

This preview-first layout is intentional. Some common DNG viewers treat the first RAW-looking SubIFD as the main developable RAW image after initially showing the preview. In the earlier HyperRAW layout, the reference RAW lived in `IFD0` and the first RAW SubIFD could be a later bracket frame, causing those viewers to develop the wrong frame.

That means:

- standard viewers can display the preview quickly when one is available
- viewers that expect the first RAW SubIFD to be the main RAW image are more likely to select the reference frame
- HyperRAW-aware code can additionally access bracket / processed / auxiliary content

### Custom Container Semantics

Container semantics are carried by custom HyperRaw/Ceed tags and `DNGPrivateData`, not inferred only from TIFF structure.

Examples:

- `none`
- `bracket`
- `fusion`
- `developed`

This lets the decoder distinguish:

- a normal DNG with extra IFDs
- a HyperRAW container with explicit higher-level meaning

## Main API Surfaces

### C++ Core

The C++ layer is the actual implementation layer and is intended to remain usable independently of Apple-specific wrappers.

### C API

The C API is the canonical low-level interop surface for non-C++ consumers and future non-Apple bindings.

### Swift API

The Swift API is higher-level and more ergonomic:

- borrowed buffer-based encoding
- event-based synchronous decoding
- probe and preview convenience methods
- canonical imported enum / option-set types from the C layer

## Data Model Choices

### RAW Image Input

Primary and bracket RAW images currently assume:

- mosaiced sensor data
- `UInt16` samples in the public API
- explicit CFA pattern
- optional `sampleBitShift`

`sampleBitShift` means:

- the provided buffer is already shifted relative to sensor-native encoding
- the encoder reverses that shift while writing
- this is intended for cases like OS-provided 14-bit buffers backed by 12-bit sensor data

### Processed Images

Processed images are distinct from RAW images and express:

- sample type
- pixel layout:
  - gray
  - RGB
  - CFA
- semantic image type / subtype

This is intended for intermediate outputs such as:

- accumulation buffers
- developed images
- future vendor-defined processing outputs

## Metadata Handling

### Metadata Scopes

Metadata is handled as nested dictionaries by scope:

- `{TIFF}`
- `{Exif}`
- `{GPS}`
- `{DNG}`

This matches how Apple capture APIs commonly expose metadata.

### Round-Trippable Metadata

The intended round-trippable TIFF / Exif / GPS surface is centralized in `DngMetadataSchema.h` and is used by both encoder and decoder.

Practical consequences:

- the decoder no longer exposes only a tiny hand-picked subset
- fields like `Orientation` now come back consistently
- TIFF / Exif / GPS support is less likely to drift over time

### Numeric Subtleties

Internally, metadata numbers still travel through a generic numeric representation in the metadata bridge. On the Swift side, the decoder now re-bridges integral values as integer `NSNumber`s when possible.

This matters for keys like:

- `Orientation`
- `ResolutionUnit`
- `WhiteBalance`

Without that, everything would arrive as `Double`-backed `NSNumber`s, which is a poor fit for integer metadata.

### DNG Metadata Subtleties

Some DNG keys may normalize on decode rather than preserving the exact input shape.

Examples:

- `BlackLevel` may come back as an array even if input was scalar
- `WhiteLevel` may be scalar or array depending on stored representation

That is normal and comes from DNG semantics rather than necessarily indicating data loss.

### DNG Gain Map

The Apple/iPhone gain map is round-tripped through the standard DNG `GainMap`
opcode (opcode ID 9) in `OpcodeList2` or `OpcodeList3`. Apple DNG files place it
in `OpcodeList3`; capture metadata may expose the decoded dictionary directly.

The encoder accepts either `"{DNG}".GainMap` (one map) or
`"{DNG}".GainMaps` (an array). If both are present, `GainMaps` is authoritative.
The decoder emits `GainMap` for the first map and also `GainMaps` when a file
contains more than one.

```text
GainMap = {
    gainData: Data,       // little-endian Float32, V*H*mapPlanes values
    mapsPointsH: Int,
    mapsPointsV: Int,
    mapPlanes: Int,
    left: Number,
    top: Number,
    right: Number,
    bottom: Number,
    mapsSpacingH: Number,
    mapsSpacingV: Number,
    mapOriginH: Number,
    mapOriginV: Number,
    plane: Int,
    planes: Int,          // defaults to 3 for capture metadata
    rowPitch: Int,
    colPitch: Int,
    opcodeFlags: Int,
    opcodeList: Int       // 2 or 3, defaults to 3
}
```

Gain values are interleaved per grid point as `V, H, plane`. Region coordinates
are in the RAW image coordinate space, and spacing/origin are normalized to the
image being modified, as defined by the DNG specification.

When re-encoding metadata that contains both a decoded `GainMap` and a raw
`OpcodeList2`/`OpcodeList3`, the structured gain map is authoritative. The
encoder replaces the GainMap opcode in place while preserving all other opcodes.

## Probe API

The probe API is designed to be fast and avoid image decoding.

It can expose:

- reference RAW image dimensions
- sample type
- CFA pattern
- preview presence
- container type / version
- capture variation
- auxiliary info
- optional per-frame probe descriptors
- optional per-frame metadata

### Orientation at Probe Level

`ProbeInfo.orientation` is exposed directly from the main/top-level IFD.

Behavior:

- it defaults to `1` (`up`) if the tag is missing or invalid
- it is meant as a rendering convenience
- exact tag presence can still be checked through `{TIFF}.Orientation` in decoded metadata

This is intentionally different from metadata fidelity:

- `ProbeInfo.orientation` is always usable
- metadata remains the authoritative source if a caller cares whether the tag truly existed

### Frame Probe Behavior

Per-frame probe information is optional. Probe options allow:

- global-only probe for maximum speed
- frame descriptors without metadata
- frame descriptors with metadata

Per-frame metadata is parsed from each frame’s own IFD / Exif / GPS / DNG tags. `ProbeInfo.orientation` itself always refers to the main/top-level IFD only.

## Preview / Thumbnail Behavior

The library can embed a rendered preview.

Recommended orientation convention:

- keep preview pixels in stored raster order
- carry display orientation through metadata
- let viewers apply orientation

If preview pixels are pre-rotated, preview orientation should then be normalized to `1`, otherwise viewers may rotate twice.

For consistency, it is best to keep RAW and preview under the same metadata-driven orientation model.

## Compression Notes

### RAW Compression

RAW compression options exist at encoder-option level and apply coherently to RAW-bearing frames.

Supported paths include:

- uncompressed
- legacy lossless JPEG
- deflate
- JXL lossless

### JXL

JXL support depends on how the DNG SDK itself was built and linked.

Important practical point:

- library API support is not enough unless the linked DNG SDK was built with the required JXL pieces

That was a real source of earlier failures during integration.

## Extended Container Semantics

### Bracket Containers

Bracket containers are intended for multi-shot RAW capture workflows such as:

- HDR bracketing
- burst fusion
- denoise
- multi-frame computational RAW processing

Behavior:

- bracket frames are ordered as provided
- the first bracket is the reference RAW frame
- if a preview is provided, all bracket RAW frames are stored as SubIFDs starting with the reference frame
- if no preview is provided, the first bracket is stored as the top-level RAW IFD and additional bracket frames are stored as SubIFDs

### Capture Variation

The container can describe global capture variation classes, such as:

- time
- exposure
- focus
- white balance
- viewpoint
- composition

This is intentionally global metadata describing what varies across frames, without replacing per-frame Exif/DNG metadata.

## Auxiliary Info

The library supports application-defined auxiliary info stored through `DNGPrivateData`.

This is separate from TIFF / Exif / GPS / DNG metadata.

Intended use:

- lightweight structured app/vendor metadata
- probe-visible information
- additional container-level semantics

One public key currently discussed is:

- `capturedPhotoCount`

The API uses scoped string keys so vendors can define their own keys without requiring library changes.

## Main Subtleties Users Should Know

### 1. Standard Viewer Compatibility Depends on Preview Availability

When a preview is provided, the top-level IFD is a rendered preview and RAW images are stored as SubIFDs. Without a preview, the top-level IFD is the reference RAW image.

The reason for this conditional layout is viewer compatibility: preview-first DNG readers may ignore `IFD0` as the developable RAW candidate once a preview exists, and instead choose the first full-resolution RAW SubIFD.

### 2. Probe Info Is a Convenience Layer, Not Full Metadata Fidelity

`ProbeInfo.orientation` always gives a usable answer, but metadata dictionaries remain the place for exact tag presence and shape.

### 3. Metadata Round-Trip Is Scoped

TIFF / Exif / GPS are now much more symmetric. DNG is richer but still contains more special-case logic.

### 4. RAW Sample Shifting Is Explicit

If a platform gives widened sample buffers, `sampleBitShift` should be used correctly rather than silently writing widened values as if they were sensor-native.

### 5. JXL Support Is Partly a Build-System Concern

The API can expose JXL modes, but the linked DNG SDK must also be built with the needed JXL support.

### 6. Orientation Should Remain Metadata-Driven

Do not mix pre-rotated pixels with non-identity orientation unless you want inconsistent viewer behavior.

## In Short

This library is best understood as:

- a valid DNG encoder/decoder
- plus a structured computational-RAW container format
- with strong support for multi-frame RAW workflows
- while preserving standard-reader compatibility for the primary image
