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

#include "DngDecoder.h"
#include "DngGainMap.h"
#include "DngMetadataSchema.h"

#ifndef qMacOS
#define qMacOS 1
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <cinttypes>
#include <memory>
#include <string>
#include <utility>

#include "dng_camera_profile.h"
#include "dng_exceptions.h"
#include "dng_exif.h"
#include "dng_file_stream.h"
#include "dng_host.h"
#include "dng_ifd.h"
#include "dng_info.h"
#include "dng_lens_correction.h"
#include "dng_memory_stream.h"
#include "dng_opcode_list.h"
#include "dng_tag_values.h"
#include "dng_negative.h"
#include "dng_pixel_buffer.h"
#include "dng_simple_image.h"
#include "dng_stream.h"
#include "dng_tag_codes.h"
#include "dng_tag_types.h"
#include "dng_tag_values.h"

namespace {

static bool gLogRawChecksum = false;

static uint64 fnv1a64_(const void *data, size_t length) {
	const uint8 *bytes = static_cast<const uint8 *>(data);
	uint64 hash = 14695981039346656037ull;
	for (size_t i = 0; i < length; ++i) {
		hash ^= bytes[i];
		hash *= 1099511628211ull;
	}
	return hash;
}

static double meanSampleUInt16_(const DngImageData &image) {
	const ImageView &view = image.view;
	if (!view.data || view.width == 0 || view.height == 0) return 0.0;
	if (view.sampleType != HRDngCPixelTypeUInt16 || view.planes != 1) return 0.0;
	const uint16 *base = static_cast<const uint16 *>(view.data);
	const size_t count = (size_t)view.width * (size_t)view.height;
	uint64 sum = 0;
	for (uint32 y = 0; y < view.height; ++y) {
		const uint16 *row = base + (size_t)view.rowStrideSamples * y;
		for (uint32 x = 0; x < view.width; ++x) {
			sum += row[x];
		}
	}
	if (count == 0) return 0.0;
	return (double)sum / (double)count;
}

static const uint16 kCeedContainerTypeTag = 65000;
static const uint16 kCeedContainerVersionTag = 65001;
static const uint16 kCeedSubIFDTypeTag = 65002;
static const uint16 kCeedSubIFDSubtypeTag = 65003;
static const uint16 kCeedCaptureVariationTag = 65004;

struct IFDRecord {
	dng_ifd *ifd = nullptr;
	uint32 parentCode = 0;
	uint64 offset = 0;
};

class DngDataViewStream : public dng_stream {
public:
	explicit DngDataViewStream(DngDataView data)
	: dng_stream()
	, data_(data) {
	}

protected:
	uint64 DoGetLength() override {
		return (uint64)data_.size;
	}

	void DoRead(void *data, uint32 count, uint64 offset) override {
		if (!data_.data || offset > data_.size || (uint64)count > (uint64)data_.size - offset) {
			ThrowEndOfFile("DngDataViewStream");
		}
		std::memcpy(data, data_.data + offset, count);
	}

	void DoSetLength(uint64) override {
		ThrowProgramError("DngDataViewStream is read-only");
	}

	void DoWrite(const void *, uint32, uint64) override {
		ThrowProgramError("DngDataViewStream is read-only");
	}

private:
	DngDataView data_;
};

class dng_info_with_offsets : public dng_info {
public:
	std::vector<IFDRecord> records;

