package com.creaceed.hyperraw.internal

import com.creaceed.hyperraw.*

// Only these internal shapes cross JNI. Public types and enum names remain independent.
private fun MetadataValue.toWire(depth: Int): Any {
    require(depth <= 64) { "Metadata nesting exceeds 64 levels (or contains a cycle)" }
    return when (this) {
    is MetadataValue.Number -> value
    is MetadataValue.Text -> value
    is MetadataValue.Data -> value
    is MetadataValue.Array -> value.map { it.toWire(depth + 1) }
    is MetadataValue.Dictionary -> value.mapValues { it.value.toWire(depth + 1) }
    }
}
internal fun Metadata.toWire(): Map<String, Any> = mapValues { it.value.toWire(1) }

internal fun metadataValue(value: Any): MetadataValue = when (value) {
    is Double -> MetadataValue.Number(value)
    is String -> MetadataValue.Text(value)
    is ByteArray -> MetadataValue.Data(value)
    is List<*> -> MetadataValue.Array(value.map { metadataValue(requireNotNull(it)) })
    is Map<*, *> -> MetadataValue.Dictionary(value.entries.associate {
        (it.key as String) to metadataValue(requireNotNull(it.value))
    })
    else -> throw HyperRawException("Unsupported native metadata value")
}
internal fun metadata(value: Any?): Metadata = if (value == null) emptyMap() else
    (metadataValue(value) as MetadataValue.Dictionary).value

internal fun probe(wire: Array<Any?>): ProbeInfo {
    val a = wire[0] as LongArray
    val frames = (wire[3] as Array<*>).map {
        val f = it as Array<*>
        val n = f[0] as LongArray
        FrameProbeInfo(FrameRole.entries[n[0].toInt()], n[1], ImageType.entries[n[2].toInt()],
            n[3], n[4], n[5], n[6], n[7], PixelSampleType.entries[n[8].toInt()],
            PixelLayout.entries[n[9].toInt()], Compression.entries[n[10].toInt()],
            f[1] as String?, f[2]?.let(::metadata), n[11])
    }
    return ProbeInfo(a[0] != 0L, a[1], a[2], a[3], a[4], ContainerType.entries[a[5].toInt()],
        a[6], a[7].toInt(), a[8], a[9], a[10], PixelSampleType.entries[a[11].toInt()],
        a[12], wire[1] as String?, wire[2] as ByteArray, frames)
}
