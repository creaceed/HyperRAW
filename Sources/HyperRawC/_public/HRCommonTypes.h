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

#ifndef HRCommonTypes_h
#define HRCommonTypes_h

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "HRSwiftUtils.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCPixelType) {
	HRDngCPixelTypeUInt8 HR_SWIFT_NAME(uint8) = 0,
	HRDngCPixelTypeUInt16 HR_SWIFT_NAME(uint16) = 1,
	HRDngCPixelTypeFloat32 HR_SWIFT_NAME(float32) = 2
};

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCPixelLayout) {
	HRDngCPixelLayoutGray HR_SWIFT_NAME(gray) = 0,
	HRDngCPixelLayoutRGB HR_SWIFT_NAME(rgb) = 1,
	HRDngCPixelLayoutCFA HR_SWIFT_NAME(cfa) = 2
};

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCCompression) {
	HRDngCCompressionUncompressed HR_SWIFT_NAME(uncompressed) = 0,
	HRDngCCompressionLegacyLosslessJPEG HR_SWIFT_NAME(legacyLosslessJPEG) = 1,
	HRDngCCompressionDeflate HR_SWIFT_NAME(deflate) = 2,
	HRDngCCompressionJXLLossless HR_SWIFT_NAME(jxlLossless) = 3,
	HRDngCCompressionJXLLossy HR_SWIFT_NAME(jxlLossy) = 4
};

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCContainerType) {
	HRDngCContainerTypeNone HR_SWIFT_NAME(none) = 0,
	HRDngCContainerTypeBracket HR_SWIFT_NAME(bracket) = 1,
	HRDngCContainerTypeFusion HR_SWIFT_NAME(fusion) = 2,
	HRDngCContainerTypeDeveloped HR_SWIFT_NAME(developed) = 3
};

typedef HR_SWIFT_OPTIONS(uint32_t, HRDngCCaptureVariation) {
	HRDngCCaptureVariationNone HR_SWIFT_NAME(none) = 0,
	// Multiple frames were captured at distinct timestamps.
	HRDngCCaptureVariationTime HR_SWIFT_NAME(time) = 1u << 0,
	// Exposure duration, ISO, gain, or equivalent luminosity settings vary.
	HRDngCCaptureVariationExposure HR_SWIFT_NAME(exposure) = 1u << 1,
	// Lens focus position varies.
	HRDngCCaptureVariationFocus HR_SWIFT_NAME(focus) = 1u << 2,
	// Capture white balance or channel gains vary.
	HRDngCCaptureVariationWhiteBalance HR_SWIFT_NAME(whiteBalance) = 1u << 3,
	// Same intended scene, but camera pose may require registration.
	HRDngCCaptureVariationViewpoint HR_SWIFT_NAME(viewpoint) = 1u << 4,
	// Intended scene coverage changes, e.g. panorama or tiled capture.
	HRDngCCaptureVariationComposition HR_SWIFT_NAME(composition) = 1u << 5
};

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCImageType) {
	HRDngCImageTypeUnknown HR_SWIFT_NAME(unknown) = 0,
	HRDngCImageTypeBracketedFrame HR_SWIFT_NAME(bracketedFrame) = 1,
	HRDngCImageTypeAccumulation HR_SWIFT_NAME(accumulation) = 2,
	HRDngCImageTypeDeveloped HR_SWIFT_NAME(developed) = 3,
	HRDngCImageTypePreview HR_SWIFT_NAME(preview) = 4
};

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCImageSubtype) {
	HRDngCImageSubtypeNone HR_SWIFT_NAME(none) = 0
};

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCFrameRole) {
	HRDngCFrameRolePrimary HR_SWIFT_NAME(primary) = 0,
	HRDngCFrameRoleBracket HR_SWIFT_NAME(bracket) = 1,
	HRDngCFrameRoleProcessed HR_SWIFT_NAME(processed) = 2,
	HRDngCFrameRolePreview HR_SWIFT_NAME(preview) = 3
};

typedef HR_SWIFT_OPTIONS(uint32_t, HRDngCProbeOptions) {
	HRDngCProbeOptionIncludeFrames HR_SWIFT_NAME(includeFrames) = 1u << 0,
	HRDngCProbeOptionIncludeMetadata HR_SWIFT_NAME(includeMetadata) = 1u << 1
};

typedef struct HRDngCRawImage {
	const void *data;
	size_t size;
	uint32_t width;
	uint32_t height;
	uint32_t rowStrideSamples;
	HRDngCPixelType sampleType;
	// Optional bit shift already applied to the supplied buffer.
	// Only valid for UInt16 samples. The encoder reverses it when writing:
	// positive values are right-shifted, negative values are left-shifted.
	// Decoders always report zero.
	int32_t sampleBitShift;
	const char *cfaPattern;
} HRDngCRawImage;

typedef struct HRDngCProcessedImage {
	const void *data;
	size_t size;
	uint32_t width;
	uint32_t height;
	uint32_t rowStrideSamples;
	HRDngCPixelType sampleType;
	// Optional bit shift already applied to the supplied buffer.
	// Only valid for UInt16 samples. The encoder reverses it when writing:
	// positive values are right-shifted, negative values are left-shifted.
	// Decoders always report zero.
	int32_t sampleBitShift;
	HRDngCPixelLayout layout;
	HRDngCImageType type;
	HRDngCImageSubtype subtype;
} HRDngCProcessedImage;

#ifdef __cplusplus
}
#endif

#endif