	void ParseIFD(dng_host &host,
				  dng_stream &stream,
				  dng_exif *exif,
				  dng_shared *shared,
				  dng_ifd *ifd,
				  uint64 ifdOffset,
				  int64 offsetDelta,
				  uint32 parentCode) override {
		dng_info::ParseIFD(host, stream, exif, shared, ifd, ifdOffset, offsetDelta, parentCode);
		if (ifd) {
			IFDRecord rec;
			rec.ifd = ifd;
			rec.parentCode = parentCode;
			rec.offset = ifdOffset;
			records.push_back(rec);
		}
	}
};

struct IFDEntry {
	uint16 tag = 0;
	uint16 type = 0;
	uint64 count = 0;
	uint64 valueOffset = 0;
};

static uint32 TypeSize(uint16 type) {
	switch (type) {
		case ttByte:
		case ttUndefined:
		case ttAscii:
		case ttSByte:
			return 1;
		case ttShort:
		case ttSShort:
			return 2;
		case ttLong:
		case ttSLong:
		case ttFloat:
			return 4;
		case ttRational:
		case ttSRational:
		case ttDouble:
		case ttLong8:
		case ttSLong8:
			return 8;
		default:
			return 0;
	}
}

static void WriteValueBytes(uint64 value, uint8_t *dst, uint32 size, bool bigEndian) {
	for (uint32 i = 0; i < size; ++i) {
		uint32 shift = bigEndian ? (size - 1 - i) * 8 : i * 8;
		dst[i] = (uint8_t)((value >> shift) & 0xFF);
	}
}

static std::vector<IFDEntry> ReadIFDEntries(dng_stream &stream, uint64 ifdOffset, bool isBigTIFF, bool bigEndian) {
	std::vector<IFDEntry> entries;
	stream.SetReadPosition(ifdOffset);
	if (isBigTIFF) {
		uint64 count = stream.Get_uint64();
		entries.reserve((size_t)count);
		for (uint64 i = 0; i < count; ++i) {
			IFDEntry e;
			e.tag = stream.Get_uint16();
			e.type = stream.Get_uint16();
			e.count = stream.Get_uint64();
			e.valueOffset = stream.Get_uint64();
			entries.push_back(e);
		}
	} else {
		uint16 count = stream.Get_uint16();
		entries.reserve(count);
		for (uint16 i = 0; i < count; ++i) {
			IFDEntry e;
			e.tag = stream.Get_uint16();
			e.type = stream.Get_uint16();
			e.count = stream.Get_uint32();
			e.valueOffset = stream.Get_uint32();
			entries.push_back(e);
		}
	}
	return entries;
}

static std::vector<uint8_t> ReadEntryData(dng_stream &stream,
										  const IFDEntry &entry,
										  bool isBigTIFF,
										  bool bigEndian) {
	uint32 typeSize = TypeSize(entry.type);
	uint64 byteCount = (uint64)typeSize * entry.count;
	if (typeSize == 0 || byteCount == 0) return {};

	uint32 inlineBytes = isBigTIFF ? 8u : 4u;
	if (byteCount <= inlineBytes) {
		std::vector<uint8_t> data((size_t)byteCount, 0);
		std::array<uint8_t, 8> temp{};
		WriteValueBytes(entry.valueOffset, temp.data(), inlineBytes, bigEndian);
		std::copy(temp.begin(), temp.begin() + (ptrdiff_t)byteCount, data.begin());
		return data;
	}

	std::vector<uint8_t> data((size_t)byteCount, 0);
	stream.SetReadPosition(entry.valueOffset);
	stream.Get(data.data(), byteCount);
	return data;
}

static bool ReadRational(const std::vector<uint8_t> &data, bool bigEndian, double &out, bool isSigned) {
	if (data.size() < 8) return false;
	auto read32 = [&](const uint8_t *p) -> uint32 {
		if (bigEndian) {
			return (uint32)p[0] << 24 | (uint32)p[1] << 16 | (uint32)p[2] << 8 | (uint32)p[3];
		}
		return (uint32)p[3] << 24 | (uint32)p[2] << 16 | (uint32)p[1] << 8 | (uint32)p[0];
	};
	uint32 numU = read32(data.data());
	uint32 denU = read32(data.data() + 4);
	if (denU == 0) return false;
	if (isSigned) {
		int32 num = (int32)numU;
		int32 den = (int32)denU;
		if (den == 0) return false;
		out = (double)num / (double)den;
	} else {
		out = (double)numU / (double)denU;
	}
	return true;
}

static bool ReadShort(const std::vector<uint8_t> &data, bool bigEndian, uint32 &out) {
	if (data.size() < 2) return false;
	if (bigEndian) {
		out = (uint32)data[0] << 8 | (uint32)data[1];
	} else {
		out = (uint32)data[1] << 8 | (uint32)data[0];
	}
	return true;
}

static bool ReadLong(const std::vector<uint8_t> &data, bool bigEndian, uint32 &out) {
	if (data.size() < 4) return false;
	if (bigEndian) {
		out = (uint32)data[0] << 24 | (uint32)data[1] << 16 | (uint32)data[2] << 8 | (uint32)data[3];
	} else {
		out = (uint32)data[3] << 24 | (uint32)data[2] << 16 | (uint32)data[1] << 8 | (uint32)data[0];
	}
	return true;
}

static bool ReadFloat32(const std::vector<uint8_t> &data, bool bigEndian, float &out) {
	if (data.size() < 4) return false;
	uint32 v = 0;
	if (bigEndian) {
		v = (uint32)data[0] << 24 | (uint32)data[1] << 16 | (uint32)data[2] << 8 | (uint32)data[3];
	} else {
		v = (uint32)data[3] << 24 | (uint32)data[2] << 16 | (uint32)data[1] << 8 | (uint32)data[0];
	}
	std::memcpy(&out, &v, sizeof(out));
	return true;
}

static bool ReadFloat64(const std::vector<uint8_t> &data, bool bigEndian, double &out) {
	if (data.size() < 8) return false;
	uint64 v = 0;
	if (bigEndian) {
		v = (uint64)data[0] << 56 | (uint64)data[1] << 48 | (uint64)data[2] << 40 | (uint64)data[3] << 32 |
			(uint64)data[4] << 24 | (uint64)data[5] << 16 | (uint64)data[6] << 8 | (uint64)data[7];
	} else {
		v = (uint64)data[7] << 56 | (uint64)data[6] << 48 | (uint64)data[5] << 40 | (uint64)data[4] << 32 |
			(uint64)data[3] << 24 | (uint64)data[2] << 16 | (uint64)data[1] << 8 | (uint64)data[0];
	}
	std::memcpy(&out, &v, sizeof(out));
	return true;
}

static const IFDEntry *FindEntry(const std::vector<IFDEntry> &entries, uint16 tag);

static bool ReadUInt32Tag(dng_stream &stream,
						  const std::vector<IFDEntry> &entries,
						  uint16 tag,
						  bool isBigTIFF,
						  bool bigEndian,
						  uint32 &out) {
	const IFDEntry *e = FindEntry(entries, tag);
	if (!e) return false;
	auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
	return ReadLong(data, bigEndian, out);
}

static uint32 NormalizeOrientation_(uint32 value) {
	return (value >= 1 && value <= 8) ? value : 1;
}

static std::string ReadAscii(const std::vector<uint8_t> &data) {
	if (data.empty()) return {};
	std::string out(reinterpret_cast<const char *>(data.data()), data.size());
	while (!out.empty() && (out.back() == '\0' || out.back() == ' ')) {
		out.pop_back();
	}
	return out;
}

static const IFDEntry *FindEntry(const std::vector<IFDEntry> &entries, uint16 tag) {
	for (const auto &e : entries) {
		if (e.tag == tag) return &e;
	}
	return nullptr;
}

static void AddNumber(MetadataDict &dict, const std::string &key, double value) {
	dict[key] = MetadataValue::MakeNumber(value);
}

static void AddString(MetadataDict &dict, const std::string &key, const std::string &value) {
	if (!value.empty()) {
		dict[key] = MetadataValue::MakeString(value);
	}
}

static void AddArray(MetadataDict &dict, const std::string &key, const std::vector<double> &values) {
	std::vector<MetadataValue> arr;
	arr.reserve(values.size());
	for (double v : values) {
		arr.push_back(MetadataValue::MakeNumber(v));
	}
	dict[key] = MetadataValue::MakeArray(std::move(arr));
}

static void AddData(MetadataDict &dict, const std::string &key, std::vector<uint8_t> data) {
	dict[key] = MetadataValue::MakeData(std::move(data));
}

static bool ReadUnsignedTagValue_(dng_stream &stream,
								  const std::vector<IFDEntry> &entries,
								  bool isBigTIFF,
								  bool bigEndian,
								  uint16 tag,
								  double &out) {
	const IFDEntry *e = FindEntry(entries, tag);
	if (!e) return false;
	auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
	uint32 value = 0;
	switch (e->type) {
		case ttByte:
		case ttUndefined:
			if (data.empty()) return false;
			value = data[0];
			break;
		case ttShort:
			if (!ReadShort(data, bigEndian, value)) return false;
			break;
		case ttLong:
		case ttLong8:
			if (!ReadLong(data, bigEndian, value)) return false;
			break;
		default:
			return false;
	}
	out = (double)value;
	return true;
}

static bool ReadAsciiTagValue_(dng_stream &stream,
							   const std::vector<IFDEntry> &entries,
							   bool isBigTIFF,
							   bool bigEndian,
							   uint16 tag,
							   std::string &out) {
	const IFDEntry *e = FindEntry(entries, tag);
	if (!e) return false;
	out = ReadAscii(ReadEntryData(stream, *e, isBigTIFF, bigEndian));
	return !out.empty();
}

static bool ReadRationalTagValue_(dng_stream &stream,
								  const std::vector<IFDEntry> &entries,
								  bool isBigTIFF,
								  bool bigEndian,
								  uint16 tag,
								  double &out,
								  bool isSigned) {
	const IFDEntry *e = FindEntry(entries, tag);
	if (!e) return false;
	auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
	return ReadRational(data, bigEndian, out, isSigned);
}

static std::vector<double> ReadRationalArrayTagValue_(dng_stream &stream,
													  const std::vector<IFDEntry> &entries,
													  bool isBigTIFF,
													  bool bigEndian,
													  uint16 tag,
													  bool isSigned) {
	std::vector<double> values;
	const IFDEntry *e = FindEntry(entries, tag);
	if (!e) return values;
	auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
	uint32 count = (uint32)e->count;
	values.reserve(count);
	for (uint32 i = 0; i < count; ++i) {
		std::vector<uint8_t> slice(data.begin() + i * 8, data.begin() + (i + 1) * 8);
		double value = 0.0;
		if (ReadRational(slice, bigEndian, value, isSigned)) {
			values.push_back(value);
		}
	}
	return values;
}

static std::vector<double> ReadUnsignedArrayTagValue_(dng_stream &stream,
													  const std::vector<IFDEntry> &entries,
													  bool isBigTIFF,
													  bool bigEndian,
													  uint16 tag) {
	std::vector<double> values;
	const IFDEntry *e = FindEntry(entries, tag);
	if (!e) return values;
	auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
	uint32 count = (uint32)e->count;
	values.reserve(count);
	for (uint32 i = 0; i < count; ++i) {
		uint32 value = 0;
		switch (e->type) {
			case ttByte:
			case ttUndefined:
				if (i < data.size()) value = data[i];
				else continue;
				break;
			case ttShort: {
				std::vector<uint8_t> slice(data.begin() + i * 2, data.begin() + (i + 1) * 2);
				if (!ReadShort(slice, bigEndian, value)) continue;
				break;
			}
			case ttLong:
			case ttLong8: {
				std::vector<uint8_t> slice(data.begin() + i * 4, data.begin() + (i + 1) * 4);
				if (!ReadLong(slice, bigEndian, value)) continue;
				break;
			}
			default:
				return {};
		}
		values.push_back((double)value);
	}
	return values;
}

static bool ReadGPSCoordinate_(dng_stream &stream,
							   const std::vector<IFDEntry> &entries,
							   bool isBigTIFF,
							   bool bigEndian,
							   uint16 tag,
							   double &out) {
	std::vector<double> dms = ReadRationalArrayTagValue_(stream, entries, isBigTIFF, bigEndian, tag, false);
	if (dms.size() < 3) return false;
	out = dms[0] + dms[1] / 60.0 + dms[2] / 3600.0;
	return true;
}

static bool ExtractFixVignetteFromOpcodeList(const std::vector<uint8_t> &opcodeBytes,
											 uint32 stage,
											 std::vector<double> &outParams) {
	outParams.clear();
	if (opcodeBytes.empty()) return false;
	auto parseWithStage = [&](uint32 parseStage) -> bool {
		try {
			dng_host host;
			dng_memory_stream stream(host.Allocator());
			stream.Put(opcodeBytes.data(), (uint32)opcodeBytes.size());
			stream.SetReadPosition(0);

			dng_opcode_list list(parseStage);
			list.Parse(host, stream, (uint32)opcodeBytes.size(), 0);
			for (uint32 i = 0; i < list.Count(); ++i) {
				const dng_opcode &entry = list.Entry(i);
				if (entry.OpcodeID() != dngOpcode_FixVignetteRadial) continue;
				const dng_opcode_FixVignetteRadial *fix = dynamic_cast<const dng_opcode_FixVignetteRadial *>(&entry);
				if (!fix) continue;
				const dng_vignette_radial_params &params = fix->Params();
				if (params.fParams.size() < dng_vignette_radial_params::kNumTerms) return false;
				outParams.reserve(dng_vignette_radial_params::kNumTerms + 2);
				for (uint32 t = 0; t < dng_vignette_radial_params::kNumTerms; ++t) {
					outParams.push_back(params.fParams[t]);
				}
				outParams.push_back(params.fCenter.h);
				outParams.push_back(params.fCenter.v);
				return true;
			}
		} catch (...) {
			return false;
		}
		return false;
	};
	if (parseWithStage(stage)) return true;
	// Some writers store this opcode in list 3 while it may still be parsed as stage 2 by SDK logic.
	if (stage == 3) return parseWithStage(2);
	if (stage == 2) return parseWithStage(3);
	return false;
}

static MetadataDict ParseTIFFSubset(dng_stream &stream,
									const std::vector<IFDEntry> &entries,
									bool isBigTIFF,
									bool bigEndian) {
	MetadataDict tiff;

#define HR_ADD_TIFF_STRING(tag, key) \
	{ std::string value; if (ReadAsciiTagValue_(stream, entries, isBigTIFF, bigEndian, tag, value)) AddString(tiff, key, value); }
	HR_DNG_TIFF_STRING_FIELDS(HR_ADD_TIFF_STRING)
#undef HR_ADD_TIFF_STRING

#define HR_ADD_TIFF_RATIONAL(tag, key) \
	{ double value = 0.0; if (ReadRationalTagValue_(stream, entries, isBigTIFF, bigEndian, tag, value, false)) AddNumber(tiff, key, value); }
	HR_DNG_TIFF_RATIONAL_FIELDS(HR_ADD_TIFF_RATIONAL)
#undef HR_ADD_TIFF_RATIONAL

#define HR_ADD_TIFF_UNSIGNED(tag, key) \
	{ double value = 0.0; if (ReadUnsignedTagValue_(stream, entries, isBigTIFF, bigEndian, tag, value)) AddNumber(tiff, key, value); }
	HR_DNG_TIFF_SHORT_FIELDS(HR_ADD_TIFF_UNSIGNED)
#undef HR_ADD_TIFF_UNSIGNED

	return tiff;
}

static MetadataDict ParseExifSubset(dng_stream &stream,
									uint64 exifIFDOffset,
									bool isBigTIFF,
									bool bigEndian) {
	MetadataDict exif;
	if (exifIFDOffset == 0) return exif;
	auto entries = ReadIFDEntries(stream, exifIFDOffset, isBigTIFF, bigEndian);

#define HR_ADD_EXIF_RATIONAL(tag, key) \
	{ double value = 0.0; if (ReadRationalTagValue_(stream, entries, isBigTIFF, bigEndian, tag, value, false)) AddNumber(exif, key, value); }
	HR_DNG_EXIF_RATIONAL_FIELDS(HR_ADD_EXIF_RATIONAL)
#undef HR_ADD_EXIF_RATIONAL

#define HR_ADD_EXIF_SRATIONAL(tag, key) \
	{ double value = 0.0; if (ReadRationalTagValue_(stream, entries, isBigTIFF, bigEndian, tag, value, true)) AddNumber(exif, key, value); }
	HR_DNG_EXIF_SRATIONAL_FIELDS(HR_ADD_EXIF_SRATIONAL)
#undef HR_ADD_EXIF_SRATIONAL

#define HR_ADD_EXIF_ASCII(tag, key) \
	{ std::string value; if (ReadAsciiTagValue_(stream, entries, isBigTIFF, bigEndian, tag, value)) AddString(exif, key, value); }
	HR_DNG_EXIF_ASCII_FIELDS(HR_ADD_EXIF_ASCII)
#undef HR_ADD_EXIF_ASCII

#define HR_ADD_EXIF_UNSIGNED(tag, key) \
	{ double value = 0.0; if (ReadUnsignedTagValue_(stream, entries, isBigTIFF, bigEndian, tag, value)) AddNumber(exif, key, value); }
	HR_DNG_EXIF_UNSIGNED_FIELDS(HR_ADD_EXIF_UNSIGNED)
#undef HR_ADD_EXIF_UNSIGNED

	std::vector<double> isoValues = ReadUnsignedArrayTagValue_(stream, entries, isBigTIFF, bigEndian, tcISOSpeedRatings);
	if (!isoValues.empty()) {
		AddArray(exif, "ISOSpeedRatings", isoValues);
	}

	std::vector<double> lensSpecification = ReadRationalArrayTagValue_(stream, entries, isBigTIFF, bigEndian, tcLensSpecificationExif, false);
	if (lensSpecification.size() >= 4) {
		AddArray(exif, "LensSpecification", lensSpecification);
	}

	std::vector<double> subjectArea = ReadUnsignedArrayTagValue_(stream, entries, isBigTIFF, bigEndian, tcSubjectArea);
	if (subjectArea.size() >= 2 && subjectArea.size() <= 4) {
		AddArray(exif, "SubjectArea", subjectArea);
	}

	return exif;
}

static MetadataDict ParseGPSSubset(dng_stream &stream,
								   const std::vector<IFDEntry> &entries,
								   bool isBigTIFF,
								   bool bigEndian) {
	MetadataDict gps;
	uint32 gpsOffset = 0;
	if (!ReadUInt32Tag(stream, entries, tcGPSInfo, isBigTIFF, bigEndian, gpsOffset) || gpsOffset == 0) {
		return gps;
	}

	auto gpsEntries = ReadIFDEntries(stream, gpsOffset, isBigTIFF, bigEndian);

#define HR_ADD_GPS_STRING(tag, key) \
	{ std::string value; if (ReadAsciiTagValue_(stream, gpsEntries, isBigTIFF, bigEndian, tag, value)) AddString(gps, key, value); }
	HR_DNG_GPS_STRING_FIELDS(HR_ADD_GPS_STRING)
#undef HR_ADD_GPS_STRING

#define HR_ADD_GPS_RATIONAL(tag, key) \
	{ double value = 0.0; if (ReadRationalTagValue_(stream, gpsEntries, isBigTIFF, bigEndian, tag, value, false)) AddNumber(gps, key, value); }
	HR_DNG_GPS_RATIONAL_FIELDS(HR_ADD_GPS_RATIONAL)
#undef HR_ADD_GPS_RATIONAL

#define HR_ADD_GPS_UNSIGNED(tag, key) \
	{ double value = 0.0; if (ReadUnsignedTagValue_(stream, gpsEntries, isBigTIFF, bigEndian, tag, value)) AddNumber(gps, key, value); }
	HR_DNG_GPS_UNSIGNED_FIELDS(HR_ADD_GPS_UNSIGNED)
#undef HR_ADD_GPS_UNSIGNED

	double latitude = 0.0;
	if (ReadGPSCoordinate_(stream, gpsEntries, isBigTIFF, bigEndian, tcGPSLatitude, latitude)) {
		std::string ref;
		if (ReadAsciiTagValue_(stream, gpsEntries, isBigTIFF, bigEndian, tcGPSLatitudeRef, ref) && ref == "S") {
			latitude = -latitude;
		}
		AddNumber(gps, "Latitude", latitude);
	}

	double longitude = 0.0;
	if (ReadGPSCoordinate_(stream, gpsEntries, isBigTIFF, bigEndian, tcGPSLongitude, longitude)) {
		std::string ref;
		if (ReadAsciiTagValue_(stream, gpsEntries, isBigTIFF, bigEndian, tcGPSLongitudeRef, ref) && ref == "W") {
			longitude = -longitude;
		}
		AddNumber(gps, "Longitude", longitude);
	}

	double altitude = 0.0;
	if (ReadRationalTagValue_(stream, gpsEntries, isBigTIFF, bigEndian, tcGPSAltitude, altitude, false)) {
		double altitudeRef = 0.0;
		if (ReadUnsignedTagValue_(stream, gpsEntries, isBigTIFF, bigEndian, tcGPSAltitudeRef, altitudeRef) && altitudeRef > 0.0) {
			altitude = -altitude;
		}
		AddNumber(gps, "Altitude", altitude);
	}

	std::vector<double> timeStamp = ReadRationalArrayTagValue_(stream, gpsEntries, isBigTIFF, bigEndian, tcGPSTimeStamp, false);
	if (timeStamp.size() >= 3) {
		AddArray(gps, "TimeStamp", timeStamp);
	}

	return gps;
}

static MetadataDict ParseDngSubset(dng_stream &stream,
								   const std::vector<IFDEntry> &entries,
								   bool isBigTIFF,
								   bool bigEndian) {
	MetadataDict dng;
	std::vector<DngGainMapRecord> gainMaps;

	auto appendGainMaps = [&](const std::vector<uint8_t> &opcodeList, uint32_t listNumber) {
		std::vector<DngGainMapRecord> parsed;
		if (DngParseGainMapsFromOpcodeList(opcodeList, listNumber, parsed)) {
			gainMaps.insert(gainMaps.end(), parsed.begin(), parsed.end());
		}
	};

	auto readSRationalArray = [&](uint16 tag) -> std::vector<double> {
		std::vector<double> values;
		if (const IFDEntry *e = FindEntry(entries, tag)) {
			auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
			uint32 count = (uint32)e->count;
			values.reserve(count);
			for (uint32 i = 0; i < count; ++i) {
				std::vector<uint8_t> slice(data.begin() + i * 8, data.begin() + (i + 1) * 8);
				double v = 0.0;
				if (ReadRational(slice, bigEndian, v, true)) values.push_back(v);
			}
		}
		return values;
	};

	auto readRationalArray = [&](uint16 tag) -> std::vector<double> {
		std::vector<double> values;
		if (const IFDEntry *e = FindEntry(entries, tag)) {
			auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
			uint32 count = (uint32)e->count;
			values.reserve(count);
			for (uint32 i = 0; i < count; ++i) {
				std::vector<uint8_t> slice(data.begin() + i * 8, data.begin() + (i + 1) * 8);
				double v = 0.0;
				if (ReadRational(slice, bigEndian, v, false)) values.push_back(v);
			}
		}
		return values;
	};

	auto readNumericArray = [&](uint16 tag) -> std::vector<double> {
		std::vector<double> values;
		if (const IFDEntry *e = FindEntry(entries, tag)) {
			auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
			uint32 count = (uint32)e->count;
			values.reserve(count);
			switch (e->type) {
				case ttRational:
				case ttSRational: {
					for (uint32 i = 0; i < count; ++i) {
						std::vector<uint8_t> slice(data.begin() + i * 8, data.begin() + (i + 1) * 8);
						double v = 0.0;
						if (ReadRational(slice, bigEndian, v, e->type == ttSRational)) {
							values.push_back(v);
						}
					}
					break;
				}
				case ttFloat: {
					for (uint32 i = 0; i < count; ++i) {
						std::vector<uint8_t> slice(data.begin() + i * 4, data.begin() + (i + 1) * 4);
						float v = 0.0f;
						if (ReadFloat32(slice, bigEndian, v)) {
							values.push_back((double)v);
						}
					}
					break;
				}
				case ttDouble: {
					for (uint32 i = 0; i < count; ++i) {
						std::vector<uint8_t> slice(data.begin() + i * 8, data.begin() + (i + 1) * 8);
						double v = 0.0;
						if (ReadFloat64(slice, bigEndian, v)) {
							values.push_back(v);
						}
					}
					break;
				}
				case ttShort:
				case ttSShort: {
					for (uint32 i = 0; i < count; ++i) {
						uint32 v = 0;
						std::vector<uint8_t> slice(data.begin() + i * 2, data.begin() + (i + 1) * 2);
						if (ReadShort(slice, bigEndian, v)) values.push_back((double)(int32)(int16)v);
					}
					break;
				}
				case ttLong:
				case ttSLong:
				case ttLong8:
				case ttSLong8: {
					for (uint32 i = 0; i < count; ++i) {
						uint32 v = 0;
						std::vector<uint8_t> slice(data.begin() + i * 4, data.begin() + (i + 1) * 4);
						if (ReadLong(slice, bigEndian, v)) values.push_back((double)(int32)v);
					}
					break;
				}
				case ttByte:
				case ttSByte: {
					for (uint32 i = 0; i < count && i < data.size(); ++i) {
						values.push_back((double)(int8)data[i]);
					}
					break;
				}
				default:
					break;
			}
		}
		return values;
	};

	auto readShortArray = [&](uint16 tag) -> std::vector<double> {
		std::vector<double> values;
		if (const IFDEntry *e = FindEntry(entries, tag)) {
			auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
			uint32 count = (uint32)e->count;
			values.reserve(count);
			for (uint32 i = 0; i < count; ++i) {
				uint32 v = 0;
				if (e->type == ttLong || e->type == ttLong8) {
					std::vector<uint8_t> slice(data.begin() + i * 4, data.begin() + (i + 1) * 4);
					if (ReadLong(slice, bigEndian, v)) values.push_back((double)v);
				} else {
					std::vector<uint8_t> slice(data.begin() + i * 2, data.begin() + (i + 1) * 2);
					if (ReadShort(slice, bigEndian, v)) values.push_back((double)v);
				}
			}
		}
		return values;
	};

	auto readLongArray = [&](uint16 tag) -> std::vector<double> {
		std::vector<double> values;
		if (const IFDEntry *e = FindEntry(entries, tag)) {
			auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
			uint32 count = (uint32)e->count;
			values.reserve(count);
			for (uint32 i = 0; i < count; ++i) {
				uint32 v = 0;
				std::vector<uint8_t> slice(data.begin() + i * 4, data.begin() + (i + 1) * 4);
				if (ReadLong(slice, bigEndian, v)) values.push_back((double)v);
			}
		}
		return values;
	};

	auto readShortTag = [&](uint16 tag, const char *key) {
		if (const IFDEntry *e = FindEntry(entries, tag)) {
			auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
			uint32 v = 0;
			if (ReadShort(data, bigEndian, v)) {
				AddNumber(dng, key, (double)v);
			}
		}
	};

	auto readRationalTag = [&](uint16 tag, const char *key) {
		if (const IFDEntry *e = FindEntry(entries, tag)) {
			auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
			double v = 0.0;
			if (ReadRational(data, bigEndian, v, false)) {
				AddNumber(dng, key, v);
			}
		}
	};

	auto readSRationalTag = [&](uint16 tag) -> bool {
		if (const IFDEntry *e = FindEntry(entries, tag)) {
			auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
			double v = 0.0;
			if (ReadRational(data, bigEndian, v, true)) {
				AddNumber(dng, "BaselineExposure", v);
				return true;
			}
		}
		return false;
	};

	auto asShotNeutral = readRationalArray(tcAsShotNeutral);
	if (!asShotNeutral.empty()) {
		AddArray(dng, "AsShotNeutral", asShotNeutral);
	}
	auto analogBalance = readRationalArray(tcAnalogBalance);
	if (!analogBalance.empty()) {
		AddArray(dng, "AnalogBalance", analogBalance);
	}
	auto colorMatrix1 = readSRationalArray(tcColorMatrix1);
	if (!colorMatrix1.empty()) {
		AddArray(dng, "ColorMatrix1", colorMatrix1);
	}
	auto colorMatrix2 = readSRationalArray(tcColorMatrix2);
	if (!colorMatrix2.empty()) {
		AddArray(dng, "ColorMatrix2", colorMatrix2);
	}
	auto cameraCalibration1 = readSRationalArray(tcCameraCalibration1);
	if (!cameraCalibration1.empty()) {
		AddArray(dng, "CameraCalibration1", cameraCalibration1);
	}
	auto cameraCalibration2 = readSRationalArray(tcCameraCalibration2);
	if (!cameraCalibration2.empty()) {
		AddArray(dng, "CameraCalibration2", cameraCalibration2);
	}
	auto forwardMatrix1 = readSRationalArray(tcForwardMatrix1);
	if (!forwardMatrix1.empty()) {
		AddArray(dng, "ForwardMatrix1", forwardMatrix1);
	}
	auto forwardMatrix2 = readSRationalArray(tcForwardMatrix2);
	if (!forwardMatrix2.empty()) {
		AddArray(dng, "ForwardMatrix2", forwardMatrix2);
	}
	auto blackLevel = readRationalArray(tcBlackLevel);
	if (!blackLevel.empty()) {
		AddArray(dng, "BlackLevel", blackLevel);
	}
	auto whiteLevel = readShortArray(tcWhiteLevel);
	if (!whiteLevel.empty()) {
		if (whiteLevel.size() == 1) {
			AddNumber(dng, "WhiteLevel", whiteLevel[0]);
		} else {
			AddArray(dng, "WhiteLevel", whiteLevel);
		}
	}
	auto noiseProfile = readNumericArray(tcNoiseProfile);
	if (!noiseProfile.empty()) {
		AddArray(dng, "NoiseProfile", noiseProfile);
	}
	auto activeArea = readLongArray(tcActiveArea);
	if (activeArea.size() >= 4) {
		AddArray(dng, "ActiveArea", activeArea);
	}
	auto cropOrigin = readRationalArray(tcDefaultCropOrigin);
	if (cropOrigin.size() >= 2) {
		AddArray(dng, "DefaultCropOrigin", cropOrigin);
	}
	auto cropSize = readRationalArray(tcDefaultCropSize);
	if (cropSize.size() >= 2) {
		AddArray(dng, "DefaultCropSize", cropSize);
	}
	auto defaultScale = readRationalArray(tcDefaultScale);
	if (defaultScale.size() >= 2) {
		AddArray(dng, "DefaultScale", defaultScale);
	}
	readRationalTag(tcBestQualityScale, "BestQualityScale");
	readRationalTag(tcAntiAliasStrength, "AntiAliasStrength");
	readRationalTag(tcLinearResponseLimit, "LinearResponseLimit");
	readRationalTag(tcShadowScale, "ShadowScale");
	readRationalTag(tcBaselineNoise, "BaselineNoise");
	readRationalTag(tcBaselineSharpness, "BaselineSharpness");
	auto lensInfo = readRationalArray(tcLensInfo);
	if (!lensInfo.empty()) {
		AddArray(dng, "LensInfo", lensInfo);
	}
	if (const IFDEntry *e = FindEntry(entries, tcProfileName)) {
		AddString(dng, "ProfileName", ReadAscii(ReadEntryData(stream, *e, isBigTIFF, bigEndian)));
	}
	if (const IFDEntry *e = FindEntry(entries, tcAsShotProfileName)) {
		AddString(dng, "AsShotProfileName", ReadAscii(ReadEntryData(stream, *e, isBigTIFF, bigEndian)));
	}
	if (const IFDEntry *e = FindEntry(entries, tcUniqueCameraModel)) {
		AddString(dng, "UniqueCameraModel", ReadAscii(ReadEntryData(stream, *e, isBigTIFF, bigEndian)));
	}
	if (const IFDEntry *e = FindEntry(entries, tcLocalizedCameraModel)) {
		AddString(dng, "LocalizedCameraModel", ReadAscii(ReadEntryData(stream, *e, isBigTIFF, bigEndian)));
	}
	if (const IFDEntry *e = FindEntry(entries, tcProfileEmbedPolicy)) {
		auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
		uint32 v = 0;
		if (ReadShort(data, bigEndian, v)) {
			AddNumber(dng, "ProfileEmbedPolicy", (double)v);
		}
	}
	if (const IFDEntry *e = FindEntry(entries, tcRawDataUniqueID)) {
		auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
		if (!data.empty()) AddData(dng, "RawDataUniqueID", std::move(data));
	}
	if (const IFDEntry *e = FindEntry(entries, tcNewRawImageDigest)) {
		auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
		if (!data.empty()) AddData(dng, "NewRawImageDigest", std::move(data));
	}
	if (const IFDEntry *e = FindEntry(entries, tcOpcodeList2)) {
		auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
		if (!data.empty()) {
			std::vector<double> fixVignette;
			ExtractFixVignetteFromOpcodeList(data, 2, fixVignette);
			appendGainMaps(data, 2);
			AddData(dng, "OpcodeList2", std::move(data));
			if (!fixVignette.empty()) {
				AddArray(dng, "FixVignetteRadial", fixVignette);
			}
		}
	}
	if (const IFDEntry *e = FindEntry(entries, tcOpcodeList3)) {
		auto data = ReadEntryData(stream, *e, isBigTIFF, bigEndian);
		if (!data.empty()) {
			std::vector<double> fixVignette;
			ExtractFixVignetteFromOpcodeList(data, 3, fixVignette);
			appendGainMaps(data, 3);
			AddData(dng, "OpcodeList3", std::move(data));
			if (!fixVignette.empty()) {
				AddArray(dng, "FixVignetteRadial", fixVignette);
			}
		}
	}
	if (!gainMaps.empty()) {
		dng["GainMap"] = DngGainMapMetadataValue(gainMaps.front());
		if (gainMaps.size() > 1) {
			std::vector<MetadataValue> many;
			many.reserve(gainMaps.size());
			for (const DngGainMapRecord &record : gainMaps) {
				many.push_back(DngGainMapMetadataValue(record));
			}
			dng["GainMaps"] = MetadataValue::MakeArray(std::move(many));
		}
	}
	readSRationalTag(tcBaselineExposure);
	readShortTag(tcCalibrationIlluminant1, "CalibrationIlluminant1");
	readShortTag(tcCalibrationIlluminant2, "CalibrationIlluminant2");

	return dng;
}

static HRDngCPixelLayout LayoutFromIFD(const dng_ifd &ifd);
static std::string CfaPatternFromIFD_(const dng_ifd &ifd);

static DngImageData ReadImage(dng_host &host, dng_stream &stream, const dng_ifd &ifd) {
	dng_rect bounds(0, 0, (int32)ifd.fImageLength, (int32)ifd.fImageWidth);
	uint32 planes = ifd.fSamplesPerPixel;
	uint32 pixelType = ifd.PixelType();
	AutoPtr<dng_simple_image> img(new dng_simple_image(bounds, planes, pixelType));
	ifd.ReadImage(host, stream, *img);

	dng_pixel_buffer buffer;
	img->GetPixelBuffer(buffer);
	size_t bytesPerSample = TagTypeSize(buffer.fPixelType);
	size_t byteCount = (size_t)buffer.fRowStep * (size_t)buffer.fArea.H() * bytesPerSample;

	DngImageData out;
	out.data.resize(byteCount);
	std::memcpy(out.data.data(), buffer.fData, byteCount);
	out.view.data = out.data.data();
	out.view.width = buffer.fArea.W();
	out.view.height = buffer.fArea.H();
	out.view.planes = buffer.fPlanes;
	out.view.rowStrideSamples = (uint32)buffer.fRowStep;
	out.bitsPerSample = ifd.fBitsPerSample[0];
	out.layout = LayoutFromIFD(ifd);
	if (out.layout == HRDngCPixelLayoutCFA) {
		out.cfaPattern = CfaPatternFromIFD_(ifd);
	}
	switch (buffer.fPixelType) {
		case ttByte: out.view.sampleType = HRDngCPixelTypeUInt8; break;
		case ttShort: out.view.sampleType = HRDngCPixelTypeUInt16; break;
		case ttFloat: out.view.sampleType = HRDngCPixelTypeFloat32; break;
		default: out.view.sampleType = HRDngCPixelTypeUInt16; break;
	}
	if (gLogRawChecksum && !out.data.empty()) {
		uint64 hash = fnv1a64_(out.data.data(), out.data.size());
		double mean = meanSampleUInt16_(out);
		std::fprintf(stderr, "[HRDngDecoder] raw checksum ifd=%u hash=0x%016" PRIx64 " mean=%.3f\n",
					 (uint32)ifd.fNewSubFileType, hash, mean);
	}
	return out;
}

static bool IsSubIFD(uint32 parentCode) {
	return parentCode >= tcFirstSubIFD && parentCode <= tcLastSubIFD;
}

static bool IsPreviewIFD(const dng_ifd &ifd) {
	return ifd.fPhotometricInterpretation != piCFA;
}

static bool HasCeedSubIFDTag(dng_stream &stream,
							 const std::vector<IFDEntry> &entries,
							 bool isBigTIFF,
							 bool bigEndian) {
	uint32 value = 0;
	return ReadUInt32Tag(stream, entries, kCeedSubIFDTypeTag, isBigTIFF, bigEndian, value);
}

static HRDngCPixelLayout LayoutFromIFD(const dng_ifd &ifd) {
	if (ifd.fPhotometricInterpretation == piCFA) {
		return HRDngCPixelLayoutCFA;
	}
	if (ifd.fPhotometricInterpretation == piRGB || ifd.fSamplesPerPixel == 3) {
		return HRDngCPixelLayoutRGB;
	}
	return HRDngCPixelLayoutGray;
}

static HRDngCCompression CompressionFromIFD_(const dng_ifd &ifd) {
	switch (ifd.fCompression) {
		case ccJPEG: return HRDngCCompressionLegacyLosslessJPEG;
		case ccDeflate: return HRDngCCompressionDeflate;
		case ccJXL: return HRDngCCompressionJXLLossless;
		case ccUncompressed:
		default: return HRDngCCompressionUncompressed;
	}
}

static std::string CfaPatternFromIFD_(const dng_ifd &ifd) {
	if (ifd.fCFARepeatPatternRows != 2 || ifd.fCFARepeatPatternCols != 2) return {};
	auto toChar = [](uint8 v) -> char {
		if (v == (uint8)colorKeyRed) return 'R';
		if (v == (uint8)colorKeyGreen) return 'G';
		if (v == (uint8)colorKeyBlue) return 'B';
		return '?';
	};
	std::string out;
	out.push_back(toChar(ifd.fCFAPattern[0][0]));
	out.push_back(toChar(ifd.fCFAPattern[0][1]));
	out.push_back(toChar(ifd.fCFAPattern[1][0]));
	out.push_back(toChar(ifd.fCFAPattern[1][1]));
	return out;
}

static HRDngCImageType ReadSubIFDType(dng_stream &stream,
								   const std::vector<IFDEntry> &entries,
								   bool isBigTIFF,
								   bool bigEndian,
								   uint32 &subtype) {
	subtype = 0;
	uint32 typeVal = 0;
	ReadUInt32Tag(stream, entries, kCeedSubIFDSubtypeTag, isBigTIFF, bigEndian, subtype);
	if (!ReadUInt32Tag(stream, entries, kCeedSubIFDTypeTag, isBigTIFF, bigEndian, typeVal)) {
		return HRDngCImageTypeUnknown;
	}
	switch (typeVal) {
		case 1: return HRDngCImageTypeBracketedFrame;
		case 2: return HRDngCImageTypeAccumulation;
		case 3: return HRDngCImageTypeDeveloped;
		case 4: return HRDngCImageTypePreview;
		default: break;
	}
	return HRDngCImageTypeUnknown;
}

// Only reads byte-count tables, never encoded pixels. Handles both TIFF formats
// and either byte order, including tables larger than the SDK's inline cache.
static uint64_t EncodedByteCount_(dng_stream &stream, const dng_ifd &ifd,
		const std::vector<IFDEntry> &entries, bool isBigTIFF, bool bigEndian) {
	const IFDEntry *entry = FindEntry(entries, ifd.fUsesTiles ? tcTileByteCounts : tcStripByteCounts);
	if (!entry || entry->count == 0) return 0;
	uint32 size = TypeSize(entry->type);
	if (entry->type != ttShort && entry->type != ttLong && entry->type != ttLong8) return 0;
	const uint64 length = stream.Length();
	if (entry->count > length / size) ThrowBadFormat("Invalid image byte-count table");
	const uint64 tableSize = entry->count * size;
	if (tableSize > (isBigTIFF ? 8u : 4u) &&
		(entry->valueOffset > length || tableSize > length - entry->valueOffset))
		ThrowBadFormat("Image byte-count table outside file");
	const uint32 inlineSize = isBigTIFF ? 8u : 4u;
	std::array<uint8_t, 8> inlineData{};
	if (tableSize <= inlineSize) WriteValueBytes(entry->valueOffset, inlineData.data(), inlineSize, bigEndian);
	else stream.SetReadPosition(entry->valueOffset);
	uint64 total = 0;
	for (uint64 index = 0; index < entry->count; ++index) {
		std::array<uint8_t, 8> data{};
		if (tableSize <= inlineSize) std::copy_n(inlineData.data() + index * size, size, data.data());
		else stream.Get(data.data(), size);
		uint64 value = 0;
		for (uint32 i = 0; i < size; ++i)
			value = (value << 8) | data[bigEndian ? i : size - 1 - i];
		// A valid frame payload cannot exceed the file; this also guards overflow.
		if (value > length - total) ThrowBadFormat("Invalid image payload byte count");
		total += value;
	}
	return total;
}

static DngFrameProbeInfo MakeFrameProbe_(const dng_ifd &ifd,
										 dng_stream &stream, const std::vector<IFDEntry> &entries,
										 bool isBigTIFF, bool bigEndian,
										 HRDngCFrameRole role,
										 uint32 index,
										 HRDngCImageType imageType,
										 HRDngCImageSubtype imageSubtype) {
	DngFrameProbeInfo frame;
	frame.role = role;
	frame.index = index;
	frame.imageType = imageType;
	frame.imageSubtype = imageSubtype;
	frame.width = ifd.fImageWidth;
	frame.height = ifd.fImageLength;
	frame.rowStrideSamples = ifd.fImageWidth;
	frame.bitsPerSample = ifd.fBitsPerSample[0];
	switch (ifd.PixelType()) {
		case ttByte: frame.sampleType = HRDngCPixelTypeUInt8; break;
		case ttShort: frame.sampleType = HRDngCPixelTypeUInt16; break;
		case ttFloat: frame.sampleType = HRDngCPixelTypeFloat32; break;
		default: frame.sampleType = HRDngCPixelTypeUInt16; break;
	}
	frame.pixelLayout = LayoutFromIFD(ifd);
	frame.compression = CompressionFromIFD_(ifd);
	frame.encodedByteCount = EncodedByteCount_(stream, ifd, entries, isBigTIFF, bigEndian);
	if (frame.pixelLayout == HRDngCPixelLayoutCFA) {
		frame.cfaPattern = CfaPatternFromIFD_(ifd);
	}
	return frame;
}

static void AddProbeMetadata_(DngFrameProbeInfo &frame,
							  dng_stream &stream,
							  const std::vector<IFDEntry> &entries,
							  bool isBigTIFF,
							  bool bigEndian) {
	MetadataDict tiff = ParseTIFFSubset(stream, entries, isBigTIFF, bigEndian);
	const IFDEntry *exifLink = FindEntry(entries, tcExifIFD);
	uint64 exifOffset = exifLink ? exifLink->valueOffset : 0;
	MetadataDict exif = ParseExifSubset(stream, exifOffset, isBigTIFF, bigEndian);
	MetadataDict gps = ParseGPSSubset(stream, entries, isBigTIFF, bigEndian);
	MetadataDict dng = ParseDngSubset(stream, entries, isBigTIFF, bigEndian);
	if (!tiff.empty()) frame.metadata["{TIFF}"] = MetadataValue::MakeDict(std::move(tiff));
	if (!exif.empty()) frame.metadata["{Exif}"] = MetadataValue::MakeDict(std::move(exif));
	if (!gps.empty()) frame.metadata["{GPS}"] = MetadataValue::MakeDict(std::move(gps));
	if (!dng.empty()) frame.metadata["{DNG}"] = MetadataValue::MakeDict(std::move(dng));
}

static DngProbeInfo ProbeInternal(const std::string &path,
								  dng_info_with_offsets &info,
								  dng_host &host,
								  dng_stream &stream,
								  HRDngCProbeOptions options) {
	info.Parse(host, stream);
	info.PostParse(host);

	DngProbeInfo probe;
	bool isBigTIFF = (info.fMagic == magicBigTIFF);
	bool includeFrames = (options & HRDngCProbeOptionIncludeFrames) || (options & HRDngCProbeOptionIncludeMetadata);
	bool includeMetadata = (options & HRDngCProbeOptionIncludeMetadata);

	IFDRecord mainRec{};
	for (const auto &rec : info.records) {
		if (rec.parentCode == 0 && rec.ifd) {
			mainRec = rec;
			break;
		}
	}
	bool mainIsPreview = mainRec.ifd && IsPreviewIFD(*mainRec.ifd);
	if (mainRec.ifd) {
		auto mainEntries = ReadIFDEntries(stream, mainRec.offset, isBigTIFF, info.fBigEndian);
		if (const IFDEntry *e = FindEntry(mainEntries, tcDNGPrivateData)) {
			probe.auxiliaryInfoData = ReadEntryData(stream, *e, isBigTIFF, info.fBigEndian);
		}

		uint32 containerType = 0;
		uint32 containerVersion = 0;
		uint32 captureVariation = 0;
		if (ReadUInt32Tag(stream, mainEntries, kCeedContainerTypeTag, isBigTIFF, info.fBigEndian, containerType)) {
			switch (containerType) {
				case 1: probe.containerType = HRDngCContainerTypeBracket; break;
				case 2: probe.containerType = HRDngCContainerTypeFusion; break;
				case 3: probe.containerType = HRDngCContainerTypeDeveloped; break;
				default: probe.containerType = HRDngCContainerTypeNone; break;
			}
		}
		if (ReadUInt32Tag(stream, mainEntries, kCeedContainerVersionTag, isBigTIFF, info.fBigEndian, containerVersion)) {
			probe.containerVersion = containerVersion;
		}
		if (ReadUInt32Tag(stream, mainEntries, kCeedCaptureVariationTag, isBigTIFF, info.fBigEndian, captureVariation)) {
			probe.captureVariation = (HRDngCCaptureVariation)captureVariation;
		}

		double orientationValue = 0.0;
		if (ReadUnsignedTagValue_(stream, mainEntries, isBigTIFF, info.fBigEndian, tcOrientation, orientationValue)) {
			probe.orientation = NormalizeOrientation_((uint32)orientationValue);
		}

		if (mainIsPreview) {
			probe.hasPreview = true;
			probe.previewWidth = mainRec.ifd->fImageWidth;
			probe.previewHeight = mainRec.ifd->fImageLength;
			if (includeFrames) {
				DngFrameProbeInfo frame = MakeFrameProbe_(*mainRec.ifd, stream, mainEntries, isBigTIFF, info.fBigEndian,
														  HRDngCFrameRolePreview,
														  0,
														  HRDngCImageTypePreview,
														  HRDngCImageSubtypeNone);
				if (includeMetadata) {
					AddProbeMetadata_(frame, stream, mainEntries, isBigTIFF, info.fBigEndian);
				}
				probe.frames.push_back(std::move(frame));
			}
		} else {
			probe.width = mainRec.ifd->fImageWidth;
			probe.height = mainRec.ifd->fImageLength;
			probe.rowStrideSamples = mainRec.ifd->fImageWidth;
			probe.cfaPattern = CfaPatternFromIFD_(*mainRec.ifd);
			switch (mainRec.ifd->PixelType()) {
				case ttByte: probe.sampleType = HRDngCPixelTypeUInt8; break;
				case ttShort: probe.sampleType = HRDngCPixelTypeUInt16; break;
				case ttFloat: probe.sampleType = HRDngCPixelTypeFloat32; break;
				default: probe.sampleType = HRDngCPixelTypeUInt16; break;
			}
			if (includeFrames) {
				HRDngCFrameRole role = probe.containerType == HRDngCContainerTypeBracket ? HRDngCFrameRoleBracket : HRDngCFrameRolePrimary;
				HRDngCImageType imageType = probe.containerType == HRDngCContainerTypeBracket ? HRDngCImageTypeBracketedFrame : HRDngCImageTypeUnknown;
				DngFrameProbeInfo frame = MakeFrameProbe_(*mainRec.ifd, stream, mainEntries, isBigTIFF, info.fBigEndian, role, 0, imageType, HRDngCImageSubtypeNone);
				if (includeMetadata) {
					AddProbeMetadata_(frame, stream, mainEntries, isBigTIFF, info.fBigEndian);
				}
				probe.frames.push_back(std::move(frame));
			}
		}
	}

	bool previewFound = mainIsPreview;
	bool primaryFrameFound = !mainIsPreview;
	uint32 bracketFrameIndex = (probe.containerType == HRDngCContainerTypeBracket && !mainIsPreview) ? 1 : 0;
	uint32 processedFrameIndex = 0;
	uint32 previewFrameIndex = mainIsPreview ? 1 : 0;
	for (const auto &rec : info.records) {
		if (!IsSubIFD(rec.parentCode) || !rec.ifd) continue;
		auto entries = ReadIFDEntries(stream, rec.offset, isBigTIFF, info.fBigEndian);
		uint32 subtype = 0;
		HRDngCImageType subType = ReadSubIFDType(stream, entries, isBigTIFF, info.fBigEndian, subtype);
		bool hasCeedType = HasCeedSubIFDTag(stream, entries, isBigTIFF, info.fBigEndian);
		bool isPreview = (subType == HRDngCImageTypePreview) ||
						  (!hasCeedType && IsPreviewIFD(*rec.ifd));
		if (isPreview) {
			if (!previewFound) {
				previewFound = true;
				probe.hasPreview = true;
				probe.previewWidth = rec.ifd->fImageWidth;
				probe.previewHeight = rec.ifd->fImageLength;
			}
			if (includeFrames) {
				probe.frames.push_back(MakeFrameProbe_(*rec.ifd, stream, entries, isBigTIFF, info.fBigEndian,
													   HRDngCFrameRolePreview,
													   previewFrameIndex++,
													   HRDngCImageTypePreview,
													   HRDngCImageSubtypeNone));
			}
		} else if (mainIsPreview && !primaryFrameFound) {
			primaryFrameFound = true;
			probe.width = rec.ifd->fImageWidth;
			probe.height = rec.ifd->fImageLength;
			probe.rowStrideSamples = rec.ifd->fImageWidth;
			probe.cfaPattern = CfaPatternFromIFD_(*rec.ifd);
			switch (rec.ifd->PixelType()) {
				case ttByte: probe.sampleType = HRDngCPixelTypeUInt8; break;
				case ttShort: probe.sampleType = HRDngCPixelTypeUInt16; break;
				case ttFloat: probe.sampleType = HRDngCPixelTypeFloat32; break;
				default: probe.sampleType = HRDngCPixelTypeUInt16; break;
			}
			if (probe.containerType == HRDngCContainerTypeBracket) {
				probe.bracketedCount += 1;
			}
			if (includeFrames) {
				HRDngCFrameRole role = probe.containerType == HRDngCContainerTypeBracket ? HRDngCFrameRoleBracket : HRDngCFrameRolePrimary;
				HRDngCImageType type = probe.containerType == HRDngCContainerTypeBracket ? HRDngCImageTypeBracketedFrame : HRDngCImageTypeUnknown;
				uint32 index = probe.containerType == HRDngCContainerTypeBracket ? bracketFrameIndex++ : 0;
				DngFrameProbeInfo frame = MakeFrameProbe_(*rec.ifd, stream, entries, isBigTIFF, info.fBigEndian, role, index, type, (HRDngCImageSubtype)subtype);
				if (includeMetadata) {
					AddProbeMetadata_(frame, stream, entries, isBigTIFF, info.fBigEndian);
				}
				probe.frames.push_back(std::move(frame));
			}
		} else if (subType == HRDngCImageTypeBracketedFrame) {
			probe.bracketedCount += 1;
			if (includeFrames) {
				DngFrameProbeInfo frame = MakeFrameProbe_(*rec.ifd, stream, entries, isBigTIFF, info.fBigEndian,
														  HRDngCFrameRoleBracket,
														  bracketFrameIndex++,
														  HRDngCImageTypeBracketedFrame,
														  (HRDngCImageSubtype)subtype);
				if (includeMetadata) {
					AddProbeMetadata_(frame, stream, entries, isBigTIFF, info.fBigEndian);
				}
				probe.frames.push_back(std::move(frame));
			}
		} else if (subType == HRDngCImageTypeAccumulation || subType == HRDngCImageTypeDeveloped) {
			probe.processedCount += 1;
			if (includeFrames) {
				probe.frames.push_back(MakeFrameProbe_(*rec.ifd, stream, entries, isBigTIFF, info.fBigEndian,
													   HRDngCFrameRoleProcessed,
													   processedFrameIndex++,
													   subType,
													   (HRDngCImageSubtype)subtype));
			}
		} else {
			if (probe.containerType == HRDngCContainerTypeBracket) {
				probe.bracketedCount += 1;
				if (includeFrames) {
					DngFrameProbeInfo frame = MakeFrameProbe_(*rec.ifd, stream, entries, isBigTIFF, info.fBigEndian,
															  HRDngCFrameRoleBracket,
															  bracketFrameIndex++,
															  HRDngCImageTypeBracketedFrame,
															  HRDngCImageSubtypeNone);
					if (includeMetadata) {
						AddProbeMetadata_(frame, stream, entries, isBigTIFF, info.fBigEndian);
					}
					probe.frames.push_back(std::move(frame));
				}
			} else if (probe.containerType == HRDngCContainerTypeFusion ||
					   probe.containerType == HRDngCContainerTypeDeveloped) {
				probe.processedCount += 1;
				if (includeFrames) {
					probe.frames.push_back(MakeFrameProbe_(*rec.ifd, stream, entries, isBigTIFF, info.fBigEndian,
														   HRDngCFrameRoleProcessed,
														   processedFrameIndex++,
														   HRDngCImageTypeUnknown,
														   HRDngCImageSubtypeNone));
				}
			} else {
				probe.bracketedCount += 1;
				if (includeFrames) {
					DngFrameProbeInfo frame = MakeFrameProbe_(*rec.ifd, stream, entries, isBigTIFF, info.fBigEndian,
															  HRDngCFrameRoleBracket,
															  bracketFrameIndex++,
															  HRDngCImageTypeBracketedFrame,
															  HRDngCImageSubtypeNone);
					if (includeMetadata) {
						AddProbeMetadata_(frame, stream, entries, isBigTIFF, info.fBigEndian);
					}
					probe.frames.push_back(std::move(frame));
				}
			}
		}
	}

	return probe;
}

} // namespace

