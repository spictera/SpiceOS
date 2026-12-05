#ifndef SPICEOS_MP3_DECODER_H
#define SPICEOS_MP3_DECODER_H
#include <stddef.h>
#include <stdint.h>
#define MP3_FILE_LIMIT SIZE_MAX
typedef struct Mp3Decoder {void *implementation;} Mp3Decoder;
/* Zero-initialize before first use. Input is copied and owned by the decoder. */
int Mp3DecoderLoad(Mp3Decoder *,const void *,size_t);
void Mp3DecoderUnload(Mp3Decoder *);
/* Output is always interleaved 44100 Hz S16 stereo; returns valid frames. */
unsigned Mp3DecoderFill(Mp3Decoder *,int16_t *,unsigned,unsigned volume);
int Mp3DecoderEnded(const Mp3Decoder *);
uint64_t Mp3DurationSeconds(const void *bytes, size_t size);
#endif
