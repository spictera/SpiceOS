#include "stdlib.h"

int atoi(const char *text)
{
	int value = 0;
	int sign = 1;
	while (*text == ' ' || *text == '\t' || *text == '\n' ||
		*text == '\r') {
		text++;
	}
	if (*text == '-' || *text == '+') {
		if (*text == '-') {
			sign = -1;
		}
		text++;
	}
	while (*text >= '0' && *text <= '9') {
		value = value * 10 + (*text - '0');
		text++;
	}
	return sign * value;
}
