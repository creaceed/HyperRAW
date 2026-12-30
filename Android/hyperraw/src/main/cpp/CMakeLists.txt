cmake_minimum_required(VERSION 3.22.1)

project(HyperRAW LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(HyperRawDependencies)

set(HYPERRAW_SHARED_SOURCE_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../Sources/HyperRawC"
    CACHE PATH "Shared HyperRawC source directory")
if(NOT EXISTS "${HYPERRAW_SHARED_SOURCE_DIR}/DngEncoder.cpp")
    message(FATAL_ERROR
        "Shared sources missing. Build Android from the full HyperRAW repository containing Sources/HyperRawC.")
endif()

# Compile the shared C API alongside JNI; unused entry points may be stripped
# until Kotlin/JNI wrappers reference them.
add_library(hyperraw_core OBJECT
    "${HYPERRAW_SHARED_SOURCE_DIR}/DngEncoder.cpp"
    "${HYPERRAW_SHARED_SOURCE_DIR}/DngDecoder.cpp"
    "${HYPERRAW_SHARED_SOURCE_DIR}/DngGainMap.cpp"
    "${HYPERRAW_SHARED_SOURCE_DIR}/HRDngEncoderC.cpp"
    "${HYPERRAW_SHARED_SOURCE_DIR}/HRDngDecoderC.cpp"
    "${HYPERRAW_SHARED_SOURCE_DIR}/HRMetadata.cpp"
)
target_include_directories(hyperraw_core PUBLIC
    "${HYPERRAW_SHARED_SOURCE_DIR}"
    "${HYPERRAW_SHARED_SOURCE_DIR}/_public"
)
target_compile_definitions(hyperraw_core PRIVATE qMacOS=0)
target_link_libraries(hyperraw_core PUBLIC DngAndroid::all)
target_compile_options(hyperraw_core PRIVATE
    -fvisibility=hidden -fvisibility-inlines-hidden -Werror=return-type)

add_library(
    hyperraw_jni
    SHARED
    src/hyperraw_jni.cpp
    src/hyperraw_bridge.cpp
)

target_include_directories(
    hyperraw_jni
    PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_options(
    hyperraw_jni
    PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Werror=return-type
    -fvisibility=hidden
    -fvisibility-inlines-hidden
)

target_link_libraries(
    hyperraw_jni
    PRIVATE
    hyperraw_core
    DngAndroid::all
    android
    log
)

target_link_options(
    hyperraw_jni
    PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/hyperraw.map.txt"
    "-Wl,--no-undefined-version"
    "-Wl,--no-undefined"
)
