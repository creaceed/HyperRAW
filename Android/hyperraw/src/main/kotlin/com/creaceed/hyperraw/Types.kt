package com.creaceed.hyperraw

import java.nio.ByteBuffer
import java.nio.ByteOrder

public class HyperRawException(message: String) : RuntimeException(message)

public enum class PixelSampleType(public val code: Int, public val bytes: Int) {
    UINT8(0, 1), UINT16(1, 2), FLOAT32(2, 4)
}
public enum class PixelLayout(public val code: Int) { GRAY(0), RGB(1), CFA(2) }
public enum class PixelPacking { PLANAR, INTERLEAVED }
public enum class Compression(public val code: Int) {
    UNCOMPRESSED(0), LEGACY_LOSSLESS_JPEG(1), DEFLATE(2), JXL_LOSSLESS(3), JXL_LOSSY(4)
}
public enum class ContainerType(public val code: Int) { NONE(0), BRACKET(1), FUSION(2), DEVELOPED(3) }
public enum class ImageType(public val code: Int) {
    UNKNOWN(0), BRACKETED_FRAME(1), ACCUMULATION(2), DEVELOPED(3), PREVIEW(4)
}
public enum class FrameRole(public val code: Int) { PRIMARY(0), BRACKET(1), PROCESSED(2), PREVIEW(3) }

/** Flags can be combined with Kotlin's `or`. */
public object CaptureVariation {
    public const val NONE: Int = 0
    public const val TIME: Int = 1
    public const val EXPOSURE: Int = 2
    public const val FOCUS: Int = 4
    public const val WHITE_BALANCE: Int = 8
    public const val VIEWPOINT: Int = 16
    public const val COMPOSITION: Int = 32
}
public object ProbeOptions {
    public const val DEFAULT: Int = 0
    public const val INCLUDE_FRAMES: Int = 1
    public const val INCLUDE_METADATA: Int = 2
}
public object DecodeOptions {
    public const val EMIT_PROBE: Int = 1
    public const val DECODE_RAW_FRAMES: Int = 2
    public const val DECODE_PROCESSED: Int = 4
    public const val DEFAULT: Int = 7
    public const val DEFAULT_NO_PROBE: Int = 6
}

/** Matches the C metadata model. Numbers are doubles, including integer-valued tags. */
public sealed interface MetadataValue {
    public data class Number(public val value: Double) : MetadataValue
    public data class Text(public val value: String) : MetadataValue
    public data class Data(public val value: ByteArray) : MetadataValue
    public data class Array(public val value: List<MetadataValue>) : MetadataValue
    public data class Dictionary(public val value: Map<String, MetadataValue>) : MetadataValue
}
public typealias Metadata = Map<String, MetadataValue>

/**
 * Borrowed pixels. Encoder buffers must be direct, use native sample byte order,
 * and remain unchanged/alive until encode returns. The remaining region is used.
 * Decoder buffers (and any slices of them) are valid ONLY inside the callback.
 * Use copyPixels() inside the callback if the pixels must survive it.
 * rowStrideSamples is measured in samples, not bytes; RGB storage is planar.
 */
public data class RawImage(
    public val buffer: ByteBuffer,
    public val width: Int,
    public val height: Int,
    public val rowStrideSamples: Int,
    public val sampleType: PixelSampleType = PixelSampleType.UINT16,
    public val sampleBitShift: Int = 0,
    public val cfaPattern: String = "RGGB",
    public val metadata: Metadata = emptyMap(),
) {
    public fun copyPixels(): RawImage = copy(buffer = ownedCopy(buffer))
}

/**
 * Same lifetime rules as RawImage. RGB encoder inputs are planar; SDK-decoded
 * RGB outputs are interleaved. packing makes that distinction explicit.
 */
public data class ProcessedImage(
    public val type: ImageType,
    public val buffer: ByteBuffer,
    public val width: Int,
    public val height: Int,
    public val rowStrideSamples: Int,
    public val sampleType: PixelSampleType,
    public val layout: PixelLayout,
    public val subtype: Int = 0,
    public val sampleBitShift: Int = 0,
    public val packing: PixelPacking = PixelPacking.PLANAR,
) {
    public fun copyPixels(): ProcessedImage = copy(buffer = ownedCopy(buffer))
}

/** Caller-owned RGBA8 convenience input, with borrowed storage until encode returns. */
public data class RenderedPreview(
    public val buffer: ByteBuffer,
    public val width: Int,
    public val height: Int,
    public val rowStrideBytes: Int,
    public val compress: Boolean = true,
    public val jpegQuality: Int = 90,
)

public data class EncoderOptions(
    public val rawCompression: Compression = Compression.LEGACY_LOSSLESS_JPEG,
    public val processedCompression: Compression = Compression.DEFLATE,
    public val writeRenderedPreview: Boolean = true,
    public val rawUsesTiles: Boolean = true,
    public val rawTileWidth: Int = 512,
    public val rawTileHeight: Int = 512,
    public val validateBeforeWrite: Boolean = false,
    public val validateJxlRuntime: Boolean = false,
    public val logRawChecksum: Boolean = false,
    public val make: String = "",
    public val model: String = "",
    public val software: String = "",
)

public data class FrameProbeInfo(
    public val role: FrameRole, public val index: Long,
    public val imageType: ImageType, public val imageSubtype: Long,
    public val width: Long, public val height: Long, public val rowStrideSamples: Long,
    public val bitsPerSample: Long, public val sampleType: PixelSampleType,
    public val pixelLayout: PixelLayout, public val compression: Compression,
    public val cfaPattern: String?, public val metadata: Metadata?,
    /** Stored strip/tile payload bytes, excluding headers/metadata; zero if unavailable. */
    public val encodedByteCount: Long = 0,
)
public data class ProbeInfo(
    public val hasPreview: Boolean, public val previewWidth: Long, public val previewHeight: Long,
    public val bracketedCount: Long, public val processedCount: Long,
    public val containerType: ContainerType, public val containerVersion: Long,
    public val captureVariation: Int, public val width: Long, public val height: Long,
    public val orientation: Long, public val sampleType: PixelSampleType,
    public val rowStrideSamples: Long, public val cfaPattern: String?,
    /** Opaque binary plist bytes, compatible with Swift's auxiliaryInfo encoding. */
    public val auxiliaryInfoData: ByteArray, public val frames: List<FrameProbeInfo>,
)
public sealed interface DecodeEvent {
    public data class Probe(public val info: ProbeInfo) : DecodeEvent
    public data class Primary(public val image: RawImage) : DecodeEvent
    public data class Bracket(public val index: Long, public val image: RawImage) : DecodeEvent
    public data class Processed(public val index: Long, public val image: ProcessedImage) : DecodeEvent
}

internal fun ownedCopy(buffer: ByteBuffer): ByteBuffer =
    ByteBuffer.allocateDirect(buffer.remaining()).order(ByteOrder.nativeOrder()).apply {
        put(buffer.duplicate())
        flip()
    }
