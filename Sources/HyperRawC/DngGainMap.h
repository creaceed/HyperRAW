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

#include <cstdint>
#include <string>
#include <vector>

#include "DngEncoder.h"

// A decoded DNG GainMap opcode (opcode ID 9).
//
// Gain values are kept in host order internally. Metadata exposes them as
// little-endian Float32 so the representation is stable across platforms.
struct DngGainMapRecord {
	int32_t top = 0;
	int32_t left = 0;
	int32_t bottom = 0;
	int32_t right = 0;
	uint32_t plane = 0;
	uint32_t planes = 3;
	uint32_t rowPitch = 1;
	uint32_t colPitch = 1;
	uint32_t mapPointsV = 0;
	uint32_t mapPointsH = 0;
	double spacingV = 0.0;
	double spacingH = 0.0;
	double originV = 0.0;
	double originH = 0.0;
	uint32_t mapPlanes = 0;
	uint32_t flags = 0;
	// DNG opcode list that carried (or should carry) this map: 2 or 3.
	uint32_t opcodeList = 3;
	std::vector<float> gains;
};

// Extract GainMap records from the "{DNG}.GainMap" / "{DNG}.GainMaps" metadata.
// Returns false and fills error when the metadata is present but invalid.
// Returns true with an empty maps vector when no gain map metadata is present.
bool DngGainMapsFromMetadata(const MetadataDict &dng,
							 std::vector<DngGainMapRecord> &maps,
							 std::string &error);

// Build the ImageIO-compatible metadata dictionary for one gain map.
MetadataValue DngGainMapMetadataValue(const DngGainMapRecord &record);

// Parse all valid GainMap opcodes from a DNG opcode list. Malformed GainMap
// entries are skipped; malformed list framing returns false.
bool DngParseGainMapsFromOpcodeList(const std::vector<uint8_t> &opcodeList,
									uint32_t listNumber,
									std::vector<DngGainMapRecord> &maps);

// Remove all GainMap opcodes from the list and insert replacements at the
// position of the first one (or append them when none existed). All other
// opcodes are preserved byte-for-byte.
bool DngMergeGainMapsIntoOpcodeList(const std::vector<uint8_t> &existing,
									const std::vector<DngGainMapRecord> &replacements,
									std::vector<uint8_t> &out,
									std::string &error);
