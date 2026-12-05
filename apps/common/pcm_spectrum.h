#ifndef SPICEOS_PCM_SPECTRUM_H
#define SPICEOS_PCM_SPECTRUM_H

#include <stdint.h>

/* Eight Goertzel bins over 128 stereo samples at 22.05 kHz. Analyze
 * a short portion of the output PCM, outside the UI task. */
static inline uint32_t PCMSpectrum(const int16_t *stereo,unsigned frames)
{
	static const int32_t coefficients[] = {32729,32610,32138,30274,27246,20788,0,-23170};
	unsigned samples = frames / 2;
	if(samples > 128)samples = 128;
	uint32_t result = 0;
	for(unsigned band = 0;band < 8;band++)
	{
		int32_t previous = 0,older = 0;
		for(unsigned i = 0;i < samples;i++)
		{
			int32_t mono = ((int32_t)stereo[4*i]+stereo[4*i+1])/128;
			int32_t next = mono + (int32_t)(((int64_t)coefficients[band]*previous)>>14) - older;
			older = previous;
			previous = next;
		}
		int64_t power = (int64_t)previous*previous + (int64_t)older*older -
		                (((int64_t)coefficients[band]*previous*older)>>14);
		unsigned level=0;
		for(power >>= 12;power>0 && level<15;power>>=1)level++;
		result |= (uint32_t)level << (band*4);
	}
	return result;
}

#endif
