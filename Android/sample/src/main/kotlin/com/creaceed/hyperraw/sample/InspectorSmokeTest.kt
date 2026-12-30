package com.creaceed.hyperraw.sample

import android.content.Context
import android.content.ContextWrapper
import android.graphics.Bitmap
import android.net.Uri
import com.creaceed.hyperraw.*
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CancellationException

/** Dependency-free checks, invoked on the device alongside the existing sample tests. */
internal object InspectorSmokeTest {
    @JvmStatic
    @Suppress("DEPRECATION")
    fun main(args: Array<String>) {
        try {
            // app_process test harness only: obtain a resolver without installing an APK.
            android.os.Looper.prepareMainLooper()
            val thread = Class.forName("android.app.ActivityThread").getMethod("systemMain").invoke(null)
            val base = thread.javaClass.getMethod("getSystemContext").invoke(thread) as Context
            val directory = File(args.single()).apply { mkdirs() }
            val context = object : ContextWrapper(base) { override fun getCacheDir(): File = directory }
            println(run(context))
        } catch (e: Throwable) { e.printStackTrace(); kotlin.system.exitProcess(1) }
    }

    fun run(baseContext: Context): String {
        val testCache = File(baseContext.cacheDir, "inspector-smoke").apply { mkdirs() }
        val context = object : ContextWrapper(baseContext) { override fun getCacheDir(): File = testCache }
        val messages = mutableListOf<String>()
        val output = ByteArrayOutputStream()
        check(FileInspector.copyBounded(ByteArrayInputStream(byteArrayOf(1, 2, 3)), output, 3, InspectionRequest()) == 3L)
        check(output.toByteArray().contentEquals(byteArrayOf(1, 2, 3)))
        expect<IllegalArgumentException> { FileInspector.copyBounded(ByteArrayInputStream(byteArrayOf(1, 2, 3)), ByteArrayOutputStream(), 2, InspectionRequest()) }
        expect<IllegalArgumentException> { FileInspector.copyBounded(ByteArrayInputStream(byteArrayOf()), ByteArrayOutputStream(), 3, InspectionRequest()) }
        val cancelled = InspectionRequest().apply { cancel() }
        expect<CancellationException> { FileInspector.copyBounded(ByteArrayInputStream(byteArrayOf(1)), ByteArrayOutputStream(), 3, cancelled) }
        check(FileInspector.previewAllowed(2000, 2000))
        check(!FileInspector.previewAllowed(2001, 2000))
        check(!FileInspector.previewAllowed(Long.MAX_VALUE, Long.MAX_VALUE))
        check(!FileInspector.previewAllowed(0, 1))
        messages += "Bounded copying, empty input, cancellation and preview limits passed"

        val original = intArrayOf(1, 2, 3, 4, 5, 6).map { 0xff000000.toInt() or it }.toIntArray()
        val expected = listOf(
            listOf(1, 2, 3, 4, 5, 6), listOf(3, 2, 1, 6, 5, 4),
            listOf(6, 5, 4, 3, 2, 1), listOf(4, 5, 6, 1, 2, 3),
            listOf(1, 4, 2, 5, 3, 6), listOf(4, 1, 5, 2, 6, 3),
            listOf(6, 3, 5, 2, 4, 1), listOf(3, 6, 2, 5, 1, 4))
        for (orientation in 1L..8L) {
            val source = Bitmap.createBitmap(original, 3, 2, Bitmap.Config.ARGB_8888)
            val result = FileInspector.orientPreview(source, orientation)
            try {
                check(result.width == if (orientation >= 5) 2 else 3)
                check(result.height == if (orientation >= 5) 3 else 2)
                val actual = IntArray(6)
                result.getPixels(actual, 0, result.width, 0, 0, result.width, result.height)
                check(actual.map { it and 255 } == expected[orientation.toInt() - 1])
            } finally { result.recycle() }
        }
        messages += "All eight mirrored/rotated preview orientations passed"

        val file = File.createTempFile("inspector-fixture-", ".dng", context.cacheDir)
        val before = context.cacheDir.listFiles().orEmpty().map { it.name }.toSet()
        val photo: Metadata = mapOf(
            "{TIFF}" to MetadataValue.Dictionary(mapOf("Make" to MetadataValue.Text("Camera"), "Model" to MetadataValue.Text("Test"))),
            "{Exif}" to MetadataValue.Dictionary(mapOf("ExposureTime" to MetadataValue.Number(1.0 / 125),
                "FNumber" to MetadataValue.Number(2.8), "FocalLength" to MetadataValue.Number(35.0),
                "ISOSpeedRatings" to MetadataValue.Array(listOf(MetadataValue.Number(200.0)))))
        )
        val pixels = ByteBuffer.allocateDirect(64 * 48 * 2).order(ByteOrder.nativeOrder())
        repeat(64 * 48) { pixels.putShort(100.toShort()) }; pixels.flip()
        try {
            for (withPreview in listOf(false, true)) {
                Encoder.encode(file, ContainerType.BRACKET, 1, options = EncoderOptions(rawCompression = Compression.UNCOMPRESSED)) {
                    repeat(3) { addBracketImage(RawImage(pixels, 64, 48, 64, metadata = photo)) }
                    if (withPreview) {
                        val rgba = ByteBuffer.allocateDirect(16 * 12 * 4)
                        repeat(16 * 12) { rgba.put(20.toByte()).put(40.toByte()).put(60.toByte()).put(255.toByte()) }
                        rgba.flip()
                        setRenderedPreview(RenderedPreview(rgba, 16, 12, 64, compress = false))
                    }
                }
                // Verify presentation independently of which EXIF tags the core
                // preserves in its synthetic bracket encoding path.
                val probe = Decoder.probe(file, ProbeOptions.INCLUDE_FRAMES or ProbeOptions.INCLUDE_METADATA)
                val formatted = InspectionFormatter.summary("fixture", file.length(),
                    probe.copy(frames = probe.frames.map { it.copy(metadata = photo) }))
                check("Camera: Camera Test" in formatted)
                check("Focal length: 35 mm" in formatted)
                val result = FileInspector.inspect(context, Uri.fromFile(file), InspectionRequest())
                try {
                    check("Pictures stored: 3" in result.summary)
                    check("bracket: 3" in result.summary)
                    check("Exposure: 1/125 s" in result.summary)
                    check("Aperture: f/2.8" in result.summary)
                    check("ISO: 200" in result.summary)
                    check("Focal length:" in result.summary) { result.summary }
                    check((result.preview != null) == withPreview)
                    check("Bracket / reference #1" in result.frames)
                    check(result.frames.split("Stored image payload:").size - 1 == probe.frames.size)
                    check("Stored image payload: Not available" !in result.frames)
                } finally { result.preview?.recycle() }
                check(context.cacheDir.listFiles().orEmpty().map { it.name }.toSet() == before)
            }
            file.writeBytes(byteArrayOf(0, 1, 2, 3))
            expect<HyperRawException> { FileInspector.inspect(context, Uri.fromFile(file), InspectionRequest()) }
            check(context.cacheDir.listFiles().orEmpty().map { it.name }.toSet() == before)
            messages += "URI loading, bracket counts, photographic metadata, preview/no-preview and cache cleanup passed"
        } finally { file.delete() }
        return messages.joinToString("\n", prefix = "Inspector smoke tests passed\n")
    }

    private inline fun <reified T : Throwable> expect(block: () -> Unit) {
        try { block(); throw AssertionError("Expected ${T::class.java.simpleName}") }
        catch (e: Throwable) { if (e !is T) throw e }
    }
}
