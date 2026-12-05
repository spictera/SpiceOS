#include <exec/types.h>
#include <exec/execbase.h>

void ExecAddLibrary(void *library)
{
	if (!library || !__builtin_cheri_tag_get(library)) {
		return;
	}
	SetLibrarySuccessor(library, GetSysBase()->LibList);
	GetSysBase()->LibList = library;
}
