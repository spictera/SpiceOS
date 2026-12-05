#ifndef WB_FILE_ASSOCIATIONS_H
#define WB_FILE_ASSOCIATIONS_H

#include <stddef.h>

typedef struct WB_Association { 
	struct WB_Association *next; 
	char *extension,*mime,*program; 
} WB_Association;

typedef struct WB_Associations { 
	char *text,*storage; 
	WB_Association *head; 
} WB_Associations;

extern const char WB_DefaultAssociations[];
WB_Associations *WB_AssociationsParse(const char *text);
void WB_AssociationsFree(WB_Associations *set);
const WB_Association *WB_AssociationsFind(const WB_Associations *set,const char *path);

#endif
