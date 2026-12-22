#include "../apps/browser/webkit/ParserSlices.h"
#include <cassert>
#include <string>

int main()
{
	ParserSlices slices;
	std::u16string input(50000, u'x');
	input.replace(1023, 2, u"\U0001F680");
	assert(slices.length(input, 0) == 1023);
	slices.record(0, 3600, 3400);
	assert(slices.length(input, 1023) == 512);
	slices.record(1023, 200, 0);
	assert(slices.length(input, 1535) == 512);
	assert(slices.first == 200 && slices.slowest == 200 && slices.slowestOffset == 0);
	assert(slices.overTarget == 2 && slices.waits == 3400);
	slices.record(1535, 50, 51);
	assert(slices.length(input, 2047) == 1024);
	for (unsigned i = 0; i < 10; ++i)
		slices.record(i, 1, 0);
	assert(slices.length(input, 0) == 16384);
	assert(slices.length(input, 49999) == 1);

	ParserSlices mixed;
	std::u16string result;
	for (unsigned pos = 0; pos < input.length();) {
		auto count = mixed.length(input, pos);
		assert(count && count <= input.length() - pos);
		assert((input[pos + count - 1] & 0xfc00) != 0xd800);
		result.append(input, pos, count);
		mixed.record(pos, mixed.calls % 2 ? 10 : 120, 0);
		pos += count;
	}
	assert(result == input);
}
