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

#include "HRDngEncoderC.h"

#ifndef qMacOS
#define qMacOS 1
#endif

#include "DngEncoder.h"
#include "dng_exceptions.h"

#include <cstring>
#include <exception>
#include <new>
#include <string>

struct HRDngCEncoder {
	DngEncoder encoder;
	std::string lastError;

	HRDngCEncoder(HRDngCContainerType type, uint32_t version)
	: encoder(type, version) {}
};

static void setError_(HRDngCEncoderRef encoder, const char *message) {
	if (!encoder) return;
	encoder->lastError = message ? message : "Unknown DNG encoder error.";
}

static void setError_(HRDngCEncoderRef encoder, const std::exception &e) {
	if (!encoder) return;
	encoder->lastError = e.what();
}

static void setError_(HRDngCEncoderRef encoder, const dng_exception &e) {
	if (!encoder) return;
	encoder->lastError = std::string("DNG SDK exception (code=") + std::to_string(e.ErrorCode()) + ")";
}

static DngEncoder::Options optionsFromC_(const HRDngCEncoderOptions *input) {
	DngEncoder::Options opt;
	if (!input) return opt;
	opt.rawCompression = input->rawCompression;
	opt.processedCompression = input->processedCompression;
	opt.writeRenderedPreview = input->writeRenderedPreview;
	opt.rawUsesTiles = input->rawUsesTiles;
	opt.rawTileWidth = input->rawTileWidth;
	opt.rawTileHeight = input->rawTileHeight;
	opt.validateBeforeWrite = input->validateBeforeWrite;
	opt.validateJxlRuntime = input->validateJxlRuntime;
	opt.logRawChecksum = input->logRawChecksum;
	opt.make = input->make ? input->make : "";
	opt.model = input->model ? input->model : "";
	opt.software = input->software ? input->software : "";
	return opt;
}

