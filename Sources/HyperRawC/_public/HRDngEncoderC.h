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

#ifndef HRDngEncoderC_h
#define HRDngEncoderC_h

#include "HRCommonTypes.h"
#include "HRMetadata.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HRDngCEncoder *HRDngCEncoderRef;

typedef struct HRDngCEncoderOptions {
	HRDngCCompression rawCompression;
	HRDngCCompression processedCompression;
	bool writeRenderedPreview;
	bool rawUsesTiles;
	uint32_t rawTileWidth;
	uint32_t rawTileHeight;
	bool validateBeforeWrite;
	bool validateJxlRuntime;
	bool logRawChecksum;
	const char *make;
	const char *model;
	const char *software;
} HRDngCEncoderOptions;

HRDngCEncoderRef HRDngCEncoderCreate(HRDngCContainerType type, uint32_t version);
void HRDngCEncoderDestroy(HRDngCEncoderRef encoder);

bool HRDngCEncoderSetPrimaryImage(HRDngCEncoderRef encoder, const HRDngCRawImage *image, HRDngCMetadataRef metadata);
bool HRDngCEncoderAddBracketImage(HRDngCEncoderRef encoder, const HRDngCRawImage *image, HRDngCMetadataRef metadata);
bool HRDngCEncoderAddProcessedImage(HRDngCEncoderRef encoder, const HRDngCProcessedImage *image);
bool HRDngCEncoderSetRenderedPreviewRGBA8(HRDngCEncoderRef encoder,
										  const void *data,
										  size_t size,
										  uint32_t width,
										  uint32_t height,
										  uint32_t rowStrideBytes,
										  bool compress,
										  int jpegQuality);
bool HRDngCEncoderSetAuxiliaryInfoData(HRDngCEncoderRef encoder, const void *data, size_t size);
bool HRDngCEncoderSetCaptureVariation(HRDngCEncoderRef encoder, HRDngCCaptureVariation variation);
bool HRDngCEncoderEncodeToFile(HRDngCEncoderRef encoder, const char *path, const HRDngCEncoderOptions *options);

// Returns the number of UTF-8 bytes needed, excluding the trailing nul.
// If buffer is non-null and bufferSize > 0, writes a nul-terminated prefix.
size_t HRDngCEncoderCopyLastError(HRDngCEncoderRef encoder, char *buffer, size_t bufferSize);

#ifdef __cplusplus
}
#endif

#endif /* HRDngEncoderC_h */
