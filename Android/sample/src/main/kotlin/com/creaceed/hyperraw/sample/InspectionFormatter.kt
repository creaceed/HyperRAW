package com.creaceed.hyperraw.sample

import com.creaceed.hyperraw.*
import java.text.DecimalFormat
import java.text.DecimalFormatSymbols
import java.util.Locale
import kotlin.math.abs
import kotlin.math.round

internal object InspectionFormatter {
    fun summary(name: String, size: Long, info: ProbeInfo): String = buildString {
        appendLine(name)
        appendLine("File size: ${number(size / 1048576.0)} MiB ($size bytes)")
        appendLine("Container: ${label(info.containerType)} • version ${info.containerVersion}")
        appendLine("Capture variation: ${variation(info.captureVariation)}")
        appendLine("Principal RAW: ${info.width} × ${info.height} • ${label(info.sampleType)}")
        appendLine("CFA: ${info.cfaPattern ?: "Not available"} • orientation: ${info.orientation}")
        // bracketedCount can exclude the reference RAW stored in the main IFD.
        // Count actual descriptors, without treating previews as captured pictures.
        val pictures = info.frames.filter { it.role != FrameRole.PREVIEW }
        appendLine("Pictures stored: ${pictures.size} (previews excluded)")
        appendLine("RAW/reference: ${pictures.count { it.role == FrameRole.PRIMARY }} • " +
            "bracket: ${pictures.count { it.role == FrameRole.BRACKET }} • " +
            "processed: ${pictures.count { it.role == FrameRole.PROCESSED }}")
        appendLine("Embedded preview: ${if (info.hasPreview) "${info.previewWidth} × ${info.previewHeight}" else "None"}")
        val reference = pictures.firstOrNull { it.role == FrameRole.PRIMARY }
            ?: pictures.filter { it.role == FrameRole.BRACKET }.minByOrNull { it.index }
            ?: pictures.firstOrNull()
        appendLine()
        appendLine("Photographic metadata (principal/reference frame)")
        append(photographic(reference?.metadata, true))
    }

    fun frames(info: ProbeInfo): String = buildString {
        appendLine("Frame details")
        info.frames.forEach { frame ->
            appendLine()
            val role = if (frame.role == FrameRole.BRACKET && frame.index == 0L) "Bracket / reference" else label(frame.role)
            appendLine("$role #${frame.index + 1} • ${label(frame.imageType)} • subtype ${frame.imageSubtype}")
            appendLine("${frame.width} × ${frame.height} • ${frame.bitsPerSample}-bit ${label(frame.sampleType)}")
            appendLine("${label(frame.pixelLayout)} • ${label(frame.compression)}")
            appendLine("Stored image payload: ${if (frame.encodedByteCount > 0)
                "${number(frame.encodedByteCount / 1_000_000.0)} MB (${frame.encodedByteCount} bytes)"
                else "Not available"}")
            frame.cfaPattern?.let { appendLine("CFA: $it") }
            val photo = photographic(frame.metadata, false)
            if (photo.isNotEmpty()) appendLine(photo)
        }
    }

    private fun photographic(metadata: Metadata?, includeMissing: Boolean): String {
        val tiff = (metadata?.get("{TIFF}") as? MetadataValue.Dictionary)?.value.orEmpty()
        val exif = (metadata?.get("{Exif}") as? MetadataValue.Dictionary)?.value.orEmpty()
        fun text(map: Metadata, key: String): String? = (map[key] as? MetadataValue.Text)?.value?.takeIf { it.isNotBlank() }
        fun numeric(key: String): Double? = when (val v = exif[key]) {
            is MetadataValue.Number -> v.value
            is MetadataValue.Array -> (v.value.firstOrNull() as? MetadataValue.Number)?.value
            else -> null
        }?.takeIf { it.isFinite() }
        val exposure = numeric("ExposureTime")?.takeIf { it > 0 }?.let {
            val reciprocal = 1 / it
            if (it < 1 && reciprocal < 1000000 && abs(reciprocal - round(reciprocal)) < 0.01)
                "1/${round(reciprocal).toLong()} s" else "${number(it)} s"
        }
        val iso = sequenceOf("ISOSpeedRatings", "PhotographicSensitivity", "ISOSpeed")
            .mapNotNull(::numeric).firstOrNull()?.takeIf { it > 0 }?.let(::number)
        val date = text(exif, "DateTimeOriginal")?.let {
            it + (text(exif, "SubsecTimeOriginal")?.let { sub -> ".$sub" } ?: "") +
                (text(exif, "OffsetTimeOriginal")?.let { offset -> " $offset" } ?: "")
        } ?: text(tiff, "DateTime")
        return listOf(
            "Camera" to listOfNotNull(text(tiff, "Make"), text(tiff, "Model")).joinToString(" ").takeIf { it.isNotBlank() },
            "Lens" to text(exif, "LensModel"), "Exposure" to exposure,
            "Aperture" to numeric("FNumber")?.takeIf { it > 0 }?.let { "f/${number(it)}" },
            "ISO" to iso, "Focal length" to numeric("FocalLength")?.takeIf { it > 0 }?.let { "${number(it)} mm" },
            "Exposure compensation" to numeric("ExposureBiasValue")?.let { "${if (it > 0) "+" else ""}${number(it)} EV" },
            "Captured" to date,
        ).filter { includeMissing || it.second != null }
            .joinToString("\n") { "${it.first}: ${it.second ?: "Not available"}" }
    }

    private fun number(value: Double): String = DecimalFormat("0.###", DecimalFormatSymbols(Locale.US)).format(value)
    private fun label(value: Enum<*>): String = value.name.lowercase(Locale.US).replace('_', ' ')
    private fun variation(flags: Int): String {
        val names = listOf(1 to "time", 2 to "exposure", 4 to "focus", 8 to "white balance",
            16 to "viewpoint", 32 to "composition").filter { flags and it.first != 0 }.map { it.second }
        val unknown = flags and 63.inv()
        return (names + if (unknown != 0) listOf("unknown flags 0x${Integer.toHexString(unknown)}") else emptyList())
            .joinToString(", ").ifEmpty { "none" }
    }
}
