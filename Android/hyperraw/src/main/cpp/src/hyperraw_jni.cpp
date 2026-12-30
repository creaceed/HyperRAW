#include <jni.h>

#include <cstdio>

#include "dng_flags.h"
#include "dng_host.h"
#include "jxl/decode.h"

bool RegisterHyperRawBridge(JNIEnv* env, jclass bindings);

namespace {

jstring NativeVersion(JNIEnv* env, jobject /* receiver */) {
    try {
        dng_host host;

        char version[160] = {};
        std::snprintf(
            version,
            sizeof(version),
            "HyperRAW 0.1.0; JXL %u; DNG SDK %s (save version 0x%08x)",
            JxlDecoderVersion(),
            kDNGSDK_VersionString,
            host.SaveDNGVersion());

        return env->NewStringUTF(version);
    } catch (...) {
        jclass error = env->FindClass("com/creaceed/hyperraw/HyperRawException");
        if (error) env->ThrowNew(error, "Unable to read native version");
        return nullptr;
    }
}

const JNINativeMethod kMethods[] = {
    {
        const_cast<char*>("nativeVersion"),
        const_cast<char*>("()Ljava/lang/String;"),
        reinterpret_cast<void*>(NativeVersion),
    },
};

}  // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* /* reserved */) {
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        return JNI_ERR;
    }

    jclass bindings = env->FindClass(
        "com/creaceed/hyperraw/internal/NativeBindings");
    if (bindings == nullptr) {
        return JNI_ERR;
    }

    const jint method_count =
        static_cast<jint>(sizeof(kMethods) / sizeof(kMethods[0]));
    if (env->RegisterNatives(bindings, kMethods, method_count) != JNI_OK) {
        return JNI_ERR;
    }

    if (!RegisterHyperRawBridge(env, bindings)) {
        return JNI_ERR;
    }

    return JNI_VERSION_1_6;
}
