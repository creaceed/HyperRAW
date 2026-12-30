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

#include "HRMetadata.h"

#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

struct HRDngCMetadata {
	MetadataValue value;
	std::string keyStorage;
};

struct HRDngCMetadataContext {
	std::vector<std::unique_ptr<HRDngCMetadata>> nodes;
};

static HRDngCMetadataRef makeNode_(HRDngCMetadataContextRef context, MetadataValue value) {
	if (!context) return nullptr;
	std::unique_ptr<HRDngCMetadata> node(new (std::nothrow) HRDngCMetadata());
	if (!node) return nullptr;
	node->value = std::move(value);
	HRDngCMetadataRef ref = node.get();
	context->nodes.push_back(std::move(node));
	return ref;
}

static HRDngCMetadataType metadataType_(MetadataValue::Type type) {
	switch (type) {
		case MetadataValue::Type::Number: return HRDngCMetadataTypeNumber;
		case MetadataValue::Type::String: return HRDngCMetadataTypeString;
		case MetadataValue::Type::Array: return HRDngCMetadataTypeArray;
		case MetadataValue::Type::Dict: return HRDngCMetadataTypeDict;
		case MetadataValue::Type::Data: return HRDngCMetadataTypeData;
	}
	return HRDngCMetadataTypeNumber;
}

const MetadataValue *HRDngCMetadataValue(HRDngCMetadataRef value) {
	if (!value) return nullptr;
	return &value->value;
}

HRDngCMetadataRef HRDngCMetadataCreateValue(HRDngCMetadataContextRef context, MetadataValue value) {
	return makeNode_(context, std::move(value));
}

extern "C" {

HRDngCMetadataContextRef HRDngCMetadataContextCreate(void) {
	return new (std::nothrow) HRDngCMetadataContext();
}

void HRDngCMetadataContextDestroy(HRDngCMetadataContextRef context) {
	delete context;
}

HRDngCMetadataRef HRDngCMetadataCreateNumber(HRDngCMetadataContextRef context, double value) {
	return makeNode_(context, MetadataValue::MakeNumber(value));
}

HRDngCMetadataRef HRDngCMetadataCreateString(HRDngCMetadataContextRef context, const char *utf8) {
	return makeNode_(context, MetadataValue::MakeString(utf8 ? std::string(utf8) : std::string()));
}

HRDngCMetadataRef HRDngCMetadataCreateData(HRDngCMetadataContextRef context, const void *data, size_t size) {
	std::vector<uint8_t> bytes;
	if (data && size > 0) {
		const uint8_t *begin = static_cast<const uint8_t *>(data);
		bytes.assign(begin, begin + size);
	}
	return makeNode_(context, MetadataValue::MakeData(std::move(bytes)));
}

HRDngCMetadataRef HRDngCMetadataCreateArray(HRDngCMetadataContextRef context) {
	return makeNode_(context, MetadataValue::MakeArray(std::vector<MetadataValue>()));
}

HRDngCMetadataRef HRDngCMetadataCreateDict(HRDngCMetadataContextRef context) {
	return makeNode_(context, MetadataValue::MakeDict(MetadataDict()));
}

bool HRDngCMetadataArrayAppend(HRDngCMetadataRef array, HRDngCMetadataRef value) {
	if (!array || !value || array->value.type != MetadataValue::Type::Array) return false;
	array->value.array.push_back(value->value);
	return true;
}

bool HRDngCMetadataDictSet(HRDngCMetadataRef dict, const char *key, HRDngCMetadataRef value) {
	if (!dict || !value || dict->value.type != MetadataValue::Type::Dict || !key) return false;
	dict->value.dict[std::string(key)] = value->value;
	return true;
}

HRDngCMetadataType HRDngCMetadataGetType(HRDngCMetadataRef value) {
	if (!value) return HRDngCMetadataTypeNumber;
	return metadataType_(value->value.type);
}

double HRDngCMetadataGetNumber(HRDngCMetadataRef value) {
	if (!value || value->value.type != MetadataValue::Type::Number) return 0.0;
	return value->value.number;
}

const char *HRDngCMetadataGetString(HRDngCMetadataRef value) {
	if (!value || value->value.type != MetadataValue::Type::String) return nullptr;
	return value->value.string.c_str();
}

const void *HRDngCMetadataGetData(HRDngCMetadataRef value, size_t *outSize) {
	if (outSize) *outSize = 0;
	if (!value || value->value.type != MetadataValue::Type::Data) return nullptr;
	if (outSize) *outSize = value->value.data.size();
	return value->value.data.empty() ? nullptr : value->value.data.data();
}

size_t HRDngCMetadataGetArrayCount(HRDngCMetadataRef value) {
	if (!value || value->value.type != MetadataValue::Type::Array) return 0;
	return value->value.array.size();
}

HRDngCMetadataRef HRDngCMetadataGetArrayValue(HRDngCMetadataContextRef context, HRDngCMetadataRef value, size_t index) {
	if (!value || value->value.type != MetadataValue::Type::Array) return nullptr;
	if (index >= value->value.array.size()) return nullptr;
	return makeNode_(context, value->value.array[index]);
}

size_t HRDngCMetadataGetDictCount(HRDngCMetadataRef value) {
	if (!value || value->value.type != MetadataValue::Type::Dict) return 0;
	return value->value.dict.size();
}

const char *HRDngCMetadataGetDictKey(HRDngCMetadataRef value, size_t index) {
	if (!value || value->value.type != MetadataValue::Type::Dict) return nullptr;
	if (index >= value->value.dict.size()) return nullptr;
	auto it = value->value.dict.begin();
	std::advance(it, index);
	value->keyStorage = it->first;
	return value->keyStorage.c_str();
}

HRDngCMetadataRef HRDngCMetadataGetDictValue(HRDngCMetadataContextRef context, HRDngCMetadataRef value, size_t index) {
	if (!value || value->value.type != MetadataValue::Type::Dict) return nullptr;
	if (index >= value->value.dict.size()) return nullptr;
	auto it = value->value.dict.begin();
	std::advance(it, index);
	return makeNode_(context, it->second);
}

}
