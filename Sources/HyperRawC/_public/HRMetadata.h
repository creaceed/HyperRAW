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

#ifndef HRMetadata_h
#define HRMetadata_h

#include "HRCommonTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HRDngCMetadataContext *HRDngCMetadataContextRef;
typedef struct HRDngCMetadata *HRDngCMetadataRef;

typedef HR_SWIFT_CLOSED_ENUM(int32_t, HRDngCMetadataType) {
	HRDngCMetadataTypeNumber HR_SWIFT_NAME(number) = 0,
	HRDngCMetadataTypeString HR_SWIFT_NAME(string) = 1,
	HRDngCMetadataTypeArray HR_SWIFT_NAME(array) = 2,
	HRDngCMetadataTypeDict HR_SWIFT_NAME(dict) = 3,
	HRDngCMetadataTypeData HR_SWIFT_NAME(data) = 4
};

HRDngCMetadataContextRef HRDngCMetadataContextCreate(void);
void HRDngCMetadataContextDestroy(HRDngCMetadataContextRef context);

HRDngCMetadataRef HRDngCMetadataCreateNumber(HRDngCMetadataContextRef context, double value);
HRDngCMetadataRef HRDngCMetadataCreateString(HRDngCMetadataContextRef context, const char *utf8);
HRDngCMetadataRef HRDngCMetadataCreateData(HRDngCMetadataContextRef context, const void *data, size_t size);
HRDngCMetadataRef HRDngCMetadataCreateArray(HRDngCMetadataContextRef context);
HRDngCMetadataRef HRDngCMetadataCreateDict(HRDngCMetadataContextRef context);
bool HRDngCMetadataArrayAppend(HRDngCMetadataRef array, HRDngCMetadataRef value);
bool HRDngCMetadataDictSet(HRDngCMetadataRef dict, const char *key, HRDngCMetadataRef value);

HRDngCMetadataType HRDngCMetadataGetType(HRDngCMetadataRef value);
double HRDngCMetadataGetNumber(HRDngCMetadataRef value);
const char *HRDngCMetadataGetString(HRDngCMetadataRef value);
const void *HRDngCMetadataGetData(HRDngCMetadataRef value, size_t *outSize);
size_t HRDngCMetadataGetArrayCount(HRDngCMetadataRef value);
HRDngCMetadataRef HRDngCMetadataGetArrayValue(HRDngCMetadataContextRef context, HRDngCMetadataRef value, size_t index);
size_t HRDngCMetadataGetDictCount(HRDngCMetadataRef value);
const char *HRDngCMetadataGetDictKey(HRDngCMetadataRef value, size_t index);
HRDngCMetadataRef HRDngCMetadataGetDictValue(HRDngCMetadataContextRef context, HRDngCMetadataRef value, size_t index);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus

#include "DngEncoder.h"

const MetadataValue *HRDngCMetadataValue(HRDngCMetadataRef value);
HRDngCMetadataRef HRDngCMetadataCreateValue(HRDngCMetadataContextRef context, MetadataValue value);

#endif

#endif /* HRMetadata_h */
