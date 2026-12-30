package com.creaceed.hyperraw.sample

import com.creaceed.hyperraw.*
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Small synthetic fixtures: no user photos or large buffers required. */
internal object LibrarySmokeTest {
    @JvmStatic
    fun main(args: Array<String>) {
        try { println(run(File(args.single()))) }
        catch (e: Throwable) { e.printStackTrace(); kotlin.system.exitProcess(1) }
    }

    fun run(directory: File): String {
        check(directory.isDirectory || directory.mkdirs())
        val messages = mutableListOf<String>()
        val image = raw(64, 48, 72)
        val callbackError = IllegalStateException("original callback failure")
        var escaped: Encoder? = null
        val retainedCopies = mutableListOf<RawImage>()
        for (compression in listOf(Compression.UNCOMPRESSED, Compression.LEGACY_LOSSLESS_JPEG,
            Compression.DEFLATE, Compression.JXL_LOSSLESS)) {
            val file = File(directory, "raw-${compression.name}-é-😀.dng")
            try {
                Encoder.encode(file, options = EncoderOptions(rawCompression = compression,
                    writeRenderedPreview = false, validateJxlRuntime = compression == Compression.JXL_LOSSLESS)) {
                    escaped = this
                    setPrimaryImage(image)
                }
                val probe = Decoder.probe(file, ProbeOptions.INCLUDE_FRAMES or ProbeOptions.INCLUDE_METADATA)
                check(probe.width == 64L && probe.height == 48L)
                check(probe.frames.first().encodedByteCount in 1..file.length())
                val tiff = probe.frames.first().metadata?.get("{TIFF}") as? MetadataValue.Dictionary
                check((tiff?.value?.get("Make") as? MetadataValue.Text)?.value == "Creaceed é 😀")
                var primaryCount = 0
                Decoder.decode(file) { event ->
                    if (event is DecodeEvent.Primary) {
                        check(event.image.buffer.isReadOnly)
                        checkPixels(event.image, 100)
                        retainedCopies += event.image.copyPixels()
                        primaryCount++
                    }
                }
                check(primaryCount == 1)
                expectFailure<IllegalStateException> { escaped!!.setPrimaryImage(image) }
                try {
                    Decoder.decode(file) { throw callbackError }
                    error("Callback should have thrown")
                } catch (e: IllegalStateException) { check(e === callbackError) }
                check(Decoder.probe(file).width == 64L) // Previous callback failure cleaned up.
                messages += "${compression.name}: encode/probe/decode and callback cleanup passed"
            } finally { file.delete() }
        }
        retainedCopies.forEach { checkPixels(it, 100) } // Owned copies survive decoder destruction.
        val bracketFile = File(directory, "bracket.dng")
        try {
            Encoder.encode(bracketFile, ContainerType.BRACKET, 1, CaptureVariation.EXPOSURE,
                EncoderOptions(rawCompression = Compression.UNCOMPRESSED, writeRenderedPreview = false)) {
                repeat(3) { addBracketImage(raw(64, 48, 72, 100 + it)) }
            }
            val info = Decoder.probe(bracketFile, ProbeOptions.INCLUDE_FRAMES)
            check(info.containerType == ContainerType.BRACKET)
            check(info.frames.size == 3)
            check(info.frames.all { it.encodedByteCount in 1..bracketFile.length() })
            val indices = mutableSetOf<Long>()
            Decoder.decode(bracketFile) { event ->
                if (event is DecodeEvent.Bracket) {
                    checkPixels(event.image, 100 + event.index.toInt())
                    indices += event.index
                }
            }
            check(indices == setOf(0L, 1L, 2L))
            messages += "Bracket: all three borrowed frames decoded correctly"
        } finally { bracketFile.delete() }

        val previewFile = File(directory, "preview.dng")
        try {
            val rgba = ByteBuffer.allocateDirect(16 * 12 * 4).order(ByteOrder.nativeOrder())
            repeat(16 * 12) { rgba.put(20.toByte()).put(40.toByte()).put(60.toByte()).put(255.toByte()) }
            rgba.flip()
            val auxiliary = byteArrayOf(1, 2, 3, 4)
            Encoder.encode(previewFile, options = EncoderOptions(rawCompression = Compression.UNCOMPRESSED)) {
                setPrimaryImage(image)
                setRenderedPreview(RenderedPreview(rgba, 16, 12, 64, compress = false))
                setAuxiliaryInfoData(auxiliary)
            }
            check(Decoder.probe(previewFile).auxiliaryInfoData.contentEquals(auxiliary))
            val preview = checkNotNull(Decoder.copyPreviewImage(previewFile))
            check(preview.width == 16 && preview.height == 12)
            check(preview.buffer.get(0).toInt() and 255 == 20)
            check(preview.buffer.get(1).toInt() and 255 == 40)
            check(preview.buffer.get(2).toInt() and 255 == 60)
            val bitmap = preview.toBitmap()
            try {
                check(bitmap.getPixel(0, 0) == 0xff14283c.toInt())
                val converted = bitmap.toRenderedPreview()
                check(converted.buffer.get(0).toInt() and 255 == 20)
                check(converted.buffer.get(3).toInt() and 255 == 255)
            } finally { bitmap.recycle() }
            messages += "Preview: owned pixels and auxiliary bytes passed"
        } finally { previewFile.delete() }

        for ((container, type) in listOf(ContainerType.FUSION to ImageType.ACCUMULATION,
            ContainerType.DEVELOPED to ImageType.DEVELOPED)) {
            val file = File(directory, "processed-${container.name}.dng")
            try {
                Encoder.encode(file, container, options = EncoderOptions(rawCompression = Compression.UNCOMPRESSED,
                    processedCompression = Compression.UNCOMPRESSED, writeRenderedPreview = false)) {
                    setPrimaryImage(image)
                    if (container == ContainerType.FUSION) {
                        addProcessedImage(ProcessedImage(type, image.buffer, image.width, image.height,
                            image.rowStrideSamples, image.sampleType, PixelLayout.CFA))
                    } else {
                        val rgb = ByteBuffer.allocateDirect(64 * 48 * 3 * 2).order(ByteOrder.nativeOrder())
                        repeat(3) { plane -> repeat(64 * 48) { rgb.putShort((100 + plane).toShort()) } }
                        rgb.flip()
                        addProcessedImage(ProcessedImage(type, rgb, 64, 48, 64,
                            PixelSampleType.UINT16, PixelLayout.RGB))
                    }
                }
                var count = 0
                Decoder.decode(file) {
                    if (it is DecodeEvent.Processed) {
                        check(it.image.type == type)
                        if (container == ContainerType.DEVELOPED) {
                            check(it.image.packing == PixelPacking.INTERLEAVED)
                            check(it.image.buffer.getShort(0).toInt() == 100)
                            check(it.image.buffer.getShort(2).toInt() == 101)
                            check(it.image.buffer.getShort(4).toInt() == 102)
                        }
                        count++
                    }
                }
                check(count == 1)
                messages += "$container: processed image passed"
            } finally { file.delete() }
        }

        val unused = File(directory, "must-not-exist.dng")
        expectFailure<IllegalArgumentException> {
            Encoder.encode(unused) { setPrimaryImage(image.copy(buffer = ByteBuffer.allocate(1))) }
        }
        expectFailure<IllegalArgumentException> {
            Encoder.encode(unused) { setPrimaryImage(image.copy(buffer = ByteBuffer.allocateDirect(1))) }
        }
        expectFailure<IllegalArgumentException> { Encoder.encode(unused) {} }
        try {
            Encoder.encode(unused) { escaped = this; setPrimaryImage(image); throw callbackError }
        } catch (e: IllegalStateException) { check(e === callbackError) }
        expectFailure<IllegalStateException> { escaped!!.addBracketImage(image) }
        expectFailure<HyperRawException> {
            Encoder.encode(File(directory, "missing-parent/output.dng")) {
                escaped = this
                setPrimaryImage(image)
            }
        }
        expectFailure<IllegalStateException> { escaped!!.setPrimaryImage(image) }
        val cyclic = mutableListOf<MetadataValue>()
        cyclic += MetadataValue.Array(cyclic)
        expectFailure<IllegalArgumentException> {
            Encoder.encode(unused) {
                setPrimaryImage(image.copy(metadata = mapOf("cycle" to MetadataValue.Array(cyclic))))
            }
        }
        check(!unused.exists())
        val invalid = ByteBuffer.allocateDirect(8).putLong(0).apply { flip() }
        expectFailure<HyperRawException> { Decoder.probe(invalid) }
        messages += "Invalid buffers/data/metadata, configuration and native-write cleanup passed"
        return messages.joinToString("\n", prefix = "HyperRAW smoke tests passed\n")
    }

