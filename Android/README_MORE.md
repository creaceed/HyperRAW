# HyperRAW Android native setup

This project exposes a Kotlin API while keeping JXL, the DNG SDK, and the C++
runtime inside a single JNI implementation library: `libhyperraw_jni.so`.

## 1. Native dependency contract

Build both JXL 0.11.1 and DNG SDK 1.7.1 with:

- Android NDK `30.0.16248370`
- Minimum Android API 23
- `c++_static`
- Release, position-independent static archives
- ABIs: `arm64-v8a`, `armeabi-v7a`, and `x86_64`
- No dependency `.so` files and no packaged `libc++_shared.so`

The DNG package must keep JXL as a peer dependency rather than embedding a
second JXL implementation.

## 2. Install packages and create symlinks

The packages may be built and installed anywhere. HyperRAW accesses them
through stable, ignored symlinks:

```text
hyperraw/native-deps/
├── jxl     -> /absolute/path/to/installed/jxl/output
└── dng-sdk -> /absolute/path/to/installed/dng-sdk/output
```

From the `Android/` directory (all Android commands below run here):

```shell
ln -s /absolute/path/to/installed/jxl/output \
  hyperraw/native-deps/jxl

ln -s /absolute/path/to/installed/dng-sdk/output \
  hyperraw/native-deps/dng-sdk
```

Expected JXL layout:

```text
jxl/
├── cmake/JxlAndroidConfig.cmake
├── include/
└── lib/<abi>/libjxl*.a
```

Expected DNG layout:

```text
dng-sdk/
├── cmake/DngAndroidConfig.cmake
├── include/
└── lib/<abi>/
    ├── libdng.a
    ├── libdng_jpeg.a
    └── libdng_z.a
```

The package CMake files are relocatable: they derive their roots from
`CMAKE_CURRENT_LIST_DIR`. Absolute build paths recorded in package manifests
are informational and are not used during linking. If an installed package is
moved, update its symlink and refresh the linked C++ project in Android Studio.

## 3. Build the sample application

The common C API is in `../Sources/HyperRawC` in the same repository.
There is no shared-core symlink to set up.
Android CMake compiles all five C++ source files directly against the Android
dependency packages. It sets `qMacOS=0` and uses the DNG package's feature flags
(the current Android package disables XMP). JXL validation uses direct calls on
Android because the statically linked JXL symbols are hidden. Apple retains its
existing runtime check and enum-import macros.

After any shared-source edit, verify both Android and SPM:

```shell
swift build --package-path ..
```

Shared C++, Swift and Kotlin changes are now reviewed together in this repository.
The Kotlin encoder/decoder APIs wrap the existing C API without changing its
behavior. See [KOTLIN_API.md](KOTLIN_API.md) for usage and ownership contracts.

Open the `Android/` directory in Android Studio, or run here:

```shell
JAVA_HOME="/Applications/Android Studio.app/Contents/jbr/Contents/Home" \
ANDROID_HOME="/Users/raf/Library/Android/sdk" \
./gradlew :sample:assembleDebug
```

The resulting APK is:

```text
sample/build/outputs/apk/debug/sample-debug.apk
```

Run the sample on a device or emulator. Its main screen calls
`HyperRaw.nativeVersion()`, which crosses JNI, constructs a DNG host, and calls
the JXL version API. This provides a small runtime smoke test of both SDKs.
The **Run library smoke tests** button additionally exercises encoding, probing,
borrowed-frame decoding, owned previews, and failure cleanup on a worker thread.

Use **Open HyperRAW file** to select a document from Android's system picker
(including Downloads or a cloud provider). No broad storage permission is needed.
The sample displays container/capture information, actual picture counts and
frame types, available photographic metadata, and an embedded preview with its
orientation applied. Every frame (RAW, processed, and preview) shows its stored (encoded) strip/tile
payload size in decimal MB (1 MB = 1,000,000 bytes), plus exact bytes. This
excludes metadata and file overhead and does not estimate decoded RAM usage.
Missing metadata is shown as unavailable; it does not
render a preview from RAW pixels when none is embedded.

Inspection runs off the UI thread. It streams the selected document to a unique
cache file and deletes that copy after inspection, including failure or
cancellation. RAW frames are not decoded. Files are limited to 2 GiB minus one
byte by the current Kotlin decoder; previews over four megapixels are skipped
to reduce memory use (this does not bound native codec workspace). Replacing
the selection drops the previous displayed preview and ignores stale results.

For dependency-free checks on a connected device, run:

```shell
bash tools/device-smoke.sh
```

This builds the native library for the device ABI and verifies the Kotlin API,
URI loading, bounded copying, bracket counts, all eight preview orientations,
preview/no-preview handling, and cache cleanup. No shared-core behavior changes
are needed for the inspector.

## 4. Verify native packaging

The APK must contain exactly one HyperRAW native library for each ABI:

```text
lib/arm64-v8a/libhyperraw_jni.so
lib/armeabi-v7a/libhyperraw_jni.so
lib/x86_64/libhyperraw_jni.so
```

It must not contain `libc++_shared.so` or separate JXL/DNG shared libraries.
`libhyperraw_jni.so` should dynamically require only Android system libraries,
and its only defined public symbol should be `JNI_OnLoad`.

Useful inspection commands:

```shell
unzip -l sample/build/outputs/apk/debug/sample-debug.apk | grep 'lib/'

llvm-readelf -d libhyperraw_jni.so
llvm-nm -D --defined-only libhyperraw_jni.so
```

The expected exported-symbol result is equivalent to:

```text
JNI_OnLoad@@HYPERRAW
```

## 5. Use HyperRAW from another local app

Check out HyperRAW in or beside the consuming application, for example as a
Git submodule under `external/hyperraw`. Add this to the consumer's
`settings.gradle.kts`:

```kotlin
includeBuild("external/hyperraw/Android") {
    dependencySubstitution {
        substitute(module("com.creaceed:hyperraw"))
            .using(project(":hyperraw"))
    }
}
```

Then add the dependency to the consuming app module:

```kotlin
dependencies {
    implementation("com.creaceed:hyperraw:local")
}
```

The consuming app uses only the public Kotlin API. It does not need CMake,
native headers, or knowledge of the JXL and DNG packages.

## 6. Native boundary rules

- Keep raw JNI declarations internal to the library.
- Register native methods from `JNI_OnLoad`; do not expose C++ symbols.
- Catch C++ exceptions before returning through JNI.
- Do not pass STL objects or C++ ownership across the JNI boundary.
- Allocate and release native objects within HyperRAW.
- Preserve `hyperraw.map.txt`, which hides all symbols except `JNI_OnLoad`.
- Keep `consumer-rules.pro`, which prevents R8 from renaming registered JNI
  bindings.