DngProbeInfo DngDecoder::ProbeStream(dng_stream &stream, HRDngCProbeOptions options) {
	dng_host host;
	dng_info_with_offsets info;
	stream.SetReadPosition(0);
	return ProbeInternal("", info, host, stream, options);
}

DngProbeInfo DngDecoder::Probe(const std::string &path, HRDngCProbeOptions options) {
	dng_file_stream stream(path.c_str(), false);
	return ProbeStream(stream, options);
}

DngProbeInfo DngDecoder::ProbeData(DngDataView data, HRDngCProbeOptions options) {
	DngDataViewStream stream(data);
	return ProbeStream(stream, options);
}

void DngDecoder::SetLogRawChecksum(bool enabled) {
	gLogRawChecksum = enabled;
}

bool DngDecoder::LogRawChecksumEnabled() {
	return gLogRawChecksum;
}

bool DngDecoder::DecodePreviewStream(dng_stream &stream, DngImageData &outPreview) {
	dng_host host;
	dng_info_with_offsets info;
	stream.SetReadPosition(0);
	ProbeInternal("", info, host, stream, (HRDngCProbeOptions)0);

	for (const auto &rec : info.records) {
		if (rec.parentCode == 0 && rec.ifd && IsPreviewIFD(*rec.ifd)) {
			outPreview = ReadImage(host, stream, *rec.ifd);
			return true;
		}
	}
	for (const auto &rec : info.records) {
		if (IsSubIFD(rec.parentCode) && rec.ifd && IsPreviewIFD(*rec.ifd)) {
			outPreview = ReadImage(host, stream, *rec.ifd);
			return true;
		}
	}
	return false;
}

