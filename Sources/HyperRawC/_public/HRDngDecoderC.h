/*
Copyright (c) 2026-present Creaceed SRL and other HyperRAW contributors.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of Creaceed SRL nor the names of its contributors may be
      used to endorse or promote products derived from this software without
      specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL CREACEED SRL OR CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#ifndef HRDngDecoderC_h
#define HRDngDecoderC_h

#include "HRCommonTypes.h"
#include "HRMetadata.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HRDngCDecoder *HRDngCDecoderRef;

typedef struct HRDngCFrameProbeInfo {
	HRDngCFrameRole role;
	uint32_t index;
	HRDngCImageType imageType;
	HRDngCImageSubtype imageSubtype;
	uint32_t width;
	uint32_t height;
	uint32_t rowStrideSamples;
	uint32_t bitsPerSample;
	HRDngCPixelType sampleType;
	HRDngCPixelLayout pixelLayout;
	HRDngCCompression compression;
	const char *cfaPattern;
	HRDngCMetadataRef metadata;
	// Sum of stored strip/tile payload bytes; excludes metadata and padding.
	// Zero means unavailable. Added field: rebuild C API consumers together.
	uint64_t encodedByteCount;
} HRDngCFrameProbeInfo;

typedef struct HRDngCProbeInfo {
	bool hasPreview;
	uint32_t previewWidth;
	uint32_t previewHeight;
	uint32_t bracketedCount;
	uint32_t processedCount;
	HRDngCContainerType containerType;
	uint32_t containerVersion;
	HRDngCCaptureVariation captureVariation;
	uint32_t width;
	uint32_t height;
	uint32_t orientation;
	HRDngCPixelType sampleType;
	uint32_t rowStrideSamples;
	const char *cfaPattern;
	const void *auxiliaryInfoData;
	size_t auxiliaryInfoSize;
	const HRDngCFrameProbeInfo *frames;
	size_t frameCount;
} HRDngCProbeInfo;

typedef HR_SWIFT_OPTIONS(uint32_t, HRDngCDecodeOptions) {
	HRDngCDecodeOptionEmitProbe HR_SWIFT_NAME(emitProbe) = 1u << 0,
	HRDngCDecodeOptionDecodeRawFrames HR_SWIFT_NAME(decodeRawFrames) = 1u << 1,
	HRDngCDecodeOptionDecodeProcessed HR_SWIFT_NAME(decodeProcessed) = 1u << 2
};

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCDecodeEventType) {
	HRDngCDecodeEventTypeProbe HR_SWIFT_NAME(probe) = 0,
	HRDngCDecodeEventTypePrimary HR_SWIFT_NAME(primary) = 1,
	HRDngCDecodeEventTypeBracket HR_SWIFT_NAME(bracket) = 2,
	HRDngCDecodeEventTypeProcessed HR_SWIFT_NAME(processed) = 3
};

typedef struct HRDngCDecodeEvent {
	HRDngCDecodeEventType type;
	const HRDngCProbeInfo *probe;
	HRDngCRawImage rawImage;
	HRDngCProcessedImage processedImage;
	HRDngCMetadataRef metadata;
	uint32_t index;
} HRDngCDecodeEvent;

typedef bool (*HRDngCDecodeEventCallback)(void *userInfo,
										  const HRDngCDecodeEvent *event);

typedef bool (*HRDngCPreviewCallback)(void *userInfo,
									  const HRDngCProcessedImage *image);

HRDngCDecoderRef HRDngCDecoderCreate(void);
void HRDngCDecoderDestroy(HRDngCDecoderRef decoder);

bool HRDngCDecoderProbeData(HRDngCDecoderRef decoder,
							HRDngCMetadataContextRef metadataContext,
							const void *data,
							size_t size,
							HRDngCProbeOptions options,
							HRDngCProbeInfo *outInfo);

bool HRDngCDecoderDecodePreviewData(HRDngCDecoderRef decoder,
									const void *data,
									size_t size,
									HRDngCPreviewCallback previewCallback,
									void *userInfo);

bool HRDngCDecoderDecodeData(HRDngCDecoderRef decoder,
							 HRDngCMetadataContextRef metadataContext,
							 const void *data,
							 size_t size,
							 HRDngCDecodeOptions options,
							 HRDngCDecodeEventCallback eventCallback,
							 void *userInfo);

void HRDngCDecoderSetLogRawChecksum(bool enabled);

// Returns the number of UTF-8 bytes needed, excluding the trailing nul.
// If buffer is non-null and bufferSize > 0, writes a nul-terminated prefix.
size_t HRDngCDecoderCopyLastError(HRDngCDecoderRef decoder, char *buffer, size_t bufferSize);

#ifdef __cplusplus
}
#endif

#endif /* HRDngDecoderC_h */
