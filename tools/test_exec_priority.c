#include <stddef.h>
#include <assert.h>
#define EXEC_PRIORITY_HOST_TEST
#define TASK_READY 1
#define TASK_RUNNING 2
#define TASK_WAITING 3
typedef struct Node {struct Node *ln_Succ,*ln_Pred;} Node_t;
typedef struct {Node_t *lh_Head,*lh_Tail;} List_t;
typedef struct {Node_t tc_Node;int tc_State,tc_Priority;} Task_t;
#include "exec/priority_select.h"
int main(void)
{
    Node_t tail={0};List_t q={&tail,0};Task_t idle={0};
    assert(ExecPickRunnable(&q,&idle,&idle)==&idle);
    Task_t a={.tc_State=TASK_READY,.tc_Priority=2},b={.tc_State=TASK_READY,.tc_Priority=20},c={.tc_State=TASK_READY,.tc_Priority=2};
    q.lh_Head=&a.tc_Node;a.tc_Node.ln_Succ=&b.tc_Node;b.tc_Node.ln_Succ=&c.tc_Node;c.tc_Node.ln_Succ=&tail;
    assert(ExecPickRunnable(&q,&idle,&idle)==&b);
    b.tc_State=TASK_WAITING;assert(ExecPickRunnable(&q,&idle,&idle)==&a);
    assert(ExecPickRunnable(&q,&a,&idle)==&c);
    assert(ExecPickRunnable(&q,&c,&idle)==&a);
    a.tc_Priority=-5;c.tc_Priority=-4;assert(ExecPickRunnable(&q,&idle,&idle)==&c);
    a.tc_State=c.tc_State=TASK_WAITING;assert(ExecPickRunnable(&q,&idle,&idle)==&idle);
}