extern "C" {

HRDngCEncoderRef HRDngCEncoderCreate(HRDngCContainerType type, uint32_t version) {
	return new (std::nothrow) HRDngCEncoder(type, version);
}

void HRDngCEncoderDestroy(HRDngCEncoderRef encoder) {
	delete encoder;
}

bool HRDngCEncoderSetPrimaryImage(HRDngCEncoderRef encoder, const HRDngCRawImage *image, HRDngCMetadataRef metadata) {
	if (!encoder || !image) return false;
	try {
		encoder->lastError.clear();
		PrimaryImageSpec spec;
		spec.image.data = image->data;
		spec.image.width = image->width;
		spec.image.height = image->height;
		spec.image.planes = 1;
		spec.image.rowStrideSamples = image->rowStrideSamples;
		spec.image.sampleType = image->sampleType;
		spec.image.sampleBitShift = image->sampleBitShift;
		spec.dataLengthBytes = image->size;
		spec.cfaPattern = image->cfaPattern ? image->cfaPattern : "";
		const MetadataValue *metadataValue = HRDngCMetadataValue(metadata);
		if (metadataValue && metadataValue->type == MetadataValue::Type::Dict) {
			const MetadataDict *tiff = nullptr;
			const MetadataDict *exif = nullptr;
			const MetadataDict *gps = nullptr;
			const MetadataDict *dng = nullptr;
			DngEncoder::splitMetadata(metadataValue->dict, tiff, exif, gps, dng);
			spec.tiff = tiff;
			spec.exif = exif;
			spec.gps = gps;
			spec.dng = dng;
		}
		encoder->encoder.setPrimaryImage(spec);
		return true;
	} catch (const dng_exception &e) {
		setError_(encoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(encoder, e);
		return false;
	} catch (...) {
		setError_(encoder, "Unknown DNG encoder error.");
		return false;
	}
}

bool HRDngCEncoderAddBracketImage(HRDngCEncoderRef encoder, const HRDngCRawImage *image, HRDngCMetadataRef metadata) {
	if (!encoder || !image) return false;
	try {
		encoder->lastError.clear();
		BracketImageSpec spec;
		spec.image.data = image->data;
		spec.image.width = image->width;
		spec.image.height = image->height;
		spec.image.planes = 1;
		spec.image.rowStrideSamples = image->rowStrideSamples;
		spec.image.sampleType = image->sampleType;
		spec.image.sampleBitShift = image->sampleBitShift;
		spec.dataLengthBytes = image->size;
		spec.cfaPattern = image->cfaPattern ? image->cfaPattern : "";
		const MetadataValue *metadataValue = HRDngCMetadataValue(metadata);
		if (metadataValue && metadataValue->type == MetadataValue::Type::Dict) {
			spec.metadata = metadataValue->dict;
		}
		encoder->encoder.addBracketImage(spec);
		return true;
	} catch (const dng_exception &e) {
		setError_(encoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(encoder, e);
		return false;
	} catch (...) {
		setError_(encoder, "Unknown DNG encoder error.");
		return false;
	}
}

bool HRDngCEncoderAddProcessedImage(HRDngCEncoderRef encoder, const HRDngCProcessedImage *image) {
	if (!encoder || !image) return false;
	try {
		encoder->lastError.clear();
		ProcessedImageSpec spec;
		spec.type = image->type;
		spec.subtype = image->subtype;
		spec.image.data = image->data;
		spec.image.width = image->width;
		spec.image.height = image->height;
		spec.image.planes = (image->layout == HRDngCPixelLayoutRGB) ? 3 : 1;
		spec.image.rowStrideSamples = image->rowStrideSamples;
		spec.image.sampleType = image->sampleType;
		spec.image.sampleBitShift = image->sampleBitShift;
		spec.layout = image->layout;
		encoder->encoder.addProcessedImage(spec);
		return true;
	} catch (const dng_exception &e) {
		setError_(encoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(encoder, e);
		return false;
	} catch (...) {
		setError_(encoder, "Unknown DNG encoder error.");
		return false;
	}
}

bool HRDngCEncoderSetRenderedPreviewRGBA8(HRDngCEncoderRef encoder,
										  const void *data,
										  size_t size,
										  uint32_t width,
										  uint32_t height,
										  uint32_t rowStrideBytes,
										  bool compress,
										  int jpegQuality) {
	if (!encoder) return false;
	try {
		encoder->lastError.clear();
		ImageView preview;
		preview.data = data;
		preview.width = width;
		preview.height = height;
		preview.planes = 3;
		preview.rowStrideSamples = rowStrideBytes;
		preview.sampleType = HRDngCPixelTypeUInt8;
		(void)size;
		encoder->encoder.setRenderedPreviewRGBA8(preview, compress);
		encoder->encoder.setRenderedPreviewJpegQuality(jpegQuality);
		return true;
	} catch (const dng_exception &e) {
		setError_(encoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(encoder, e);
		return false;
	} catch (...) {
		setError_(encoder, "Unknown DNG encoder error.");
		return false;
	}
}

bool HRDngCEncoderSetAuxiliaryInfoData(HRDngCEncoderRef encoder, const void *data, size_t size) {
	if (!encoder) return false;
	try {
		encoder->lastError.clear();
		std::vector<uint8_t> bytes;
		if (data && size > 0) {
			const uint8_t *begin = static_cast<const uint8_t *>(data);
			bytes.assign(begin, begin + size);
		}
		encoder->encoder.setAuxiliaryInfoData(bytes);
		return true;
	} catch (const dng_exception &e) {
		setError_(encoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(encoder, e);
		return false;
	} catch (...) {
		setError_(encoder, "Unknown DNG encoder error.");
		return false;
	}
}

bool HRDngCEncoderSetCaptureVariation(HRDngCEncoderRef encoder, HRDngCCaptureVariation variation) {
	if (!encoder) return false;
	try {
		encoder->lastError.clear();
		encoder->encoder.setCaptureVariation(variation);
		return true;
	} catch (const dng_exception &e) {
		setError_(encoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(encoder, e);
		return false;
	} catch (...) {
		setError_(encoder, "Unknown DNG encoder error.");
		return false;
	}
}

bool HRDngCEncoderEncodeToFile(HRDngCEncoderRef encoder, const char *path, const HRDngCEncoderOptions *options) {
	if (!encoder || !path) return false;
	try {
		encoder->lastError.clear();
		encoder->encoder.encodeToFile(path, optionsFromC_(options));
		return true;
	} catch (const dng_exception &e) {
		setError_(encoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(encoder, e);
		return false;
	} catch (...) {
		setError_(encoder, "Unknown DNG encoder error.");
		return false;
	}
}

size_t HRDngCEncoderCopyLastError(HRDngCEncoderRef encoder, char *buffer, size_t bufferSize) {
	const std::string empty;
	const std::string &message = encoder ? encoder->lastError : empty;
	if (buffer && bufferSize > 0) {
		size_t copyCount = message.size();
		if (copyCount >= bufferSize) copyCount = bufferSize - 1;
		std::memcpy(buffer, message.data(), copyCount);
		buffer[copyCount] = '\0';
	}
	return message.size();
}

} // extern "C"
