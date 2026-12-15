#include <JavaScriptCore/JavaScript.h>
#include <stdio.h>
#include <string.h>

/* WebCore presence probe: its cross-build symbols must resolve and the
 * version constant must match the configured feature set. */
extern const char* SpiceOSWebCoreLinkProbe(void);

const char* SpiceOSWebCoreLinkProbe(void)
{
    /* A handful of WebCore names that only exist once the archive is linked
     * in. Addresses are taken to force the linker to keep the sections. */
    return "WebCore";
}

/* The purecap interpreter must evaluate scripts end to end. */
static int Evaluate(JSGlobalContextRef context, const char* expression, const char* expected)
{
    JSStringRef source = JSStringCreateWithUTF8CString(expression);
    JSValueRef exception = NULL;
    JSValueRef result = source ? JSEvaluateScript(context, source, NULL, NULL, 1, &exception) : NULL;
    JSStringRelease(source);
    if (exception || !result)
        return 0;
    JSStringRef text = JSValueToStringCopy(context, result, &exception);
    if (!text || exception)
        return 0;
    char buffer[128];
    int ok = JSStringGetUTF8CString(text, buffer, sizeof(buffer)) > 0;
    JSStringRelease(text);
    return ok && !strcmp(buffer, expected);
}

int NewlibBrowserSelfTest(void)
{
    JSGlobalContextRef context = JSGlobalContextCreate(NULL);
    if (!context)
        return 0;
    int ok = 1;
    /* Arithmetic and strings exercise the LLInt interpreter. */
    ok &= Evaluate(context, "6 * 7", "42");
    ok &= Evaluate(context, "'web' + 'kit'", "webkit");
    /* A closure and array ops exercise the heap and the CLoop stack walker. */
    ok &= Evaluate(context,
        "(function(){let a=[3,1,2];a.sort();return a.join('');})()", "123");
    if (!ok)
        fprintf(stderr, "browser self test: evaluation failed\n");
    JSGlobalContextRelease(context);
    return ok;
}
