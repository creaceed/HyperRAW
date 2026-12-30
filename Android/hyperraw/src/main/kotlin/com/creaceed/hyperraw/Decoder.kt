package com.creaceed.hyperraw

import com.creaceed.hyperraw.internal.NativeBindings
import com.creaceed.hyperraw.internal.metadata
import com.creaceed.hyperraw.internal.probe
import java.io.File
import java.io.FileInputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel

/** Synchronous operations. Run off the UI thread; event pixels cannot escape their callback. */
public object Decoder {
    @JvmStatic
    public fun probe(data: ByteBuffer, options: Int = ProbeOptions.DEFAULT): ProbeInfo {
        require(options and 3.inv() == 0)
        return probe(NativeBindings.decoderProbe(input(data), options))
    }
    @JvmStatic
    public fun probe(file: File, options: Int = ProbeOptions.DEFAULT): ProbeInfo =
        withFile(file) { probe(it, options) }

    @JvmStatic
    public fun decode(data: ByteBuffer, options: Int = DecodeOptions.DEFAULT, handler: (DecodeEvent) -> Unit) {
        require(options and 7.inv() == 0)
        NativeBindings.decoderRun(input(data), options, false) { type, index, payload ->
            handler(when (type) {
                0 -> DecodeEvent.Probe(probe(payload))
                1 -> DecodeEvent.Primary(raw(payload))
                2 -> DecodeEvent.Bracket(index, raw(payload))
                3 -> DecodeEvent.Processed(index, processed(payload))
                else -> throw HyperRawException("Unknown native decode event: $type")
            })
        }
    }
    @JvmStatic
    public fun decode(file: File, options: Int = DecodeOptions.DEFAULT, handler: (DecodeEvent) -> Unit): Unit =
        withFile(file) { decode(it, options, handler) }

    /** Preview pixels are copied because they outlive the native preview callback. */
    @JvmStatic
    public fun copyPreviewImage(data: ByteBuffer): ProcessedImage? {
        var result: ProcessedImage? = null
        NativeBindings.decoderRun(input(data), 0, true) { _, _, payload ->
            result = processed(payload).copyPixels()
        }
        return result
    }
    @JvmStatic
    public fun copyPreviewImage(file: File): ProcessedImage? = withFile(file) { copyPreviewImage(it) }
}

private fun input(data: ByteBuffer): ByteBuffer {
    require(data.isDirect && data.hasRemaining()) { "Encoded input must be a nonempty direct buffer" }
    return data.slice().order(ByteOrder.nativeOrder())
}
private fun <T> withFile(file: File, body: (ByteBuffer) -> T): T = FileInputStream(file).channel.use {
    require(it.size() in 1..Int.MAX_VALUE.toLong()) { "File must be nonempty and fit a ByteBuffer (maximum 2 GiB - 1)" }
    // Matches Swift's mapped input approach. Channel closes now; mapping reclamation is JVM-managed.
    body(it.map(FileChannel.MapMode.READ_ONLY, 0, it.size()).order(ByteOrder.nativeOrder()))
}
private fun pixels(payload: Array<Any?>): ByteBuffer =
    (payload[0] as ByteBuffer).asReadOnlyBuffer().order(ByteOrder.nativeOrder())
private fun raw(payload: Array<Any?>): RawImage {
    val a = payload[1] as IntArray
    return RawImage(pixels(payload), a[0], a[1], a[2], PixelSampleType.entries[a[3]], a[4],
        payload[2] as String? ?: "", metadata(payload[3]))
}
private fun processed(payload: Array<Any?>): ProcessedImage {
    val a = payload[1] as IntArray
    return ProcessedImage(ImageType.entries[a[6]], pixels(payload), a[0], a[1], a[2],
        PixelSampleType.entries[a[3]], PixelLayout.entries[a[5]], a[7], a[4],
        if (a[5] == PixelLayout.RGB.code) PixelPacking.INTERLEAVED else PixelPacking.PLANAR)
}
