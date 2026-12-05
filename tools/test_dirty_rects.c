#include "workbench/include/dirty_rects.h"
#include <assert.h>
int main(void)
{
    WB_Damage d={0};
    WB_DamageAdd(&d,(WB_DamageRect){0,0,15,15});
    WB_DamageAdd(&d,(WB_DamageRect){900,500,1155,643});
    assert(d.count==2); /* Cursor and movie stay separate. */
    d.count=0;
    WB_DamageAdd(&d,(WB_DamageRect){100,100,599,195});
    WB_DamageAdd(&d,(WB_DamageRect){100,196,599,291});
    assert(d.count==1&&d.rects[0].y2==291);
    WB_DamageAdd(&d,(WB_DamageRect){50,50,150,150});
    assert(d.count==1&&d.rects[0].x1==50&&d.rects[0].y2==291);
    d.count=0;
    for(int i=0;i<30;i++)WB_DamageAdd(&d,(WB_DamageRect){i*20,i*20,i*20+2,i*20+2});
    assert(d.count<=WB_DAMAGE_CAPACITY);
    for(int i=0;i<30;i++){
        int covered=0;
        for(unsigned j=0;j<d.count;j++){
            WB_DamageRect a=d.rects[j];
            if(a.x1<=i*20&&a.y1<=i*20&&a.x2>=i*20+2&&a.y2>=i*20+2)covered=1;
        }
        assert(covered); /* Overflow must never lose invalidated pixels. */
    }
}