bool DngDecoder::DecodePreview(const std::string &path, DngImageData &outPreview) {
	dng_file_stream stream(path.c_str(), false);
	return DecodePreviewStream(stream, outPreview);
}

bool DngDecoder::DecodePreviewData(DngDataView data, DngImageData &outPreview) {
	DngDataViewStream stream(data);
	return DecodePreviewStream(stream, outPreview);
}

DngDecodeResult DngDecoder::DecodeBracketContainer(const std::string &path, bool includePreview) {
	struct Sink : public DngFrameSink {
		DngDecodeResult result;
		void OnContainer(HRDngCContainerType type, uint32_t version, HRDngCCaptureVariation captureVariation) override {
			result.containerType = type;
			result.containerVersion = version;
			result.captureVariation = captureVariation;
		}
		void OnPrimary(const DngFrameData &frame) override {
			result.primary = frame;
		}
		void OnBracketed(const DngFrameData &frame, uint32_t index) override {
			if (result.bracketed.size() <= index) result.bracketed.resize(index + 1);
			result.bracketed[index] = frame;
		}
		void OnProcessed(const DngProcessedFrameData &, uint32_t) override {}
		void OnPreview(const DngImageData &preview) override {
			result.hasPreview = true;
			result.preview = preview;
		}
	} sink;

	DecodeBracketContainerWithSink(path, includePreview, sink);
	return sink.result;
}

