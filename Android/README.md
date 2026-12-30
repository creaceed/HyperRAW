# HyperRAW for Android

HyperRAW is an Android library with a Kotlin-facing API and a private native
implementation. The build links JXL, the DNG SDK, and the static C++ runtime
into one JNI library per ABI.

## Modules

- `hyperraw`: reusable Android library, consumable as `com.creaceed:hyperraw`
  from a Gradle composite build.
- `sample`: small application that exercises the public Kotlin API.

## Local native dependencies

The native packages are intentionally excluded from Git. Before building,
create the two symlinks described in
[`hyperraw/native-deps/README.md`](hyperraw/native-deps/README.md).
The complete setup and verification workflow is documented in
[`README_MORE.md`](README_MORE.md).

## Shared C++ sources

CMake compiles `../Sources/HyperRawC` directly from the same repository; no
shared-source symlink or copy is needed. Android uses its own dependency packages,
not the Apple binaries. Shared-source changes must pass both Android and SPM builds.

## Kotlin API

`Encoder.encode` provides scoped image registration and file writing. `Decoder`
provides probing, owned preview extraction, and synchronous borrowed-frame callbacks.
Read [KOTLIN_API.md](KOTLIN_API.md) before handling buffers, especially large brackets.

## Build

Open this `Android/` directory in Android Studio, or run here:

```shell
./gradlew :sample:assembleDebug
```

The build requires Android SDK 37, NDK `30.0.16248370`, CMake `4.1.2`, and a
JDK supported by Android Gradle Plugin 9.4.

## Use from another local project

Check out this repository in or beside the consuming project, then add this to
the consumer's `settings.gradle.kts`:

```kotlin
includeBuild("external/hyperraw/Android") {
    dependencySubstitution {
        substitute(module("com.creaceed:hyperraw"))
            .using(project(":hyperraw"))
    }
}
```

The app module can then declare:

```kotlin
dependencies {
    implementation("com.creaceed:hyperraw:local")
}
```

The Kotlin namespace is `com.creaceed.hyperraw`. Consumers migrating from the
earlier `com.creacode` namespace must update imports and dependency/substitution
coordinates. The sample application ID is now `com.creaceed.hyperraw.sample`,
so Android treats it as a separate app from the earlier sample installation.
