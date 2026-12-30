#!/usr/bin/env bash
# Build and run the same synthetic fixtures as the sample, without Gradle caches.
set -euo pipefail
task_root="$(cd "$(dirname "$0")/.." && pwd)"
task_sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
if [[ -z "$task_sdk" ]]; then
    task_sdk="$(sed -n 's/^sdk.dir=//p' "$task_root/local.properties")"
fi
task_java="${JAVA_HOME:-/Applications/Android Studio.app/Contents/jbr/Contents/Home}/bin/java"
task_kotlin="${KOTLINC:-/Applications/Android Studio.app/Contents/plugins/Kotlin/kotlinc/bin/kotlinc}"
task_ndk="$task_sdk/ndk/30.0.16248370"
task_cmake="$task_sdk/cmake/4.1.2/bin/cmake"
task_adb="$task_sdk/platform-tools/adb"
task_platform="$task_sdk/platforms/android-37.0/android.jar"
if [[ ! -f "$task_platform" ]]; then task_platform="$task_sdk/platforms/android-37/android.jar"; fi
task_work="$(mktemp -d /tmp/hyperraw-device-smoke.XXXXXX)"
task_abi="$("$task_adb" shell getprop ro.product.cpu.abi | tr -d '\r')"
case "$task_abi" in arm64-v8a|armeabi-v7a|x86_64) ;; *) echo "Unsupported device ABI: $task_abi" >&2; exit 1 ;; esac
task_device="/data/local/tmp/$(basename "$task_work")"
echo "Build artifacts: $task_work"
"$task_cmake" -S "$task_root/hyperraw/src/main/cpp" -B "$task_work/native" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$task_ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$task_abi" -DANDROID_PLATFORM=android-23 -DANDROID_STL=c++_static \
    -DCMAKE_BUILD_TYPE=Release
"$task_cmake" --build "$task_work/native" -j4
task_jdk="${task_java%/bin/java}"
JAVA_HOME="$task_jdk" "$task_kotlin" "$task_root/hyperraw/src/main/kotlin" \
    "$task_root/sample/src/main/kotlin/com/creaceed/hyperraw/sample/LibrarySmokeTest.kt" \
    "$task_root/sample/src/main/kotlin/com/creaceed/hyperraw/sample/FileInspector.kt" \
    "$task_root/sample/src/main/kotlin/com/creaceed/hyperraw/sample/InspectionFormatter.kt" \
    "$task_root/sample/src/main/kotlin/com/creaceed/hyperraw/sample/InspectorSmokeTest.kt" \
    -no-jdk -classpath "$task_platform" -jvm-target 17 -include-runtime -d "$task_work/smoke.jar"
"$task_java" -cp "$task_sdk/build-tools/37.0.0/lib/d8.jar" com.android.tools.r8.D8 \
    --min-api 23 --lib "$task_platform" --output "$task_work/dex.jar" "$task_work/smoke.jar"
"$task_adb" shell mkdir -p "$task_device"
# Only remove this run's uploaded artifacts; never recursively remove device directories.
cleanup() {
    "$task_adb" shell rm -f "$task_device/smoke.jar" "$task_device/libhyperraw_jni.so"
    "$task_adb" shell rmdir "$task_device/fixtures/inspector-smoke" "$task_device/fixtures" "$task_device" 2>/dev/null || true
}
trap cleanup EXIT
"$task_adb" push "$task_work/dex.jar" "$task_device/smoke.jar"
"$task_adb" push "$task_work/native/libhyperraw_jni.so" "$task_device/libhyperraw_jni.so"
"$task_adb" shell "CLASSPATH=$task_device/smoke.jar app_process -Xcheck:jni -Xmx256m -Djava.library.path=$task_device /system/bin com.creaceed.hyperraw.sample.LibrarySmokeTest $task_device/fixtures"
"$task_adb" shell "CLASSPATH=$task_device/smoke.jar app_process -Xcheck:jni -Xmx256m -Djava.library.path=$task_device /system/bin com.creaceed.hyperraw.sample.InspectorSmokeTest $task_device/fixtures"
