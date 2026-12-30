package com.creaceed.hyperraw

import com.creaceed.hyperraw.internal.NativeBindings
import com.creaceed.hyperraw.internal.toWire
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Exists only inside encode's configuration block. Synchronous and thread-confined.
 * Registration borrows pixels until the entire encode call returns, NOT until the
 * registration method returns. Closing/recycling external resources remains the caller's job.
 */
public class Encoder private constructor(
    public val containerType: ContainerType,
    public val containerVersion: Long,
    public val captureVariation: Int,
) {
    private val owner = Thread.currentThread()
    private var handle = NativeBindings.encoderCreate(containerType.code, containerVersion, captureVariation)
    private val retainedBuffers = mutableListOf<ByteBuffer>()
    private var primarySet = false
    private var firstBracket: Pair<IntArray, String>? = null
    private var bracketCount = 0
    private val processedTypes = mutableListOf<ImageType>()
    private var identity = arrayOf("", "", "")
    private var previewConfig: RenderedPreview? = null

    private fun checkOpen() {
        check(Thread.currentThread() === owner) { "Encoder must stay on its creating thread" }
        check(handle != 0L) { "Encoder is outside its encode scope" }
    }

    public fun setPrimaryImage(image: RawImage) {
        checkOpen()
        require(containerType != ContainerType.BRACKET && !primarySet) { "Primary image is not allowed or already set" }
        require(image.sampleType == PixelSampleType.UINT16) { "RAW input must be UInt16" }
        val buffer = checkedPixels(image.buffer, image.width, image.height, image.rowStrideSamples,
            image.sampleType, 1, image.sampleBitShift)
        val attrs = rawAttributes(image)
        retainedBuffers += buffer
        NativeBindings.encoderImage(handle, 0, buffer, attrs, image.cfaPattern, image.metadata.toWire())
        primarySet = true
        captureIdentity(image.metadata)
    }

    public fun addBracketImage(image: RawImage) {
        checkOpen()
        require(containerType == ContainerType.BRACKET) { "Bracket images require a bracket container" }
        require(image.sampleType == PixelSampleType.UINT16) { "RAW input must be UInt16" }
        val attrs = rawAttributes(image)
        firstBracket?.let { (first, cfa) ->
            require(first.contentEquals(attrs) && cfa == image.cfaPattern) { "Bracket geometry, sample shift and CFA must match" }
        }
        val buffer = checkedPixels(image.buffer, image.width, image.height, image.rowStrideSamples,
            image.sampleType, 1, image.sampleBitShift)
        retainedBuffers += buffer
        NativeBindings.encoderImage(handle, 1, buffer, attrs, image.cfaPattern, image.metadata.toWire())
        if (firstBracket == null) {
            firstBracket = attrs to image.cfaPattern
            captureIdentity(image.metadata)
        }
        bracketCount++
    }

    public fun addProcessedImage(image: ProcessedImage) {
        checkOpen()
        require(primarySet && containerType in listOf(ContainerType.FUSION, ContainerType.DEVELOPED)) {
            "Processed images require a primary image and a fusion/developed container"
        }
        require(image.layout != PixelLayout.RGB || image.packing == PixelPacking.PLANAR) {
            "RGB encoder input must be planar; decoded RGB is interleaved"
        }
        val buffer = checkedPixels(image.buffer, image.width, image.height, image.rowStrideSamples,
            image.sampleType, if (image.layout == PixelLayout.RGB) 3 else 1, image.sampleBitShift)
        retainedBuffers += buffer
        NativeBindings.encoderImage(handle, 2, buffer, intArrayOf(image.width, image.height,
            image.rowStrideSamples, image.sampleType.code, image.sampleBitShift, image.layout.code,
            image.type.code, image.subtype), null, null)
        processedTypes += image.type
    }

    /** RGBA8, interleaved. Replaces any earlier preview, just like the Swift wrapper. */
    public fun setRenderedPreview(preview: RenderedPreview) {
        checkOpen()
        require(preview.width > 0 && preview.height > 0 && preview.rowStrideBytes >= preview.width.toLong() * 4)
        require(preview.buffer.isDirect && preview.buffer.remaining().toLong() >= preview.rowStrideBytes.toLong() * preview.height)
        val buffer = preview.buffer.slice().order(ByteOrder.nativeOrder())
        previewConfig = preview.copy(buffer = buffer, jpegQuality = preview.jpegQuality.coerceIn(1, 100))
    }

    /** Opaque bytes; use the binary plist format for interoperability with Swift auxiliaryInfo. */
    public fun setAuxiliaryInfoData(data: ByteArray) {
        checkOpen()
        NativeBindings.encoderAuxiliary(handle, data) // The core copies this small payload immediately.
    }

    private fun captureIdentity(metadata: Metadata) {
        val tiff = (metadata["{TIFF}"] as? MetadataValue.Dictionary)?.value ?: return
        identity = arrayOf("Make", "Model", "Software").map {
            (tiff[it] as? MetadataValue.Text)?.value ?: ""
        }.toTypedArray()
    }

    private fun write(file: File, options: EncoderOptions) {
        checkOpen()
        when (containerType) {
            ContainerType.NONE -> require(primarySet && processedTypes.isEmpty() && bracketCount == 0)
            ContainerType.BRACKET -> require(bracketCount > 0 && !primarySet)
            ContainerType.FUSION -> require(primarySet && processedTypes == listOf(ImageType.ACCUMULATION))
            ContainerType.DEVELOPED -> require(primarySet && ImageType.DEVELOPED in processedTypes)
        }
        require(options.rawTileWidth >= 0 && options.rawTileHeight >= 0)
        previewConfig?.let { preview ->
            NativeBindings.encoderPreview(handle, preview.buffer, intArrayOf(preview.width, preview.height,
                preview.rowStrideBytes, preview.compress.flag(), preview.jpegQuality))
        }
        NativeBindings.encoderWrite(handle, file.absolutePath, intArrayOf(options.rawCompression.code,
            options.processedCompression.code, options.writeRenderedPreview.flag(), options.rawUsesTiles.flag(),
            options.rawTileWidth, options.rawTileHeight, options.validateBeforeWrite.flag(),
            options.validateJxlRuntime.flag(), options.logRawChecksum.flag()),
            arrayOf(options.make.ifEmpty { identity[0] }, options.model.ifEmpty { identity[1] },
                options.software.ifEmpty { identity[2] }))
    }

    private fun dispose() {
        try {
            if (handle != 0L) NativeBindings.encoderDestroy(handle)
        } finally {
            handle = 0
            retainedBuffers.clear()
            previewConfig = null
            firstBracket = null
            identity = arrayOf("", "", "")
            processedTypes.clear()
        }
    }

    public companion object {
        /** Native resources and all retained buffers are released even if configuration/write throws. */
        @JvmStatic
        public fun encode(file: File, containerType: ContainerType = ContainerType.NONE,
            containerVersion: Long = 0, captureVariation: Int = CaptureVariation.NONE,
            options: EncoderOptions = EncoderOptions(), configure: Encoder.() -> Unit) {
            require(containerVersion in 0..0xffff_ffffL)
            require(captureVariation and 63.inv() == 0)
            val encoder = Encoder(containerType, containerVersion, captureVariation)
            try {
                encoder.configure()
                encoder.write(file, options)
            } finally {
                encoder.dispose()
            }
        }
    }
}

private fun Boolean.flag(): Int = if (this) 1 else 0
private fun rawAttributes(image: RawImage): IntArray = intArrayOf(image.width, image.height,
    image.rowStrideSamples, image.sampleType.code, image.sampleBitShift, PixelLayout.CFA.code, 0, 0)

internal fun checkedPixels(buffer: ByteBuffer, width: Int, height: Int, stride: Int,
    sample: PixelSampleType, planes: Int, shift: Int): ByteBuffer {
    require(width > 0 && height > 0 && stride >= width) { "Invalid image geometry or stride" }
    require(shift == 0 || sample == PixelSampleType.UINT16) { "Sample shift requires UInt16" }
    require(shift in -31..31) { "Sample shift is out of range" }
    require(buffer.isDirect) { "Pixel buffer must be direct" }
    require(sample.bytes == 1 || buffer.order() == ByteOrder.nativeOrder()) { "Pixels must use native byte order" }
    val samples = stride.toLong() * height.toLong() // Positive Int factors cannot overflow Long.
    require(samples <= buffer.remaining().toLong() / (planes.toLong() * sample.bytes)) {
        "Pixel buffer is too small for image geometry"
    }
    return buffer.slice().order(ByteOrder.nativeOrder())
}
