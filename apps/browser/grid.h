#ifndef BROWSER_GRID_H
#define BROWSER_GRID_H
#include <libcss/libcss.h>
#define BROWSER_GRID_TRACKS 32
#define BROWSER_GRID_ROWS 128
enum {GRID_COLUMNS,GRID_ROWS,GRID_AUTO_COLUMNS,GRID_AUTO_ROWS,GRID_FLOW,GRID_COLUMN_START,GRID_COLUMN_END,GRID_ROW_START,GRID_ROW_END,GRID_GAP,GRID_JUSTIFY_ITEMS,GRID_JUSTIFY_SELF,GRID_AREAS,GRID_PROPERTIES};
typedef struct BrowserGridArea {char name[64];int column,row,columns,rows;unsigned cells;} BrowserGridArea;
typedef struct BrowserGrid {
 char *value[GRID_PROPERTIES];unsigned rank[GRID_PROPERTIES];uint32_t specificity[GRID_PROPERTIES];
 int32_t columns[BROWSER_GRID_TRACKS+1],rows[BROWSER_GRID_ROWS+1];
 unsigned column_count,row_count;
 BrowserGridArea *areas;unsigned area_count,area_columns,area_rows;
} BrowserGrid;
void BrowserGridDestroy(BrowserGrid *);
css_error BrowserGridSet(BrowserGrid **,const char *,const char *,css_origin,uint32_t,bool);
/* Output: pixels, -1 content-sized, -2 flexible in an indefinite axis. */
int BrowserGridTracks(const char *,int available,int gap,int em,int rem,int32_t *,unsigned capacity);
int BrowserGridAreaPosition(const BrowserGrid *,const char *,int *column,int *row,int *columns,int *rows);
int BrowserGridLine(const char *,unsigned tracks,int *span);
#endif
