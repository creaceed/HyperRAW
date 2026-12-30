package com.creaceed.hyperraw

import android.graphics.Bitmap
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Copies Bitmap colors into caller-owned interleaved RGBA8 preview storage. */
public fun Bitmap.toRenderedPreview(compress: Boolean = true, jpegQuality: Int = 90): RenderedPreview {
    val stride = width.toLong() * 4
    require(stride in 1..Int.MAX_VALUE.toLong() && height > 0 && stride * height <= Int.MAX_VALUE) {
        "Preview exceeds ByteBuffer capacity"
    }
    val rowStride = stride.toInt()
    val data = ByteBuffer.allocateDirect((stride * height).toInt()).order(ByteOrder.nativeOrder())
    val row = IntArray(width)
    for (y in 0 until height) {
        getPixels(row, 0, width, 0, y, width, 1)
        for (color in row) {
            data.put((color ushr 16).toByte()).put((color ushr 8).toByte())
                .put(color.toByte()).put((color ushr 24).toByte())
        }
    }
    data.flip()
    return RenderedPreview(data, width, height, rowStride, compress, jpegQuality)
}

/** Copies UInt8 gray/interleaved RGB pixels into a Bitmap owned by the caller. */
public fun ProcessedImage.toBitmap(): Bitmap {
    require(sampleType == PixelSampleType.UINT8 && layout != PixelLayout.CFA)
    require(layout != PixelLayout.RGB || packing == PixelPacking.INTERLEAVED)
    val channels = if (layout == PixelLayout.RGB) 3 else 1
    require(width > 0 && height > 0 && rowStrideSamples >= width.toLong() * channels)
    require(buffer.remaining().toLong() >= rowStrideSamples.toLong() * height)
    val data = buffer.slice()
    val row = IntArray(width)
    val result = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
    try {
        for (y in 0 until height) {
            for (x in 0 until width) {
                val offset = y * rowStrideSamples + x * channels
                val r = data.get(offset).toInt() and 255
                val g = if (channels == 3) data.get(offset + 1).toInt() and 255 else r
                val b = if (channels == 3) data.get(offset + 2).toInt() and 255 else r
                row[x] = (255 shl 24) or (r shl 16) or (g shl 8) or b
            }
            result.setPixels(row, 0, width, 0, y, width, 1)
        }
        return result
    } catch (e: Throwable) { result.recycle(); throw e }
}
