#include <unicode/ucol.h>
#include <unicode/udata.h>
#include <unicode/ustring.h>

int main()
{
	UErrorCode status = U_ZERO_ERROR;
	UChar text[8];
	u_strFromUTF8(text, 8, nullptr, "test", -1, &status);
	UCollator* collator = ucol_open("en", &status);
	UDataMemory* data = udata_open(nullptr, "res", "root", &status);
	bool ok = U_SUCCESS(status) && collator && data && udata_getMemory(data);
	if (collator)
		ucol_close(collator);
	if (data)
		udata_close(data);
	return ok ? 0 : 1;
}
