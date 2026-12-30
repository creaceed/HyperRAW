set(
    HYPERRAW_NATIVE_DEPS_DIR
    "${CMAKE_CURRENT_LIST_DIR}/../../../../native-deps"
    CACHE PATH
    "Directory containing the local JXL and DNG SDK package symlinks"
)

set(JXL_ANDROID_ROOT "${HYPERRAW_NATIVE_DEPS_DIR}/jxl")
set(DNG_SDK_ANDROID_ROOT "${HYPERRAW_NATIVE_DEPS_DIR}/dng-sdk")

if(NOT EXISTS "${JXL_ANDROID_ROOT}/cmake/JxlAndroidConfig.cmake")
    message(FATAL_ERROR
        "JXL package not found. Create hyperraw/native-deps/jxl as a symlink "
        "to the rebuilt JXL Android output package.")
endif()

include("${JXL_ANDROID_ROOT}/cmake/JxlAndroidConfig.cmake")

if(NOT TARGET JxlAndroid::all)
    message(FATAL_ERROR
        "The JXL package does not provide JxlAndroid::all.")
endif()

if(NOT EXISTS "${DNG_SDK_ANDROID_ROOT}/cmake/DngAndroidConfig.cmake")
    message(FATAL_ERROR
        "DNG SDK package not found. Create hyperraw/native-deps/dng-sdk as "
        "a symlink to the rebuilt DNG SDK Android output package.")
endif()

include("${DNG_SDK_ANDROID_ROOT}/cmake/DngAndroidConfig.cmake")

if(NOT TARGET DngAndroid::all)
    message(FATAL_ERROR
        "The DNG SDK package does not provide DngAndroid::all.")
endif()
