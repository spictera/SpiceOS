#ifndef WB_DIRTY_RECTS_H
#define WB_DIRTY_RECTS_H
#include <stdint.h>
#define WB_DAMAGE_CAPACITY 8
/* Disjoint cursor/video damage must not become a screen-sized transfer. */

typedef struct {
	int32_t x1,y1,x2,y2;
} WB_DamageRect;

typedef struct {
		unsigned count;
		WB_DamageRect rects[WB_DAMAGE_CAPACITY];
} WB_Damage;

static inline WB_DamageRect WB_DamageUnion(WB_DamageRect a,WB_DamageRect b)
{
	if(b.x1 < a.x1) a.x1 = b.x1;
	if(b.y1 < a.y1) a.y1 = b.y1;
	if(b.x2 > a.x2) a.x2 = b.x2;
	if(b.y2 > a.y2) a.y2 = b.y2;

	return a;
}
static inline void WB_DamageAdd(WB_Damage *damage,WB_DamageRect next)
{
	for(unsigned i = 0;i < damage->count;)
	{
		WB_DamageRect a = damage->rects[i];

		/* Merge overlaps, and adjacent strips with equal extents on the
		 * other axis. Keep disjoint cursor/video regions separate. */

		int overlap = a.x1 <= next.x2 && next.x1 <= a.x2 && a.y1 <= next.y2 && next.y1 <= a.y2;
		int vertical = a.x1 == next.x1 && a.x2 == next.x2 && a.y1 <= next.y2 + 1 && next.y1 <= a.y2 + 1;
		int horizontal = a.y1 == next.y1 && a.y2 == next.y2 && a.x1 <= next.x2 + 1 && next.x1 <= a.x2 + 1;
		if(overlap||vertical||horizontal)
		{
			next = WB_DamageUnion(a,next);
			damage->rects[i] = damage->rects[--damage->count];
			i = 0;
		}
		else i++;
	}
	if(damage->count == WB_DAMAGE_CAPACITY)
	{
		for(unsigned i = 0;i < damage->count;i++) next = WB_DamageUnion(next,damage->rects[i]);
		damage->count = 0;
	}
	damage->rects[damage->count++] = next;
}
#endif
