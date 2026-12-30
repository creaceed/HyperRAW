package com.creaceed.hyperraw.internal

import java.nio.ByteBuffer

internal fun interface NativeCallback {
    // payload: probe tuple, or [direct pixels, image attributes, CFA, metadata].
    fun onEvent(type: Int, index: Long, payload: Array<Any?>)
}

internal object NativeBindings {
    init {
        System.loadLibrary("hyperraw_jni")
    }

    external fun nativeVersion(): String
    external fun encoderCreate(type: Int, version: Long, variation: Int): Long
    external fun encoderDestroy(handle: Long)
    external fun encoderImage(handle: Long, kind: Int, pixels: ByteBuffer,
        attributes: IntArray, cfa: String?, metadata: Map<String, Any>?)
    external fun encoderPreview(handle: Long, pixels: ByteBuffer, attributes: IntArray)
    external fun encoderAuxiliary(handle: Long, data: ByteArray)
    external fun encoderWrite(handle: Long, path: String, options: IntArray, identity: Array<String>)
    external fun decoderProbe(data: ByteBuffer, options: Int): Array<Any?>
    external fun decoderRun(data: ByteBuffer, options: Int, preview: Boolean, callback: NativeCallback)
}