DngDecodeResult DngDecoder::DecodeBracketContainerData(DngDataView data, bool includePreview) {
	struct Sink : public DngFrameSink {
		DngDecodeResult result;
		void OnContainer(HRDngCContainerType type, uint32_t version, HRDngCCaptureVariation captureVariation) override {
			result.containerType = type;
			result.containerVersion = version;
			result.captureVariation = captureVariation;
		}
		void OnPrimary(const DngFrameData &frame) override {
			result.primary = frame;
		}
		void OnBracketed(const DngFrameData &frame, uint32_t index) override {
			if (result.bracketed.size() <= index) result.bracketed.resize(index + 1);
			result.bracketed[index] = frame;
		}
		void OnProcessed(const DngProcessedFrameData &, uint32_t) override {}
		void OnPreview(const DngImageData &preview) override {
			result.hasPreview = true;
			result.preview = preview;
		}
	} sink;

	DecodeBracketContainerWithSinkData(data, includePreview, sink);
	return sink.result;
}

DngDecodeResult DngDecoder::DecodeStandardContainer(const std::string &path, bool includePreview) {
	struct Sink : public DngFrameSink {
		DngDecodeResult result;
		void OnContainer(HRDngCContainerType type, uint32_t version, HRDngCCaptureVariation captureVariation) override {
			result.containerType = type;
			result.containerVersion = version;
			result.captureVariation = captureVariation;
		}
		void OnPrimary(const DngFrameData &frame) override {
			result.primary = frame;
		}
		void OnBracketed(const DngFrameData &, uint32_t) override {}
		void OnProcessed(const DngProcessedFrameData &frame, uint32_t index) override {
			if (result.processed.size() <= index) result.processed.resize(index + 1);
			result.processed[index] = frame;
		}
		void OnPreview(const DngImageData &preview) override {
			result.hasPreview = true;
			result.preview = preview;
		}
	} sink;

	DecodeStandardContainerWithSink(path, includePreview, sink);
	return sink.result;
}

