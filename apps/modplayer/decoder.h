#ifndef SPICEOS_MOD_DECODER_H
#define SPICEOS_MOD_DECODER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "vendor/jar_mod.h"

#define MOD_FILE_LIMIT UINT32_MAX

typedef struct ModDecoder {
	jar_mod_context_t state;
	char title[21];
} ModDecoder;

int ModDecoderLoad(ModDecoder *,const void *,size_t);
void ModDecoderUnload(ModDecoder *);
void ModDecoderFill(ModDecoder *,int16_t *,unsigned frames,unsigned volume);

uint64_t ModDurationSeconds(const void *bytes, size_t size);
#endif
