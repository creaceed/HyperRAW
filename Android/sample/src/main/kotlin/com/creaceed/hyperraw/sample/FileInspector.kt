package com.creaceed.hyperraw.sample

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Matrix
import android.net.Uri
import android.provider.OpenableColumns
import com.creaceed.hyperraw.Decoder
import com.creaceed.hyperraw.ProbeOptions
import com.creaceed.hyperraw.toBitmap
import java.io.File
import java.io.InputStream
import java.io.OutputStream
import java.util.concurrent.CancellationException
import java.util.concurrent.atomic.AtomicBoolean

internal class InspectionRequest {
    private val cancelled = AtomicBoolean(false)
    fun cancel() { cancelled.set(true) }
    fun checkActive() { if (cancelled.get()) throw CancellationException("Inspection replaced or closed") }
}

internal data class InspectionResult(val summary: String, val frames: String,
    val preview: Bitmap?, val previewStatus: String)

internal object FileInspector {
    const val MAX_FILE_BYTES = Int.MAX_VALUE.toLong()
    // Full preview decoding cannot be downsampled by the current core. This is
    // a dimension guard, not a hard bound on codec workspace or JVM reclamation.
    private const val MAX_PREVIEW_PIXELS = 4_000_000L

    fun inspect(context: Context, uri: Uri, request: InspectionRequest): InspectionResult {
        request.checkActive()
        val name = displayName(context, uri)
        val copy = File.createTempFile("hyperraw-inspect-", ".dng", context.cacheDir)
        var bitmap: Bitmap? = null
        try {
            val size = context.contentResolver.openInputStream(uri)?.use { input ->
                copy.outputStream().use { output -> copyBounded(input, output, MAX_FILE_BYTES, request) }
            } ?: throw IllegalArgumentException("The selected document could not be opened")
            request.checkActive()
            val info = Decoder.probe(copy, ProbeOptions.INCLUDE_FRAMES or ProbeOptions.INCLUDE_METADATA)
            request.checkActive()
            val summary = InspectionFormatter.summary(name, size, info)
            val frames = InspectionFormatter.frames(info)
            var previewStatus = "No embedded preview"
            if (info.hasPreview) {
                if (!previewAllowed(info.previewWidth, info.previewHeight)) {
                    previewStatus = "Embedded preview not decoded: dimensions exceed the sample's 4-megapixel memory limit"
                } else {
                    try {
                        bitmap = Decoder.copyPreviewImage(copy)?.toBitmap()
                        bitmap?.let { bitmap = orientPreview(it, info.orientation) }
                        previewStatus = if (bitmap != null) "Embedded preview" else "Embedded preview unavailable"
                    } catch (e: Exception) {
                        bitmap?.recycle(); bitmap = null
                        previewStatus = "Preview could not be displayed: ${e.message ?: e.javaClass.simpleName}"
                    } catch (_: OutOfMemoryError) {
                        bitmap?.recycle(); bitmap = null
                        previewStatus = "Preview could not be displayed: insufficient memory"
                    }
                }
            }
            request.checkActive() // Native calls finish safely; they are not forcibly interrupted.
            val result = InspectionResult(summary, frames, bitmap, previewStatus)
            bitmap = null // Transfer ownership to the result/UI.
            return result
        } finally {
            bitmap?.recycle()
            copy.delete()
        }
    }

    private fun displayName(context: Context, uri: Uri): String = try {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
            val column = it.getColumnIndex(OpenableColumns.DISPLAY_NAME)
            if (column >= 0 && it.moveToFirst() && !it.isNull(column)) it.getString(column) else null
        } ?: "Selected document"
    } catch (_: Exception) { "Selected document" }

    internal fun copyBounded(input: InputStream, output: OutputStream, limit: Long, request: InspectionRequest): Long {
        val buffer = ByteArray(64 * 1024)
        var total = 0L
        while (true) {
            request.checkActive()
            val count = input.read(buffer)
            if (count < 0) break
            if (count == 0) continue
            require(count.toLong() <= limit - total) { "Selected file exceeds the decoder's 2 GiB − 1 limit" }
            output.write(buffer, 0, count)
            total += count
        }
        require(total > 0) { "Selected document is empty" }
        return total
    }

    internal fun previewAllowed(width: Long, height: Long): Boolean =
        width > 0 && height > 0 && width <= MAX_PREVIEW_PIXELS / height

    /** EXIF/TIFF orientations 1–8. Consumes source only after successful transformation. */
    internal fun orientPreview(source: Bitmap, orientation: Long): Bitmap {
        val values = when (orientation) {
            2L -> floatArrayOf(-1f, 0f, 0f, 0f, 1f, 0f, 0f, 0f, 1f)
            3L -> floatArrayOf(-1f, 0f, 0f, 0f, -1f, 0f, 0f, 0f, 1f)
            4L -> floatArrayOf(1f, 0f, 0f, 0f, -1f, 0f, 0f, 0f, 1f)
            5L -> floatArrayOf(0f, 1f, 0f, 1f, 0f, 0f, 0f, 0f, 1f)
            6L -> floatArrayOf(0f, -1f, 0f, 1f, 0f, 0f, 0f, 0f, 1f)
            7L -> floatArrayOf(0f, -1f, 0f, -1f, 0f, 0f, 0f, 0f, 1f)
            8L -> floatArrayOf(0f, 1f, 0f, -1f, 0f, 0f, 0f, 0f, 1f)
            else -> return source
        }
        val matrix = Matrix().apply { setValues(values) }
        val result = Bitmap.createBitmap(source, 0, 0, source.width, source.height, matrix, false)
        if (result !== source) source.recycle()
        return result
    }
}