    private fun raw(width: Int, height: Int, stride: Int, seed: Int = 100): RawImage {
        // Nonzero position verifies that JNI uses the captured remaining region.
        val buffer = ByteBuffer.allocateDirect(16 + stride * height * 2).order(ByteOrder.nativeOrder())
        buffer.position(16)
        repeat(height) { y -> repeat(stride) { x -> buffer.putShort((seed + y * width + x).toShort()) } }
        buffer.flip()
        buffer.position(16)
        val metadata = mapOf("{TIFF}" to MetadataValue.Dictionary(mapOf(
            "Make" to MetadataValue.Text("Creaceed é 😀"), "Model" to MetadataValue.Text("Synthetic"))))
        return RawImage(buffer, width, height, stride, metadata = metadata)
    }
    private fun checkPixels(image: RawImage, seed: Int) {
        check(image.width == 64 && image.height == 48)
        val b = image.buffer.duplicate().order(ByteOrder.nativeOrder())
        for (y in 0 until image.height) for (x in 0 until image.width)
            check((b.getShort((y * image.rowStrideSamples + x) * 2).toInt() and 65535) == seed + y * image.width + x)
    }
    private inline fun <reified T : Throwable> expectFailure(block: () -> Unit) {
        try { block(); throw AssertionError("Expected ${T::class.java.simpleName}") }
        catch (e: Throwable) { if (e !is T) throw e }
    }
}