DngDecodeResult DngDecoder::DecodeStandardContainerData(DngDataView data, bool includePreview) {
	struct Sink : public DngFrameSink {
		DngDecodeResult result;
		void OnContainer(HRDngCContainerType type, uint32_t version, HRDngCCaptureVariation captureVariation) override {
			result.containerType = type;
			result.containerVersion = version;
			result.captureVariation = captureVariation;
		}
		void OnPrimary(const DngFrameData &frame) override {
			result.primary = frame;
		}
		void OnBracketed(const DngFrameData &, uint32_t) override {}
		void OnProcessed(const DngProcessedFrameData &frame, uint32_t index) override {
			if (result.processed.size() <= index) result.processed.resize(index + 1);
			result.processed[index] = frame;
		}
		void OnPreview(const DngImageData &preview) override {
			result.hasPreview = true;
			result.preview = preview;
		}
	} sink;

	DecodeStandardContainerWithSinkData(data, includePreview, sink);
	return sink.result;
}

void DngDecoder::DecodeBracketContainerWithSink(const std::string &path, bool includePreview, DngFrameSink &sink) {
	dng_file_stream stream(path.c_str(), false);
	DecodeBracketContainerWithSinkStream(stream, includePreview, sink);
}

void DngDecoder::DecodeStandardContainerWithSink(const std::string &path, bool includePreview, DngFrameSink &sink) {
	dng_file_stream stream(path.c_str(), false);
	DecodeStandardContainerWithSinkStream(stream, includePreview, sink);
}

