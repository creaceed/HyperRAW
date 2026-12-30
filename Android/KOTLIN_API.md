# Kotlin API and memory ownership

The Android wrapper follows the Swift wrapper's synchronous, scoped model.
It does not stream encoding, change codec behavior, or reduce the core's SDK
pixel copies. Large bracket sets retain every input until encoding completes.

## Encoding

```kotlin
val pixels = ByteBuffer.allocateDirect(width * height * 2)
    .order(ByteOrder.nativeOrder())
// Fill pixels, then flip it before registering.
val image = RawImage(pixels, width, height, rowStrideSamples = width)

Encoder.encode(File(outputPath), options = EncoderOptions()) {
    setPrimaryImage(image)
}
```

`Encoder` can only be used inside its `encode` block, on the thread that created
it. Registration stores native pixel pointers. The wrapper captures a slice of
the buffer's remaining region and keeps both Kotlin references and JNI global
references until the write finishes. Changing the original buffer's position
after registration does not change that captured region.

Do not change the pixels, return their allocation to a pool, close a backing
resource, or recycle an external image until `encode` returns or throws. A strong
reference cannot prevent an external owner from freeing its allocation. The
library never frees caller-owned pixels or closes caller-owned resources.

Native encoder destruction happens before backing-buffer references are released.
The `finally` cleanup covers configuration errors, native write errors, and success.
Even an escaped Encoder no longer retains image buffers and rejects further calls.
Dropping references makes Java-allocated direct buffers eligible for reclamation;
it does not promise immediate physical memory release. Pool reuse remains the
caller's responsibility.

For brackets:

```kotlin
Encoder.encode(file, ContainerType.BRACKET, containerVersion = 1,
    captureVariation = CaptureVariation.EXPOSURE) {
    frames.forEach { addBracketImage(it) }
}
```

Every bracket must match the first frame's geometry, sample shift and CFA.
Fusion containers require a primary RAW plus exactly one CFA accumulation image.
Developed containers require a primary RAW plus developed RGB images.

RAW input is UInt16. Processed input supports UInt8, UInt16 and Float32.
Multi-byte samples must use native byte order. `rowStrideSamples` is in samples,
not bytes. RGB encoder input is **planar**: R plane, then G plane, then B plane,
each with `rowStrideSamples * height` samples. RGBA rendered previews are instead
interleaved and use `rowStrideBytes`. `bitmap.toRenderedPreview()` makes an explicit
RGBA copy, so the original Bitmap need not survive registration of that copy.

## Probing and decoding

```kotlin
val info = Decoder.probe(file,
    ProbeOptions.INCLUDE_FRAMES or ProbeOptions.INCLUDE_METADATA)

Decoder.decode(file) { event ->
    when (event) {
        is DecodeEvent.Bracket -> consumeNow(event.image)
        is DecodeEvent.Primary -> savedImage = event.image.copyPixels()
        else -> Unit
    }
}
```

Decode pixels are read-only direct views of native memory and are valid **only
during their callback**. Keeping the image, ByteBuffer, duplicate, or slice does
not keep native memory alive. Never queue borrowed frames, capture them in an
asynchronous job, or access them after the callback. JVM objects cannot revoke
an already-exposed ByteBuffer when its native storage is released.

`copyPixels()` explicitly allocates and copies into caller-owned direct storage.
Only use it when the output must survive its callback. The callback exception is
propagated unchanged after native cleanup. Callbacks run synchronously on the
calling thread; there is no background queue or automatic coroutine cancellation.

Decoded RGB is **interleaved**, unlike planar RGB encoder input. `ProcessedImage`
records this via `packing`; the encoder rejects interleaved RGB rather than silently
misinterpreting it. Convert to planar storage explicitly before re-encoding RGB.
Single-plane RAW/gray/CFA does not have that distinction.

Probe results and metadata are copied into Kotlin-owned objects and may be retained.
With `INCLUDE_FRAMES`, each `FrameProbeInfo.encodedByteCount` reports the sum of
stored TIFF strip/tile byte counts without decoding pixels. This is encoded
image payload size, not decoded memory usage or a complete frame's share of file
size: headers, metadata, alignment padding and other frames are excluded. Zero
means unavailable. The field is also exposed in the shared C and Swift APIs;
rebuild all C API consumers together because the C frame struct layout changed.

`Decoder.copyPreviewImage` copies preview pixels into owned storage;
`preview.toBitmap()` makes an additional Bitmap copy. The current core reports a
missing preview as a native error. Its behavior is preserved.

Encoded input accepts direct ByteBuffers (the remaining region is used).
File overloads map the file read-only, like Swift's mapped-data input, rather than
copying the complete DNG into a byte array. The channel closes on return; mapping
reclamation remains JVM-managed. ByteBuffer/file inputs are limited to 2 GiB - 1.
Do not modify input files or buffers while an operation is running.

## Metadata and auxiliary information

Metadata uses `MetadataValue.Number`, `Text`, `Data`, `Array`, and `Dictionary`,
matching the C model. Numbers use Double, as in the core. NUL characters are
rejected in C strings; other strings and file paths use standard UTF-8, including
supplementary Unicode characters. Excessive/cyclic nesting is rejected.

`setAuxiliaryInfoData`/`ProbeInfo.auxiliaryInfoData` expose opaque bytes. Swift stores
this payload as a binary property list. Use that format for interoperable payloads;
no Kotlin plist serializer, interpreted dictionary, or capturedPhotoCount validation
has been added. The core copies auxiliary bytes immediately.

## Verification

Build the sample with `./gradlew :sample:assembleDebug`. Its **Run library smoke
tests** button runs synthetic RAW/bracket/processed/preview round trips off the UI
thread, with invalid-input and exception-cleanup checks.

For a connected Android device, the same checks can run independently of Gradle:

```shell
bash tools/device-smoke.sh
```

The script uses the local SDK, NDK, Android Studio JDK/Kotlin compiler and CheckJNI.
Set `JAVA_HOME`, `ANDROID_HOME`, or `KOTLINC` if installed elsewhere. It uploads only
temporary test artifacts, cleans those uploads afterward, and retains local build
artifacts at the printed temporary path. This is not an APK/Gradle packaging test.

Any future edits to shared sources still require SPM build verification.
