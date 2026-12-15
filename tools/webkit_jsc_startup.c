/* Built as a separate resident image and exercised through program.library.
 * Wraps the purecap JavaScriptCore shell so SPICEOS loads it like any other
 * newlib application: app_main runs after exec_startup sets up the heap. */
#define _GNU_SOURCE
#include <spiceos/exec_startup.h>
#include <stdio.h>
#include <stdlib.h>

extern int main(int argc, char** argv);

int app_main(void)
{
    static char* arguments[] = { (char*)"jsc", NULL };
    int status = main(1, arguments);
    fflush(stdout);
    return status;
}