void DngDecoder::DecodeWithSink(const std::string &path, bool includePreview, DngFrameSink &sink) {
	dng_file_stream stream(path.c_str(), false);
	DecodeWithSinkStream(stream, includePreview, sink);
}

void DngDecoder::DecodeBracketContainerWithSinkData(DngDataView data, bool includePreview, DngFrameSink &sink) {
	DngDataViewStream stream(data);
	DecodeBracketContainerWithSinkStream(stream, includePreview, sink);
}

void DngDecoder::DecodeStandardContainerWithSinkData(DngDataView data, bool includePreview, DngFrameSink &sink) {
	DngDataViewStream stream(data);
	DecodeStandardContainerWithSinkStream(stream, includePreview, sink);
}

void DngDecoder::DecodeWithSinkData(DngDataView data, bool includePreview, DngFrameSink &sink) {
	DngDataViewStream stream(data);
	DecodeWithSinkStream(stream, includePreview, sink);
}

void DngDecoder::DecodeBracketContainerWithSinkStream(dng_stream &stream, bool includePreview, DngFrameSink &sink) {
	DngProbeInfo info = ProbeStream(stream);
	if (info.containerType != HRDngCContainerTypeBracket) {
		throw std::runtime_error("Not a Bracket container.");
	}
	DecodeWithSinkStream(stream, includePreview, sink);
}

