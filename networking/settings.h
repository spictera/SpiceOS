#ifndef SPICEOS_NETWORK_SETTINGS_H
#define SPICEOS_NETWORK_SETTINGS_H

#include "networking/service.h"

static inline int WB_ParseIPv4(const char *text,uint8_t out[4])
{
	uint8_t value[4];
	if(!text)return 0;
	for(unsigned i = 0;i < 4;i++)
	{
		unsigned n = 0,digits = 0;
		while(*text >= '0' && *text <= '9')
		{
			n = n * 10 + (*text++ - '0');
			if(++digits > 3||n > 255) return 0;
		}
		if(!digits) return 0;

		value[i] = n;

		if(i < 3)
		{
			if(*text++ != '.') return 0;
		}
		else if(*text) return 0;
	}
	for(unsigned i = 0;i < 4;i++) out[i] = value[i];

	return 1;
}

static inline uint32_t WB_IPv4Number(const uint8_t a[4])
{
	return (uint32_t)a[0]<<24|(uint32_t)a[1]<<16|(uint32_t)a[2]<<8|a[3];
}

static inline int WB_ValidIPv4Config(const NetworkIPv4Config_t *c)
{
	uint32_t a = WB_IPv4Number(c->address),m = WB_IPv4Number(c->netmask),g = WB_IPv4Number(c->gateway),d = WB_IPv4Number(c->dns),inv=~m;

	if(!m||!inv||(inv&(inv + 1))||!c->address[0]||c->address[0] >= 224||c->address[0] == 127||!(a&inv)||(a&inv) == inv)
		return 0;
	if(g&&((g&m) != (a&m)||!(g&inv)||(g&inv) == inv))
		return 0;
	return d && c->dns[0] < 224 && c->dns[0] != 127;
}
#endif
