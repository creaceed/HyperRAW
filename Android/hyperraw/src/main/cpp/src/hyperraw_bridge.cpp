#include <jni.h>
#include <algorithm>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include "HRDngEncoderC.h"
#include "HRDngDecoderC.h"

namespace {
struct PendingJavaException {};
void check(JNIEnv* env) { if (env->ExceptionCheck()) throw PendingJavaException{}; }
template<class T> T nonnull(JNIEnv* env, T value) {
    check(env);
    if (!value) throw std::bad_alloc();
    return value;
}
struct LocalFrame {
    JNIEnv* env;
    bool active = true;
    explicit LocalFrame(JNIEnv* e) : env(e) { if (env->PushLocalFrame(32) < 0) throw PendingJavaException{}; }
    ~LocalFrame() { if (active) env->PopLocalFrame(nullptr); }
    jobject result(jobject value) { active = false; return env->PopLocalFrame(value); }
};
jclass cls(JNIEnv* e, const char* name) { return nonnull(e, e->FindClass(name)); }
jmethodID method(JNIEnv* e, jclass c, const char* name, const char* sig) {
    return nonnull(e, e->GetMethodID(c, name, sig));
}

// JNI's modified UTF-8 is not file/API UTF-8. Convert through java.lang.String's UTF-8 codec.
std::string text(JNIEnv* e, jstring value) {
    if (!value) throw std::invalid_argument("Null string");
    LocalFrame frame(e);
    auto string = cls(e, "java/lang/String");
    auto encoding = nonnull(e, e->NewStringUTF("UTF-8"));
    auto bytes = static_cast<jbyteArray>(nonnull(e, e->CallObjectMethod(value,
        method(e, string, "getBytes", "(Ljava/lang/String;)[B"), encoding)));
    auto count = e->GetArrayLength(bytes);
    std::string result(static_cast<size_t>(count), '\0');
    if (count) e->GetByteArrayRegion(bytes, 0, count, reinterpret_cast<jbyte*>(result.data()));
    check(e);
    if (result.find('\0') != std::string::npos) throw std::invalid_argument("Strings cannot contain NUL bytes");
    return result;
}
jbyteArray bytes(JNIEnv* e, const void* data, size_t size) {
    if (size > static_cast<size_t>(std::numeric_limits<jsize>::max()))
        throw std::invalid_argument("Payload exceeds JVM array capacity");
    auto result = nonnull(e, e->NewByteArray(static_cast<jsize>(size)));
    if (size) {
        if (!data) throw std::invalid_argument("Null payload");
        e->SetByteArrayRegion(result, 0, static_cast<jsize>(size), static_cast<const jbyte*>(data));
        check(e);
    }
    return result;
}
jstring text(JNIEnv* e, const char* value) {
    if (!value) return nullptr;
    LocalFrame frame(e);
    auto data = bytes(e, value, std::char_traits<char>::length(value));
    auto string = cls(e, "java/lang/String");
    auto encoding = nonnull(e, e->NewStringUTF("UTF-8"));
    auto result = e->NewObject(string, method(e, string, "<init>", "([BLjava/lang/String;)V"), data, encoding);
    return static_cast<jstring>(frame.result(nonnull(e, result)));
}
void error(JNIEnv* e, const char* type, const char* message) noexcept {
    if (e->ExceptionCheck()) return;
    try {
        LocalFrame frame(e);
        auto c = cls(e, type);
        auto messageString = text(e, message);
        auto exception = nonnull(e, e->NewObject(c, method(e, c, "<init>", "(Ljava/lang/String;)V"), messageString));
        e->Throw(static_cast<jthrowable>(exception));
    } catch (...) {
        if (!e->ExceptionCheck()) e->FatalError("Unable to construct JNI exception");
    }
}
template<class F> auto guarded(JNIEnv* e, F body) -> decltype(body()) {
    using Result = decltype(body());
    try { return body(); }
    catch (const PendingJavaException&) {} // Preserve the original callback/JVM exception.
    catch (const std::bad_alloc&) { error(e, "java/lang/OutOfMemoryError", "Native allocation failed"); }
    catch (const std::exception& ex) { error(e, "com/creaceed/hyperraw/HyperRawException", ex.what()); }
    catch (...) { error(e, "com/creaceed/hyperraw/HyperRawException", "Unknown native bridge error"); }
    if constexpr (!std::is_void_v<Result>) return Result{};
}

using Context = std::unique_ptr<HRDngCMetadataContext, decltype(&HRDngCMetadataContextDestroy)>;
using Decoder = std::unique_ptr<HRDngCDecoder, decltype(&HRDngCDecoderDestroy)>;
Context context() {
    auto c = HRDngCMetadataContextCreate();
    if (!c) throw std::bad_alloc();
    return Context(c, HRDngCMetadataContextDestroy);
}
Decoder decoder() {
    auto d = HRDngCDecoderCreate();
    if (!d) throw std::bad_alloc();
    return Decoder(d, HRDngCDecoderDestroy);
}
HRDngCMetadataRef metaCheck(HRDngCMetadataRef value) {
    if (!value) throw std::runtime_error("Native metadata allocation/conversion failed");
    return value;
}
void depthCheck(int depth) { if (depth > 64) throw std::invalid_argument("Metadata nesting exceeds 64 levels"); }
HRDngCMetadataRef fromJava(JNIEnv* e, jobject value, HRDngCMetadataContextRef c, int depth = 0) {
    depthCheck(depth);
    if (!value) throw std::invalid_argument("Null metadata value");
    LocalFrame frame(e);
    if (e->IsInstanceOf(value, cls(e, "java/lang/Double"))) {
        auto n = e->CallDoubleMethod(value, method(e, cls(e, "java/lang/Double"), "doubleValue", "()D"));
        check(e);
        return metaCheck(HRDngCMetadataCreateNumber(c, n));
    }
    if (e->IsInstanceOf(value, cls(e, "java/lang/String"))) {
        auto s = text(e, static_cast<jstring>(value));
        return metaCheck(HRDngCMetadataCreateString(c, s.c_str()));
    }
    if (e->IsInstanceOf(value, cls(e, "[B"))) {
        auto a = static_cast<jbyteArray>(value);
        std::vector<jbyte> data(static_cast<size_t>(e->GetArrayLength(a)));
        if (!data.empty()) e->GetByteArrayRegion(a, 0, static_cast<jsize>(data.size()), data.data());
        check(e);
        return metaCheck(HRDngCMetadataCreateData(c, data.data(), data.size()));
    }
    auto iteratorClass = cls(e, "java/util/Iterator");
    auto hasNext = method(e, iteratorClass, "hasNext", "()Z");
    auto next = method(e, iteratorClass, "next", "()Ljava/lang/Object;");
    if (e->IsInstanceOf(value, cls(e, "java/util/List"))) {
        auto array = metaCheck(HRDngCMetadataCreateArray(c));
        auto it = nonnull(e, e->CallObjectMethod(value,
            method(e, cls(e, "java/util/List"), "iterator", "()Ljava/util/Iterator;")));
        while (true) {
            bool more = e->CallBooleanMethod(it, hasNext); check(e);
            if (!more) break;
            LocalFrame item(e);
            auto child = nonnull(e, e->CallObjectMethod(it, next));
            if (!HRDngCMetadataArrayAppend(array, fromJava(e, child, c, depth + 1)))
                throw std::runtime_error("Could not append metadata");
        }
        return array;
    }
    if (e->IsInstanceOf(value, cls(e, "java/util/Map"))) {
        auto dict = metaCheck(HRDngCMetadataCreateDict(c));
        auto entries = nonnull(e, e->CallObjectMethod(value,
            method(e, cls(e, "java/util/Map"), "entrySet", "()Ljava/util/Set;")));
        auto it = nonnull(e, e->CallObjectMethod(entries,
            method(e, cls(e, "java/util/Set"), "iterator", "()Ljava/util/Iterator;")));
        auto entry = cls(e, "java/util/Map$Entry");
        auto getKey = method(e, entry, "getKey", "()Ljava/lang/Object;");
        auto getValue = method(e, entry, "getValue", "()Ljava/lang/Object;");
        while (true) {
            bool more = e->CallBooleanMethod(it, hasNext); check(e);
            if (!more) break;
            LocalFrame item(e);
            auto pair = nonnull(e, e->CallObjectMethod(it, next));
            auto key = nonnull(e, e->CallObjectMethod(pair, getKey));
            if (!e->IsInstanceOf(key, cls(e, "java/lang/String"))) throw std::invalid_argument("Metadata key must be a string");
            auto keyText = text(e, static_cast<jstring>(key));
            auto child = nonnull(e, e->CallObjectMethod(pair, getValue));
            if (!HRDngCMetadataDictSet(dict, keyText.c_str(), fromJava(e, child, c, depth + 1)))
                throw std::runtime_error("Could not set metadata key");
        }
        return dict;
    }
    throw std::invalid_argument("Unsupported metadata type");
}
jobject toJava(JNIEnv* e, HRDngCMetadataRef value, HRDngCMetadataContextRef c, int depth = 0) {
    depthCheck(depth);
    if (!value) return nullptr;
    LocalFrame frame(e);
    jobject result = nullptr;
    switch (HRDngCMetadataGetType(value)) {
        case HRDngCMetadataTypeNumber: {
            auto doubleClass = cls(e, "java/lang/Double");
            result = e->NewObject(doubleClass, method(e, doubleClass, "<init>", "(D)V"), HRDngCMetadataGetNumber(value));
            break;
        }
        case HRDngCMetadataTypeString: result = text(e, HRDngCMetadataGetString(value)); break;
        case HRDngCMetadataTypeData: {
            size_t size = 0;
            auto data = HRDngCMetadataGetData(value, &size);
            result = bytes(e, data, size);
            break;
        }
        case HRDngCMetadataTypeArray: {
            auto list = cls(e, "java/util/ArrayList");
            result = nonnull(e, e->NewObject(list, method(e, list, "<init>", "()V")));
            auto add = method(e, list, "add", "(Ljava/lang/Object;)Z");
            for (size_t i = 0; i < HRDngCMetadataGetArrayCount(value); ++i) {
                LocalFrame item(e);
                auto child = metaCheck(HRDngCMetadataGetArrayValue(c, value, i));
                e->CallBooleanMethod(result, add, toJava(e, child, c, depth + 1)); check(e);
            }
            break;
        }
        case HRDngCMetadataTypeDict: {
            auto map = cls(e, "java/util/LinkedHashMap");
            result = nonnull(e, e->NewObject(map, method(e, map, "<init>", "()V")));
            auto put = method(e, map, "put", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
            for (size_t i = 0; i < HRDngCMetadataGetDictCount(value); ++i) {
                LocalFrame item(e);
                auto key = text(e, HRDngCMetadataGetDictKey(value, i));
                auto child = metaCheck(HRDngCMetadataGetDictValue(c, value, i));
                e->CallObjectMethod(result, put, key, toJava(e, child, c, depth + 1)); check(e);
            }
            break;
        }
        default: throw std::runtime_error("Unknown metadata type");
    }
    return frame.result(nonnull(e, result));
}

struct Buffer { const void* data; size_t size; };
Buffer buffer(JNIEnv* e, jobject value) {
    if (!value) throw std::invalid_argument("Null buffer");
    auto address = e->GetDirectBufferAddress(value);
    auto capacity = e->GetDirectBufferCapacity(value); check(e);
    if (!address || capacity <= 0 || capacity > std::numeric_limits<jint>::max())
        throw std::invalid_argument("A nonempty direct ByteBuffer is required");
    return {address, static_cast<size_t>(capacity)};
}
std::vector<jint> ints(JNIEnv* e, jintArray array, jsize count) {
    if (!array || e->GetArrayLength(array) != count) throw std::invalid_argument("Invalid native attributes");
    std::vector<jint> result(static_cast<size_t>(count));
    e->GetIntArrayRegion(array, 0, count, result.data()); check(e);
    return result;
}
void geometry(const Buffer& b, const std::vector<jint>& a, int planes) {
    if (a[0] <= 0 || a[1] <= 0 || a[2] < a[0] || a[3] < 0 || a[3] > 2 ||
        (a[4] != 0 && a[3] != HRDngCPixelTypeUInt16) || a[4] < -31 || a[4] > 31)
        throw std::invalid_argument("Invalid image geometry/type/shift");
    uint64_t samples = static_cast<uint64_t>(a[2]) * static_cast<uint64_t>(a[1]);
    uint64_t sampleBytes = a[3] == 0 ? 1 : a[3] == 1 ? 2 : 4;
    if (samples > b.size / (sampleBytes * static_cast<uint64_t>(planes)))
        throw std::invalid_argument("Image buffer is too small");
    if (reinterpret_cast<uintptr_t>(b.data) % sampleBytes != 0)
        throw std::invalid_argument("Image buffer is not sample-aligned");
}
struct EncoderState {
    HRDngCEncoderRef encoder;
    std::vector<jobject> buffers;
    explicit EncoderState(int type, uint32_t version) : encoder(HRDngCEncoderCreate(type, version)) {
        if (!encoder) throw std::bad_alloc();
    }
    void retain(JNIEnv* e, jobject value) {
        auto ref = nonnull(e, e->NewGlobalRef(value));
        try { buffers.push_back(ref); }
        catch (...) { e->DeleteGlobalRef(ref); throw; }
    }
    void dispose(JNIEnv* e) {
        // Destroy native borrowed pointers BEFORE releasing the objects backing them.
        HRDngCEncoderDestroy(encoder);
        encoder = nullptr;
        for (auto ref : buffers) e->DeleteGlobalRef(ref);
        buffers.clear();
    }
};
EncoderState& state(jlong handle) {
    if (!handle) throw std::invalid_argument("Encoder is closed");
    return *reinterpret_cast<EncoderState*>(static_cast<intptr_t>(handle));
}
void encoderCheck(HRDngCEncoderRef c, bool ok) {
    if (ok) return;
    std::string message(HRDngCEncoderCopyLastError(c, nullptr, 0) + 1, '\0');
    HRDngCEncoderCopyLastError(c, message.data(), message.size());
    throw std::runtime_error(message[0] ? message.c_str() : "Native encoder failed");
}
void decoderCheck(HRDngCDecoderRef c, bool ok) {
    if (ok) return;
    std::string message(HRDngCDecoderCopyLastError(c, nullptr, 0) + 1, '\0');
    HRDngCDecoderCopyLastError(c, message.data(), message.size());
    throw std::runtime_error(message[0] ? message.c_str() : "Native decoder failed");
}
jlong create(JNIEnv* e, jobject, jint type, jlong version, jint variation) {
    return guarded(e, [&]() -> jlong {
        if (type < 0 || type > 3 || version < 0 || version > UINT32_MAX || (variation & ~63))
            throw std::invalid_argument("Invalid encoder configuration");
        auto s = std::make_unique<EncoderState>(type, static_cast<uint32_t>(version));
        try { encoderCheck(s->encoder, HRDngCEncoderSetCaptureVariation(s->encoder, static_cast<uint32_t>(variation))); }
        catch (...) { s->dispose(e); throw; }
        return static_cast<jlong>(reinterpret_cast<intptr_t>(s.release()));
    });
}
void destroy(JNIEnv* e, jobject, jlong handle) {
    guarded(e, [&] { if (handle) { auto* s = &state(handle); s->dispose(e); delete s; } });
}
void image(JNIEnv* e, jobject, jlong handle, jint kind, jobject pixels, jintArray attributes,
           jstring cfa, jobject metadata) {
    guarded(e, [&] {
        LocalFrame frame(e);
        auto& s = state(handle);
        auto b = buffer(e, pixels);
        auto a = ints(e, attributes, 8);
        if (kind < 0 || kind > 2 || a[5] < 0 || a[5] > 2) throw std::invalid_argument("Invalid image kind/layout");
        geometry(b, a, kind == 2 && a[5] == HRDngCPixelLayoutRGB ? 3 : 1);
        s.retain(e, pixels); // Native pointers must keep their Java backing memory reachable.
        if (kind == 2) {
            HRDngCProcessedImage p{b.data, b.size, static_cast<uint32_t>(a[0]), static_cast<uint32_t>(a[1]),
                static_cast<uint32_t>(a[2]), a[3], a[4], a[5], a[6], a[7]};
            encoderCheck(s.encoder, HRDngCEncoderAddProcessedImage(s.encoder, &p));
        } else {
            if (a[3] != HRDngCPixelTypeUInt16) throw std::invalid_argument("RAW must be UInt16");
            auto cfaText = text(e, cfa);
            auto c = context();
            auto root = metadata ? fromJava(e, metadata, c.get()) : nullptr;
            HRDngCRawImage p{b.data, b.size, static_cast<uint32_t>(a[0]), static_cast<uint32_t>(a[1]),
                static_cast<uint32_t>(a[2]), a[3], a[4], cfaText.c_str()};
            encoderCheck(s.encoder, kind == 0 ? HRDngCEncoderSetPrimaryImage(s.encoder, &p, root)
                                             : HRDngCEncoderAddBracketImage(s.encoder, &p, root));
        }
    });
}
void preview(JNIEnv* e, jobject, jlong handle, jobject pixels, jintArray attributes) {
    guarded(e, [&] {
        auto& s = state(handle);
        auto b = buffer(e, pixels);
        auto a = ints(e, attributes, 5);
        if (a[0] <= 0 || a[1] <= 0 || a[2] < static_cast<int64_t>(a[0]) * 4 ||
            static_cast<uint64_t>(a[2]) * static_cast<uint64_t>(a[1]) > b.size)
            throw std::invalid_argument("Invalid RGBA preview buffer");
        s.retain(e, pixels);
        encoderCheck(s.encoder, HRDngCEncoderSetRenderedPreviewRGBA8(s.encoder, b.data, b.size,
            static_cast<uint32_t>(a[0]), static_cast<uint32_t>(a[1]), static_cast<uint32_t>(a[2]), a[3] != 0, a[4]));
    });
}
void auxiliary(JNIEnv* e, jobject, jlong handle, jbyteArray data) {
    guarded(e, [&] {
        auto& s = state(handle);
        if (!data) throw std::invalid_argument("Null auxiliary data");
        std::vector<jbyte> copy(static_cast<size_t>(e->GetArrayLength(data)));
        if (!copy.empty()) e->GetByteArrayRegion(data, 0, static_cast<jsize>(copy.size()), copy.data()); check(e);
        encoderCheck(s.encoder, HRDngCEncoderSetAuxiliaryInfoData(s.encoder, copy.data(), copy.size()));
    });
}
void write(JNIEnv* e, jobject, jlong handle, jstring path, jintArray options, jobjectArray identity) {
    guarded(e, [&] {
        LocalFrame frame(e);
        auto& s = state(handle);
        auto a = ints(e, options, 9);
        if (!identity || e->GetArrayLength(identity) != 3 || a[0] < 0 || a[0] > 4 || a[1] < 0 || a[1] > 4 || a[4] < 0 || a[5] < 0)
            throw std::invalid_argument("Invalid encoder options");
        auto pathText = text(e, path);
        auto make = text(e, static_cast<jstring>(e->GetObjectArrayElement(identity, 0)));
        auto model = text(e, static_cast<jstring>(e->GetObjectArrayElement(identity, 1)));
        auto software = text(e, static_cast<jstring>(e->GetObjectArrayElement(identity, 2)));
        HRDngCEncoderOptions opt{a[0], a[1], a[2] != 0, a[3] != 0,
            static_cast<uint32_t>(a[4]), static_cast<uint32_t>(a[5]), a[6] != 0, a[7] != 0, a[8] != 0,
            make.c_str(), model.c_str(), software.c_str()};
        encoderCheck(s.encoder, HRDngCEncoderEncodeToFile(s.encoder, pathText.c_str(), &opt));
    });
}

jobjectArray tuple(JNIEnv* e, jsize size) { return nonnull(e, e->NewObjectArray(size, cls(e, "java/lang/Object"), nullptr)); }
void put(JNIEnv* e, jobjectArray array, jsize index, jobject value) { e->SetObjectArrayElement(array, index, value); check(e); }
jlongArray longs(JNIEnv* e, const std::vector<jlong>& values) {
    auto result = nonnull(e, e->NewLongArray(static_cast<jsize>(values.size())));
    e->SetLongArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data()); check(e);
    return result;
}
jobjectArray probePayload(JNIEnv* e, const HRDngCProbeInfo& p, HRDngCMetadataContextRef c) {
    LocalFrame frame(e);
    auto result = tuple(e, 4);
    put(e, result, 0, longs(e, {p.hasPreview, p.previewWidth, p.previewHeight, p.bracketedCount,
        p.processedCount, p.containerType, p.containerVersion, p.captureVariation, p.width, p.height,
        p.orientation, p.sampleType, p.rowStrideSamples}));
    put(e, result, 1, text(e, p.cfaPattern));
    put(e, result, 2, bytes(e, p.auxiliaryInfoData, p.auxiliaryInfoSize));
    if (p.frameCount > static_cast<size_t>(std::numeric_limits<jsize>::max())) throw std::invalid_argument("Too many frames");
    auto frames = tuple(e, static_cast<jsize>(p.frameCount));
    for (size_t i = 0; i < p.frameCount; ++i) {
        LocalFrame item(e);
        const auto& f = p.frames[i];
        if (f.encodedByteCount > static_cast<uint64_t>(std::numeric_limits<jlong>::max()))
            throw std::invalid_argument("Encoded frame size exceeds Kotlin Long range");
        auto v = tuple(e, 3);
        put(e, v, 0, longs(e, {f.role, f.index, f.imageType, f.imageSubtype, f.width, f.height,
            f.rowStrideSamples, f.bitsPerSample, f.sampleType, f.pixelLayout, f.compression,
            static_cast<jlong>(f.encodedByteCount)}));
        put(e, v, 1, text(e, f.cfaPattern));
        put(e, v, 2, toJava(e, f.metadata, c));
        put(e, frames, static_cast<jsize>(i), v);
    }
    put(e, result, 3, frames);
    return static_cast<jobjectArray>(frame.result(result));
}
jobjectArray probe(JNIEnv* e, jobject, jobject data, jint options) {
    return guarded(e, [&]() -> jobjectArray {
        if (options & ~3) throw std::invalid_argument("Invalid probe options");
        auto b = buffer(e, data);
        auto d = decoder(); auto c = context();
        HRDngCProbeInfo p{};
        decoderCheck(d.get(), HRDngCDecoderProbeData(d.get(), c.get(), b.data, b.size, static_cast<uint32_t>(options), &p));
        return probePayload(e, p, c.get());
    });
}
jobjectArray imagePayload(JNIEnv* e, const void* data, size_t size, uint32_t width, uint32_t height,
    uint32_t stride, int sample, int shift, int layout, int type, int subtype,
    const char* cfa, HRDngCMetadataRef metadata, HRDngCMetadataContextRef c) {
    LocalFrame frame(e);
    if (!data || !size || size > static_cast<size_t>(std::numeric_limits<jint>::max()) ||
        width > INT32_MAX || height > INT32_MAX || stride > INT32_MAX)
        throw std::invalid_argument("Decoded image exceeds ByteBuffer/image capacity");
    auto result = tuple(e, 4);
    put(e, result, 0, nonnull(e, e->NewDirectByteBuffer(const_cast<void*>(data), static_cast<jlong>(size))));
    auto attrs = nonnull(e, e->NewIntArray(8));
    jint a[]{static_cast<jint>(width), static_cast<jint>(height), static_cast<jint>(stride), sample, shift, layout, type, subtype};
    e->SetIntArrayRegion(attrs, 0, 8, a); check(e);
    put(e, result, 1, attrs); put(e, result, 2, text(e, cfa)); put(e, result, 3, toJava(e, metadata, c));
    return static_cast<jobjectArray>(frame.result(result));
}
struct Callback {
    JNIEnv* env;
    jobject receiver;
    jmethodID method;
    HRDngCMetadataContextRef context;
    std::exception_ptr failure;
    bool send(int type, uint32_t index, jobjectArray payload) {
        env->CallVoidMethod(receiver, method, type, static_cast<jlong>(index), payload);
        return !env->ExceptionCheck();
    }
};
bool event(void* info, const HRDngCDecodeEvent* ev) noexcept {
    auto& cb = *static_cast<Callback*>(info);
    try {
        LocalFrame frame(cb.env);
        jobjectArray payload;
        if (ev->type == HRDngCDecodeEventTypeProbe) payload = probePayload(cb.env, *ev->probe, cb.context);
        else if (ev->type == HRDngCDecodeEventTypeProcessed) {
            const auto& p = ev->processedImage;
            payload = imagePayload(cb.env, p.data, p.size, p.width, p.height, p.rowStrideSamples,
                p.sampleType, p.sampleBitShift, p.layout, p.type, p.subtype, nullptr, nullptr, cb.context);
        } else {
            const auto& p = ev->rawImage;
            payload = imagePayload(cb.env, p.data, p.size, p.width, p.height, p.rowStrideSamples,
                p.sampleType, p.sampleBitShift, HRDngCPixelLayoutCFA, HRDngCImageTypeUnknown, 0,
                p.cfaPattern, ev->metadata, cb.context);
        }
        return cb.send(ev->type, ev->index, payload);
    } catch (...) { cb.failure = std::current_exception(); return false; }
}
bool previewEvent(void* info, const HRDngCProcessedImage* p) noexcept {
    auto& cb = *static_cast<Callback*>(info);
    try {
        LocalFrame frame(cb.env);
        return cb.send(3, 0, imagePayload(cb.env, p->data, p->size, p->width, p->height, p->rowStrideSamples,
            p->sampleType, p->sampleBitShift, p->layout, HRDngCImageTypePreview, p->subtype, nullptr, nullptr, cb.context));
    } catch (...) { cb.failure = std::current_exception(); return false; }
}
void run(JNIEnv* e, jobject, jobject data, jint options, jboolean isPreview, jobject receiver) {
    guarded(e, [&] {
        LocalFrame frame(e);
        if (!receiver || (options & ~7)) throw std::invalid_argument("Invalid decode configuration");
        auto b = buffer(e, data);
        auto d = decoder(); auto c = context();
        // The core invokes callbacks synchronously on this calling thread.
        Callback cb{e, receiver, method(e, cls(e, "com/creaceed/hyperraw/internal/NativeCallback"),
            "onEvent", "(IJ[Ljava/lang/Object;)V"), c.get(), nullptr};
        bool ok = isPreview ? HRDngCDecoderDecodePreviewData(d.get(), b.data, b.size, previewEvent, &cb)
            : HRDngCDecoderDecodeData(d.get(), c.get(), b.data, b.size, static_cast<uint32_t>(options), event, &cb);
        check(e); // Callback exceptions take precedence over the core's cancellation error.
        if (cb.failure) std::rethrow_exception(cb.failure);
        decoderCheck(d.get(), ok);
    });
}
} // namespace

bool RegisterHyperRawBridge(JNIEnv* env, jclass bindings) {
#define BIND(name, signature, function) {const_cast<char*>(name), const_cast<char*>(signature), reinterpret_cast<void*>(function)}
    const JNINativeMethod methods[]{
        BIND("encoderCreate", "(IJI)J", create),
        BIND("encoderDestroy", "(J)V", destroy),
        BIND("encoderImage", "(JILjava/nio/ByteBuffer;[ILjava/lang/String;Ljava/util/Map;)V", image),
        BIND("encoderPreview", "(JLjava/nio/ByteBuffer;[I)V", preview),
        BIND("encoderAuxiliary", "(J[B)V", auxiliary),
        BIND("encoderWrite", "(JLjava/lang/String;[I[Ljava/lang/String;)V", write),
        BIND("decoderProbe", "(Ljava/nio/ByteBuffer;I)[Ljava/lang/Object;", probe),
        BIND("decoderRun", "(Ljava/nio/ByteBuffer;IZLcom/creaceed/hyperraw/internal/NativeCallback;)V", run),
    };
#undef BIND
    return env->RegisterNatives(bindings, methods, sizeof(methods) / sizeof(methods[0])) == JNI_OK;
}