void DngDecoder::DecodeStandardContainerWithSinkStream(dng_stream &stream, bool includePreview, DngFrameSink &sink) {
	DngProbeInfo info = ProbeStream(stream);
	if (info.containerType == HRDngCContainerTypeBracket) {
		throw std::runtime_error("Bracket container requires bracket decode.");
	}
	DecodeWithSinkStream(stream, includePreview, sink);
}

void DngDecoder::DecodeWithSinkStream(dng_stream &stream, bool includePreview, DngFrameSink &sink) {
	dng_host host;
	dng_info_with_offsets info;

	stream.SetReadPosition(0);
	auto probe = ProbeInternal("", info, host, stream, (HRDngCProbeOptions)0);
	(void)probe;

	bool isBigTIFF = (info.fMagic == magicBigTIFF);
	stream.SetBigEndian(info.fBigEndian);

	IFDRecord mainRec{};
	for (const auto &rec : info.records) {
		if (rec.parentCode == 0 && rec.ifd) {
			mainRec = rec;
			break;
		}
	}
	if (!mainRec.ifd) {
		throw std::runtime_error("Main IFD not found.");
	}
	bool mainIsPreview = IsPreviewIFD(*mainRec.ifd);

	auto mainEntries = ReadIFDEntries(stream, mainRec.offset, isBigTIFF, info.fBigEndian);
	uint32 containerType = 0;
	uint32 containerVersion = 0;
	uint32 captureVariation = 0;
	HRDngCContainerType container = HRDngCContainerTypeNone;
	if (ReadUInt32Tag(stream, mainEntries, kCeedContainerTypeTag, isBigTIFF, info.fBigEndian, containerType)) {
		switch (containerType) {
			case 1: container = HRDngCContainerTypeBracket; break;
			case 2: container = HRDngCContainerTypeFusion; break;
			case 3: container = HRDngCContainerTypeDeveloped; break;
			default: container = HRDngCContainerTypeNone; break;
		}
	}
	if (ReadUInt32Tag(stream, mainEntries, kCeedContainerVersionTag, isBigTIFF, info.fBigEndian, containerVersion)) {
		// version read
	}
	ReadUInt32Tag(stream, mainEntries, kCeedCaptureVariationTag, isBigTIFF, info.fBigEndian, captureVariation);
	sink.OnContainer(container, containerVersion, (HRDngCCaptureVariation)captureVariation);
	const IFDEntry *exifLink = FindEntry(mainEntries, tcExifIFD);
	uint64 exifOffset = exifLink ? exifLink->valueOffset : 0;

	bool primaryEmitted = false;
	if (mainIsPreview) {
		if (includePreview) {
			sink.OnPreview(ReadImage(host, stream, *mainRec.ifd));
		}
	} else {
		DngFrameData primary;
		primary.image = ReadImage(host, stream, *mainRec.ifd);

		MetadataDict tiffDict = ParseTIFFSubset(stream, mainEntries, isBigTIFF, info.fBigEndian);
		MetadataDict exifDict = ParseExifSubset(stream, exifOffset, isBigTIFF, info.fBigEndian);
		MetadataDict gpsDict = ParseGPSSubset(stream, mainEntries, isBigTIFF, info.fBigEndian);
		MetadataDict dngDict = ParseDngSubset(stream, mainEntries, isBigTIFF, info.fBigEndian);
		if (!tiffDict.empty()) primary.metadata["{TIFF}"] = MetadataValue::MakeDict(std::move(tiffDict));
		if (!exifDict.empty()) primary.metadata["{Exif}"] = MetadataValue::MakeDict(std::move(exifDict));
		if (!gpsDict.empty()) primary.metadata["{GPS}"] = MetadataValue::MakeDict(std::move(gpsDict));
		if (!dngDict.empty()) primary.metadata["{DNG}"] = MetadataValue::MakeDict(std::move(dngDict));

		sink.OnPrimary(primary);
		primaryEmitted = true;
	}

	uint32 bracketIndex = 0;
	uint32 processedIndex = 0;
	for (const auto &rec : info.records) {
		if (!IsSubIFD(rec.parentCode) || !rec.ifd) continue;

		auto entries = ReadIFDEntries(stream, rec.offset, isBigTIFF, info.fBigEndian);
		uint32 subtype = 0;
		HRDngCImageType subType = ReadSubIFDType(stream, entries, isBigTIFF, info.fBigEndian, subtype);
		bool hasCeedType = HasCeedSubIFDTag(stream, entries, isBigTIFF, info.fBigEndian);
		bool isPreview = (subType == HRDngCImageTypePreview) ||
						 (!hasCeedType && IsPreviewIFD(*rec.ifd));
		if (isPreview) {
			if (includePreview) {
				sink.OnPreview(ReadImage(host, stream, *rec.ifd));
			}
			continue;
		}

		const IFDEntry *subExifLink = FindEntry(entries, tcExifIFD);
		uint64 subExifOffset = subExifLink ? subExifLink->valueOffset : 0;
		if (mainIsPreview && !primaryEmitted) {
			DngFrameData frame;
			frame.image = ReadImage(host, stream, *rec.ifd);
			MetadataDict tiff = ParseTIFFSubset(stream, entries, isBigTIFF, info.fBigEndian);
			MetadataDict exif = ParseExifSubset(stream, subExifOffset, isBigTIFF, info.fBigEndian);
			MetadataDict gps = ParseGPSSubset(stream, entries, isBigTIFF, info.fBigEndian);
			MetadataDict dng = ParseDngSubset(stream, entries, isBigTIFF, info.fBigEndian);
			if (!tiff.empty()) frame.metadata["{TIFF}"] = MetadataValue::MakeDict(std::move(tiff));
			if (!exif.empty()) frame.metadata["{Exif}"] = MetadataValue::MakeDict(std::move(exif));
			if (!gps.empty()) frame.metadata["{GPS}"] = MetadataValue::MakeDict(std::move(gps));
			if (!dng.empty()) frame.metadata["{DNG}"] = MetadataValue::MakeDict(std::move(dng));
			sink.OnPrimary(frame);
			if (container == HRDngCContainerTypeBracket) {
				sink.OnBracketed(frame, bracketIndex++);
			}
			primaryEmitted = true;
			continue;
		}

		if (subType == HRDngCImageTypeBracketedFrame) {
			DngFrameData frame;
			frame.image = ReadImage(host, stream, *rec.ifd);
			MetadataDict tiff = ParseTIFFSubset(stream, entries, isBigTIFF, info.fBigEndian);
			MetadataDict exif = ParseExifSubset(stream, subExifOffset, isBigTIFF, info.fBigEndian);
			MetadataDict gps = ParseGPSSubset(stream, entries, isBigTIFF, info.fBigEndian);
			MetadataDict dng = ParseDngSubset(stream, entries, isBigTIFF, info.fBigEndian);
			if (!tiff.empty()) frame.metadata["{TIFF}"] = MetadataValue::MakeDict(std::move(tiff));
			if (!exif.empty()) frame.metadata["{Exif}"] = MetadataValue::MakeDict(std::move(exif));
			if (!gps.empty()) frame.metadata["{GPS}"] = MetadataValue::MakeDict(std::move(gps));
			if (!dng.empty()) frame.metadata["{DNG}"] = MetadataValue::MakeDict(std::move(dng));
			sink.OnBracketed(frame, bracketIndex++);
		} else if (subType == HRDngCImageTypeAccumulation || subType == HRDngCImageTypeDeveloped) {
			DngProcessedFrameData frame;
			frame.image = ReadImage(host, stream, *rec.ifd);
			frame.type = subType;
			frame.subtype = (HRDngCImageSubtype)subtype;
			frame.layout = LayoutFromIFD(*rec.ifd);
			sink.OnProcessed(frame, processedIndex++);
		} else {
			if (container == HRDngCContainerTypeBracket) {
				DngFrameData frame;
				frame.image = ReadImage(host, stream, *rec.ifd);
				MetadataDict tiff = ParseTIFFSubset(stream, entries, isBigTIFF, info.fBigEndian);
				MetadataDict exif = ParseExifSubset(stream, subExifOffset, isBigTIFF, info.fBigEndian);
				MetadataDict gps = ParseGPSSubset(stream, entries, isBigTIFF, info.fBigEndian);
				MetadataDict dng = ParseDngSubset(stream, entries, isBigTIFF, info.fBigEndian);
				if (!tiff.empty()) frame.metadata["{TIFF}"] = MetadataValue::MakeDict(std::move(tiff));
				if (!exif.empty()) frame.metadata["{Exif}"] = MetadataValue::MakeDict(std::move(exif));
				if (!gps.empty()) frame.metadata["{GPS}"] = MetadataValue::MakeDict(std::move(gps));
				if (!dng.empty()) frame.metadata["{DNG}"] = MetadataValue::MakeDict(std::move(dng));
				sink.OnBracketed(frame, bracketIndex++);
			} else {
				DngProcessedFrameData frame;
				frame.image = ReadImage(host, stream, *rec.ifd);
				frame.type = HRDngCImageTypeUnknown;
				frame.subtype = HRDngCImageSubtypeNone;
				frame.layout = LayoutFromIFD(*rec.ifd);
				sink.OnProcessed(frame, processedIndex++);
			}
		}
	}
}
