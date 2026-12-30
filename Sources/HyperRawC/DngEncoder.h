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

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "HRCommonTypes.h"

// Borrowed byte input. The data must remain valid for the duration of the call.
struct DngDataView {
	const uint8_t *data = nullptr;
	size_t size = 0;
};

// Metadata tree value used by the cross-platform encoder core.
struct MetadataValue {
	enum class Type {
		Number,
		String,
		Array,
		Dict,
		Data
	};

	Type type = Type::Number;
	double number = 0.0;
	std::string string;
	std::vector<MetadataValue> array;
	std::map<std::string, MetadataValue> dict;
	std::vector<uint8_t> data;

	static MetadataValue MakeNumber(double v) {
		MetadataValue out;
		out.type = Type::Number;
		out.number = v;
		return out;
	}

	static MetadataValue MakeString(std::string v) {
		MetadataValue out;
		out.type = Type::String;
		out.string = std::move(v);
		return out;
	}

	static MetadataValue MakeArray(std::vector<MetadataValue> v) {
		MetadataValue out;
		out.type = Type::Array;
		out.array = std::move(v);
		return out;
	}

	static MetadataValue MakeDict(std::map<std::string, MetadataValue> v) {
		MetadataValue out;
		out.type = Type::Dict;
		out.dict = std::move(v);
		return out;
	}
	static MetadataValue MakeData(std::vector<uint8_t> v) {
		MetadataValue out;
		out.type = Type::Data;
		out.data = std::move(v);
		return out;
	}

};

using MetadataDict = std::map<std::string, MetadataValue>;

// Container type dictates which image specs are expected and how SubIFDs are labeled.
// None: only primary image.
// Bracket: primary + one or more BracketImageSpec (each becomes a bracket SubIFD).
// Fusion: primary + exactly one ProcessedImageSpec (type Accumulation).
// Developed: primary + one or more ProcessedImageSpec (type Developed).
struct ImageView {
	const void* data = nullptr;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t planes = 1;
	uint32_t rowStrideSamples = 0;
	HRDngCPixelType sampleType = HRDngCPixelTypeUInt16;
	// Optional bit shift already applied to the supplied buffer.
	// Only valid for UInt16 samples. The encoder reverses it when writing:
	// positive values are right-shifted, negative values are left-shifted.
	int32_t sampleBitShift = 0;
};

struct PrimaryImageSpec {
	ImageView image;
	std::string cfaPattern = "RGGB";
	size_t dataLengthBytes = 0;
	const MetadataDict *tiff = nullptr;
	const MetadataDict *exif = nullptr;
	const MetadataDict *gps = nullptr;
	const MetadataDict *dng = nullptr;
	// image.sampleType must be UInt16 for now.
};

struct BracketImageSpec {
	ImageView image;
	size_t dataLengthBytes = 0;
	MetadataDict metadata;
	// image.sampleType must be UInt16 for now.
	// cfaPattern is optional; used only when primary is implicit.
	std::string cfaPattern = "";
};

struct BracketedFrame {
	ImageView image;
	MetadataDict metadata;
};

struct ProcessedImageSpec {
	HRDngCImageType type = HRDngCImageTypeUnknown;
	HRDngCImageSubtype subtype = HRDngCImageSubtypeNone;
	ImageView image;
	HRDngCPixelLayout layout = HRDngCPixelLayoutGray;
};

class DngEncoder {
public:
	struct Options {
		// rawCompression applies to the primary image and any bracketed frames.
		HRDngCCompression rawCompression = HRDngCCompressionLegacyLosslessJPEG;
		// processedCompression applies to all processed SubIFDs.
		HRDngCCompression processedCompression = HRDngCCompressionDeflate;
		bool writeRenderedPreview = true;
		bool rawUsesTiles = true;
		uint32_t rawTileWidth = 512;
		uint32_t rawTileHeight = 512;
		uint32_t maxBackwardVersion = 0;
		std::string make = "";
		std::string model = "";
		std::string software = "";
		bool validateBeforeWrite = false;
		bool validateJxlRuntime = false;
		// When true, compute and log a hash of raw buffers during encode.
		bool logRawChecksum = false;
	};

	explicit DngEncoder(HRDngCContainerType type = HRDngCContainerTypeNone, uint32_t version = 0)
	: containerType_(type)
	, containerVersion_(version) {}

	// Not allowed when container type is Bracket; use addBracketImage only.
	void setPrimaryImage(const PrimaryImageSpec &spec);
	void addBracketImage(const BracketImageSpec &spec);
	void addProcessedImage(const ProcessedImageSpec &spec);
	void setRenderedPreview(const ImageView &preview, bool compress);
	void setRenderedPreviewRGBA8(const ImageView &preview, bool compress);
	void setRenderedPreviewJpegQuality(int quality);
	void setAuxiliaryInfoData(const std::vector<uint8_t> &data);
	void setCaptureVariation(HRDngCCaptureVariation variation);
	void encodeToFile(const std::string& outputPath, const Options& opt);
	const std::string &lastErrorContext() const { return lastErrorContext_; }
	static void splitMetadata(const MetadataDict &root,
							  const MetadataDict *&tiff,
							  const MetadataDict *&exif,
							  const MetadataDict *&gps,
							  const MetadataDict *&dng);

private:
	ImageView primaryRaw_{};
	std::string cfaPattern_ = "RGGB";
	HRDngCContainerType containerType_ = HRDngCContainerTypeNone;
	uint32_t containerVersion_ = 0;
	HRDngCCaptureVariation captureVariation_ = HRDngCCaptureVariationNone;
	std::vector<ProcessedImageSpec> processedImages_{};
	std::vector<BracketedFrame> bracketedFrames_{};
	size_t primaryRawDataLength_ = 0;
	ImageView preview_{};
	bool hasPreview_ = false;
	bool previewCompress_ = false;
	bool previewIsInterleavedRGBA8_ = false;
	int previewJpegQuality_ = 90;
	bool primaryFromBracket_ = false;
	MetadataDict primaryFromBracketMD_{};
	std::string lastErrorContext_{};

	bool hasTiffMD_ = false;
	bool hasExifMD_ = false;
	bool hasGpsMD_ = false;
	bool hasDngMD_ = false;
	MetadataDict tiffMD_{};
	MetadataDict exifMD_{};
	MetadataDict gpsMD_{};
	MetadataDict dngMD_{};
	std::vector<uint8_t> auxiliaryInfoData_{};

	void clearRenderedPreview();
};
