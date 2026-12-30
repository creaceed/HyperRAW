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

#include "DngGainMap.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

constexpr uint32_t kGainMapOpcodeID = 9;
constexpr uint32_t kGainMapOpcodeVersion = 0x01030000; // DNG 1.3.0.0
constexpr uint32_t kOpcodeHeaderSize = 16;
constexpr uint32_t kGainMapFixedPayloadSize = 76;
constexpr uint32_t kGainMapMaxEntries = 1u << 28;

static uint32_t readU32_(const uint8_t *p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
		   ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t readU64_(const uint8_t *p) {
	return ((uint64_t)readU32_(p) << 32) | (uint64_t)readU32_(p + 4);
}

static uint32_t readU32LE_(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
		   ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void writeU32_(std::vector<uint8_t> &out, uint32_t value) {
	out.push_back((uint8_t)(value >> 24));
	out.push_back((uint8_t)(value >> 16));
	out.push_back((uint8_t)(value >> 8));
	out.push_back((uint8_t)value);
}

static void writeF64_(std::vector<uint8_t> &out, double value) {
	uint64_t bits = 0;
	static_assert(sizeof(bits) == sizeof(value), "unexpected double size");
	std::memcpy(&bits, &value, sizeof(bits));
	writeU32_(out, (uint32_t)(bits >> 32));
	writeU32_(out, (uint32_t)bits);
}

static void writeF32_(std::vector<uint8_t> &out, float value) {
	uint32_t bits = 0;
	std::memcpy(&bits, &value, sizeof(bits));
	writeU32_(out, bits);
}

static void writeF32LE_(std::vector<uint8_t> &out, float value) {
	uint32_t bits = 0;
	std::memcpy(&bits, &value, sizeof(bits));
	out.push_back((uint8_t)bits);
	out.push_back((uint8_t)(bits >> 8));
	out.push_back((uint8_t)(bits >> 16));
	out.push_back((uint8_t)(bits >> 24));
}

static double readF64_(const uint8_t *p) {
	uint64_t bits = readU64_(p);
	double value = 0.0;
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

static float readF32_(const uint8_t *p) {
	uint32_t bits = readU32_(p);
	float value = 0.0f;
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

static float readF32LE_(const uint8_t *p) {
	uint32_t bits = readU32LE_(p);
	float value = 0.0f;
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

static bool checkedEntryCount_(uint32_t pointsV, uint32_t pointsH,
							   uint32_t planes, size_t &count) {
	if (pointsV == 0 || pointsH == 0 || planes == 0) return false;
	if (pointsV > kGainMapMaxEntries || pointsH > kGainMapMaxEntries ||
		planes > kGainMapMaxEntries) {
		return false;
	}
	uint64_t total = (uint64_t)pointsV;
	if (total > kGainMapMaxEntries / pointsH) return false;
	total *= pointsH;
	if (total > kGainMapMaxEntries / planes) return false;
	total *= planes;
	if (total == 0) return false;
	count = (size_t)total;
	return true;
}

static const MetadataValue *findField_(const MetadataDict &dict,
									   std::initializer_list<const char *> keys) {
	for (const char *key : keys) {
		auto it = dict.find(key);
		if (it != dict.end()) return &it->second;
	}
	return nullptr;
}

static bool numberField_(const MetadataDict &dict,
						 std::initializer_list<const char *> keys,
						 double &out,
						 bool &present,
						 const char *label,
						 std::string &error) {
	present = false;
	const MetadataValue *value = findField_(dict, keys);
	if (!value) return true;
	if (value->type != MetadataValue::Type::Number) {
		error = std::string(label) + " must be a number";
		return false;
	}
	if (!std::isfinite(value->number)) {
		error = std::string(label) + " must be finite";
		return false;
	}
	out = value->number;
	present = true;
	return true;
}

static bool uintField_(const MetadataDict &dict,
					   std::initializer_list<const char *> keys,
					   uint32_t &out,
					   bool &present,
					   const char *label,
					   std::string &error) {
	double value = 0.0;
	if (!numberField_(dict, keys, value, present, label, error)) return false;
	if (!present) return true;
	if (value < 0.0 || value > (double)std::numeric_limits<uint32_t>::max() ||
		std::trunc(value) != value) {
		error = std::string(label) + " must be an unsigned integer";
		return false;
	}
	out = (uint32_t)value;
	return true;
}

static bool int32Field_(const MetadataDict &dict,
						std::initializer_list<const char *> keys,
						int32_t &out,
						bool required,
						const char *label,
						std::string &error) {
	double value = 0.0;
	bool present = false;
	if (!numberField_(dict, keys, value, present, label, error)) return false;
	if (!present) {
		if (required) {
			error = std::string("missing ") + label;
			return false;
		}
		return true;
	}
	if (value < (double)std::numeric_limits<int32_t>::min() ||
		value > (double)std::numeric_limits<int32_t>::max() ||
		std::trunc(value) != value) {
		error = std::string(label) + " must be a signed 32-bit integer";
		return false;
	}
	out = (int32_t)value;
	return true;
}

static bool dataField_(const MetadataDict &dict,
					   std::initializer_list<const char *> keys,
					   std::vector<uint8_t> &out,
					   const char *label,
					   std::string &error) {
	const MetadataValue *value = findField_(dict, keys);
	if (!value) {
		error = std::string("missing ") + label;
		return false;
	}
	if (value->type == MetadataValue::Type::Data) {
		out = value->data;
	} else if (value->type == MetadataValue::Type::Array) {
		out.clear();
		out.reserve(value->array.size());
		for (const MetadataValue &entry : value->array) {
			if (entry.type != MetadataValue::Type::Number ||
				!std::isfinite(entry.number) ||
				entry.number < 0.0 || entry.number > 255.0) {
				error = std::string(label) + " array must contain byte values";
				return false;
			}
			out.push_back((uint8_t)std::llround(entry.number));
		}
	} else {
		error = std::string(label) + " must be data";
		return false;
	}
	if (out.empty()) {
		error = std::string(label) + " is empty";
		return false;
	}
	return true;
}

static bool parseGainMapDict_(const MetadataDict &dict,
							  DngGainMapRecord &record,
							  std::string &error) {
	if (!int32Field_(dict, {"left", "Left"}, record.left, true, "GainMap.left", error)) return false;
	if (!int32Field_(dict, {"top", "Top"}, record.top, true, "GainMap.top", error)) return false;
	if (!int32Field_(dict, {"right", "Right"}, record.right, true, "GainMap.right", error)) return false;
	if (!int32Field_(dict, {"bottom", "Bottom"}, record.bottom, true, "GainMap.bottom", error)) return false;
	if (record.right <= record.left || record.bottom <= record.top) {
		error = "GainMap region must have positive width and height";
		return false;
	}

	bool hasField = false;
	if (!uintField_(dict, {"mapsPointsH", "MapPointsH"}, record.mapPointsH, hasField, "GainMap.mapsPointsH", error)) return false;
	if (!uintField_(dict, {"mapsPointsV", "MapPointsV"}, record.mapPointsV, hasField, "GainMap.mapsPointsV", error)) return false;
	if (record.mapPointsH == 0 || record.mapPointsV == 0) {
		error = "GainMap point counts must be greater than zero";
		return false;
	}

	uint32_t listNumber = 3;
	bool hasList = false;
	if (!uintField_(dict, {"opcodeList", "OpcodeList"}, listNumber, hasList, "GainMap.opcodeList", error)) return false;
	if (hasList && listNumber != 2 && listNumber != 3) {
		error = "GainMap.opcodeList must be 2 or 3";
		return false;
	}
	record.opcodeList = listNumber;

	if (!uintField_(dict, {"opcodeFlags", "OpcodeFlags"}, record.flags, hasField, "GainMap.opcodeFlags", error)) return false;
	if (!uintField_(dict, {"plane", "Plane"}, record.plane, hasField, "GainMap.plane", error)) return false;
	if (!uintField_(dict, {"planes", "Planes"}, record.planes, hasField, "GainMap.planes", error)) return false;
	if (!uintField_(dict, {"rowPitch", "RowPitch"}, record.rowPitch, hasField, "GainMap.rowPitch", error)) return false;
	if (!uintField_(dict, {"colPitch", "ColPitch"}, record.colPitch, hasField, "GainMap.colPitch", error)) return false;
	if (record.planes == 0) {
		error = "GainMap.planes must be greater than zero";
		return false;
	}
	if (record.rowPitch == 0 || record.colPitch == 0) {
		error = "GainMap rowPitch and colPitch must be greater than zero";
		return false;
	}

	bool hasSpacingH = false;
	bool hasSpacingV = false;
	bool hasOriginH = false;
	bool hasOriginV = false;
	if (!numberField_(dict, {"mapsSpacingH", "MapSpacingH"}, record.spacingH, hasSpacingH, "GainMap.mapsSpacingH", error)) return false;
	if (!numberField_(dict, {"mapsSpacingV", "MapSpacingV"}, record.spacingV, hasSpacingV, "GainMap.mapsSpacingV", error)) return false;
	if (!numberField_(dict, {"mapOriginH", "MapOriginH"}, record.originH, hasOriginH, "GainMap.mapOriginH", error)) return false;
	if (!numberField_(dict, {"mapOriginV", "MapOriginV"}, record.originV, hasOriginV, "GainMap.mapOriginV", error)) return false;

	if (record.mapPointsH == 1) {
		if (!hasSpacingH || record.spacingH <= 0.0) record.spacingH = 1.0;
		if (!hasOriginH) record.originH = 0.0;
	} else if (!hasSpacingH || record.spacingH <= 0.0) {
		error = "GainMap.mapsSpacingH must be greater than zero";
		return false;
	}
	if (record.mapPointsV == 1) {
		if (!hasSpacingV || record.spacingV <= 0.0) record.spacingV = 1.0;
		if (!hasOriginV) record.originV = 0.0;
	} else if (!hasSpacingV || record.spacingV <= 0.0) {
		error = "GainMap.mapsSpacingV must be greater than zero";
		return false;
	}

	std::vector<uint8_t> gainData;
	if (!dataField_(dict, {"gainData", "GainData"}, gainData, "GainMap.gainData", error)) return false;
	if (gainData.size() % 4 != 0) {
		error = "GainMap.gainData size must be a multiple of 4";
		return false;
	}

	uint64_t gainCount = gainData.size() / 4;
	size_t pointCount = 0;
	if (!checkedEntryCount_(record.mapPointsV, record.mapPointsH, 1, pointCount) ||
		gainCount % pointCount != 0) {
		error = "GainMap.gainData size does not match the point grid";
		return false;
	}
	uint64_t inferredPlanes64 = gainCount / pointCount;
	if (inferredPlanes64 == 0 ||
		inferredPlanes64 > (uint64_t)std::numeric_limits<uint32_t>::max()) {
		error = "GainMap.gainData has an unsupported plane count";
		return false;
	}
	uint32_t inferredPlanes = (uint32_t)inferredPlanes64;
	uint32_t mapPlanes = inferredPlanes;
	if (!uintField_(dict, {"mapPlanes", "MapPlanes"}, mapPlanes, hasField, "GainMap.mapPlanes", error)) return false;
	if (hasField && mapPlanes != inferredPlanes) {
		error = "GainMap.mapPlanes does not match gainData size";
		return false;
	}
	if (mapPlanes == 0) {
		error = "GainMap.mapPlanes must be greater than zero";
		return false;
	}
	size_t totalEntries = 0;
	if (!checkedEntryCount_(record.mapPointsV, record.mapPointsH, mapPlanes, totalEntries) ||
		(uint64_t)totalEntries != gainCount) {
		error = "GainMap.gainData is too large";
		return false;
	}
	record.mapPlanes = mapPlanes;

	record.gains.reserve((size_t)gainCount);
	for (size_t i = 0; i < (size_t)gainCount; ++i) {
		float gain = readF32LE_(&gainData[i * 4]);
		if (!std::isfinite(gain)) {
			error = "GainMap.gainData contains a non-finite value";
			return false;
		}
		record.gains.push_back(gain);
	}
	return true;
}

static void appendOpcode_(const DngGainMapRecord &record, std::vector<uint8_t> &out) {
	size_t entryCount = 0;
	if (!checkedEntryCount_(record.mapPointsV, record.mapPointsH,
							record.mapPlanes, entryCount)) {
		throw std::runtime_error("Invalid GainMap entry count.");
	}
	uint64_t payloadSize = (uint64_t)kGainMapFixedPayloadSize + (uint64_t)entryCount * 4;
	if (payloadSize > (uint64_t)std::numeric_limits<uint32_t>::max()) {
		throw std::runtime_error("GainMap payload is too large.");
	}

	writeU32_(out, kGainMapOpcodeID);
	writeU32_(out, kGainMapOpcodeVersion);
	writeU32_(out, record.flags);
	writeU32_(out, (uint32_t)payloadSize);
	writeU32_(out, (uint32_t)record.top);
	writeU32_(out, (uint32_t)record.left);
	writeU32_(out, (uint32_t)record.bottom);
	writeU32_(out, (uint32_t)record.right);
	writeU32_(out, record.plane);
	writeU32_(out, record.planes);
	writeU32_(out, record.rowPitch);
	writeU32_(out, record.colPitch);
	writeU32_(out, record.mapPointsV);
	writeU32_(out, record.mapPointsH);
	writeF64_(out, record.spacingV);
	writeF64_(out, record.spacingH);
	writeF64_(out, record.originV);
	writeF64_(out, record.originH);
	writeU32_(out, record.mapPlanes);
	for (float gain : record.gains) {
		writeF32_(out, gain);
	}
}

struct OpcodeBlock {
	uint32_t id = 0;
	size_t offset = 0;
	size_t size = 0;
};

static bool parseOpcodeBlocks_(const std::vector<uint8_t> &list,
							   std::vector<OpcodeBlock> &blocks,
							   std::string &error) {
	blocks.clear();
	if (list.empty()) return true;
	if (list.size() < 4) {
		error = "opcode list is shorter than its count field";
		return false;
	}
	uint32_t count = readU32_(list.data());
	size_t offset = 4;
	for (uint32_t i = 0; i < count; ++i) {
		if (offset > list.size() || list.size() - offset < kOpcodeHeaderSize) {
			error = "opcode list is truncated";
			return false;
		}
		uint32_t id = readU32_(list.data() + offset);
		uint32_t size = readU32_(list.data() + offset + 12);
		size_t payloadOffset = offset + kOpcodeHeaderSize;
		if (size > list.size() - payloadOffset) {
			error = "opcode payload is truncated";
			return false;
		}
		blocks.push_back({id, offset, (size_t)kOpcodeHeaderSize + size});
		offset = payloadOffset + size;
	}
	if (offset != list.size()) {
		error = "opcode list has trailing bytes";
		return false;
	}
	return true;
}

static bool parseGainMapPayload_(const uint8_t *payload,
								 uint32_t payloadSize,
								 uint32_t listNumber,
								 uint32_t flags,
								 DngGainMapRecord &record) {
	if (payloadSize < kGainMapFixedPayloadSize) return false;
	record = DngGainMapRecord();
	record.top = (int32_t)readU32_(payload);
	record.left = (int32_t)readU32_(payload + 4);
	record.bottom = (int32_t)readU32_(payload + 8);
	record.right = (int32_t)readU32_(payload + 12);
	record.plane = readU32_(payload + 16);
	record.planes = readU32_(payload + 20);
	record.rowPitch = readU32_(payload + 24);
	record.colPitch = readU32_(payload + 28);
	record.mapPointsV = readU32_(payload + 32);
	record.mapPointsH = readU32_(payload + 36);
	record.spacingV = readF64_(payload + 40);
	record.spacingH = readF64_(payload + 48);
	record.originV = readF64_(payload + 56);
	record.originH = readF64_(payload + 64);
	record.mapPlanes = readU32_(payload + 72);
	record.flags = flags;
	record.opcodeList = listNumber;

	if (record.right <= record.left || record.bottom <= record.top) return false;
	if (record.planes == 0 || record.rowPitch == 0 || record.colPitch == 0) return false;
	if (!std::isfinite(record.spacingH) || !std::isfinite(record.spacingV) ||
		!std::isfinite(record.originH) || !std::isfinite(record.originV)) {
		return false;
	}
	if (record.mapPointsH == 1) {
		record.spacingH = 1.0;
		record.originH = 0.0;
	} else if (record.spacingH <= 0.0) {
		return false;
	}
	if (record.mapPointsV == 1) {
		record.spacingV = 1.0;
		record.originV = 0.0;
	} else if (record.spacingV <= 0.0) {
		return false;
	}

	size_t entryCount = 0;
	if (!checkedEntryCount_(record.mapPointsV, record.mapPointsH,
							record.mapPlanes, entryCount)) {
		return false;
	}
	uint64_t expectedSize = (uint64_t)kGainMapFixedPayloadSize + (uint64_t)entryCount * 4;
	if (expectedSize != payloadSize) return false;
	record.gains.reserve(entryCount);
	for (size_t i = 0; i < entryCount; ++i) {
		float gain = readF32_(payload + kGainMapFixedPayloadSize + i * 4);
		if (!std::isfinite(gain)) return false;
		record.gains.push_back(gain);
	}
	return true;
}

} // namespace

bool DngGainMapsFromMetadata(const MetadataDict &dng,
							 std::vector<DngGainMapRecord> &maps,
							 std::string &error) {
	maps.clear();
	error.clear();

	const MetadataValue *many = findField_(dng, {"GainMaps", "gainMaps"});
	if (many) {
		if (many->type != MetadataValue::Type::Array) {
			error = "GainMaps must be an array";
			return false;
		}
		for (const MetadataValue &entry : many->array) {
			if (entry.type != MetadataValue::Type::Dict) {
				error = "GainMaps entries must be dictionaries";
				return false;
			}
			DngGainMapRecord record;
			if (!parseGainMapDict_(entry.dict, record, error)) return false;
			maps.push_back(std::move(record));
		}
		if (!maps.empty()) return true;
	}

	const MetadataValue *single = findField_(dng, {"GainMap", "gainMap"});
	if (!single) return true;
	if (single->type != MetadataValue::Type::Dict) {
		error = "GainMap must be a dictionary";
		return false;
	}
	DngGainMapRecord record;
	if (!parseGainMapDict_(single->dict, record, error)) return false;
	maps.push_back(std::move(record));
	return true;
}

MetadataValue DngGainMapMetadataValue(const DngGainMapRecord &record) {
	MetadataDict dict;
	dict["left"] = MetadataValue::MakeNumber((double)record.left);
	dict["top"] = MetadataValue::MakeNumber((double)record.top);
	dict["right"] = MetadataValue::MakeNumber((double)record.right);
	dict["bottom"] = MetadataValue::MakeNumber((double)record.bottom);
	dict["mapsPointsH"] = MetadataValue::MakeNumber((double)record.mapPointsH);
	dict["mapsPointsV"] = MetadataValue::MakeNumber((double)record.mapPointsV);
	dict["mapPlanes"] = MetadataValue::MakeNumber((double)record.mapPlanes);
	dict["mapsSpacingH"] = MetadataValue::MakeNumber(record.spacingH);
	dict["mapsSpacingV"] = MetadataValue::MakeNumber(record.spacingV);
	dict["mapOriginH"] = MetadataValue::MakeNumber(record.originH);
	dict["mapOriginV"] = MetadataValue::MakeNumber(record.originV);
	dict["plane"] = MetadataValue::MakeNumber((double)record.plane);
	dict["planes"] = MetadataValue::MakeNumber((double)record.planes);
	dict["rowPitch"] = MetadataValue::MakeNumber((double)record.rowPitch);
	dict["colPitch"] = MetadataValue::MakeNumber((double)record.colPitch);
	dict["opcodeFlags"] = MetadataValue::MakeNumber((double)record.flags);
	dict["opcodeList"] = MetadataValue::MakeNumber((double)record.opcodeList);

	std::vector<uint8_t> gainData;
	gainData.reserve(record.gains.size() * 4);
	for (float gain : record.gains) {
		writeF32LE_(gainData, gain);
	}
	dict["gainData"] = MetadataValue::MakeData(std::move(gainData));
	return MetadataValue::MakeDict(std::move(dict));
}

bool DngParseGainMapsFromOpcodeList(const std::vector<uint8_t> &opcodeList,
									uint32_t listNumber,
									std::vector<DngGainMapRecord> &maps) {
	maps.clear();
	std::string error;
	std::vector<OpcodeBlock> blocks;
	if (!parseOpcodeBlocks_(opcodeList, blocks, error)) return false;
	for (const OpcodeBlock &block : blocks) {
		if (block.id != kGainMapOpcodeID) continue;
		const uint8_t *entry = opcodeList.data() + block.offset;
		uint32_t flags = readU32_(entry + 8);
		uint32_t payloadSize = readU32_(entry + 12);
		DngGainMapRecord record;
		if (!parseGainMapPayload_(entry + kOpcodeHeaderSize, payloadSize,
								  listNumber, flags, record)) {
			continue;
		}
		maps.push_back(std::move(record));
	}
	return true;
}

bool DngMergeGainMapsIntoOpcodeList(const std::vector<uint8_t> &existing,
									const std::vector<DngGainMapRecord> &replacements,
									std::vector<uint8_t> &out,
									std::string &error) {
	error.clear();
	std::vector<OpcodeBlock> blocks;
	if (!parseOpcodeBlocks_(existing, blocks, error)) return false;

	std::vector<uint8_t> serialized;
	serialized.reserve(replacements.size() * (kOpcodeHeaderSize + kGainMapFixedPayloadSize));
	try {
		for (const DngGainMapRecord &record : replacements) {
			if (record.opcodeList != 0 && record.opcodeList != 2 && record.opcodeList != 3) {
				error = "GainMap opcode list must be 2 or 3";
				return false;
			}
			appendOpcode_(record, serialized);
		}
	} catch (const std::exception &e) {
		error = e.what();
		return false;
	}

	uint32_t keptCount = 0;
	for (const OpcodeBlock &block : blocks) {
		if (block.id != kGainMapOpcodeID) keptCount += 1;
	}
	uint64_t totalCount = (uint64_t)keptCount + (uint64_t)replacements.size();
	if (totalCount > (uint64_t)std::numeric_limits<uint32_t>::max()) {
		error = "too many opcodes";
		return false;
	}

	out.clear();
	out.reserve(existing.size() + serialized.size());
	writeU32_(out, (uint32_t)totalCount);

	bool inserted = false;
	for (const OpcodeBlock &block : blocks) {
		if (block.id == kGainMapOpcodeID) {
			if (!inserted) {
				out.insert(out.end(), serialized.begin(), serialized.end());
				inserted = true;
			}
			continue;
		}
		out.insert(out.end(), existing.begin() + block.offset,
				   existing.begin() + block.offset + block.size);
	}
	if (!inserted) {
		out.insert(out.end(), serialized.begin(), serialized.end());
	}
	return true;
}
