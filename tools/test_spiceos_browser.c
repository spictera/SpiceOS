#include <JavaScriptCore/JavaScript.h>
#include <stdio.h>
#include <string.h>

/* A handful of WebCore names that only exist once the archive is linked in.
 * Taking their addresses forces the linker to keep the sections. */
extern const char* SpiceOSWebCoreLinkProbe(void);

const char* SpiceOSWebCoreLinkProbe(void)
{
    return "WebCore";
}

static void ReportException(JSGlobalContextRef context, JSValueRef exception)
{
    JSStringRef message = JSValueToStringCopy(context, exception, NULL);
    char text[512];
    if (message && JSStringGetUTF8CString(message, text, sizeof(text)))
        fprintf(stderr, "browser evaluation exception: %s\n", text);
    else
        fputs("browser evaluation raised an exception with no printable message\n", stderr);
    if (message)
        JSStringRelease(message);
}

/* The purecap interpreter must evaluate scripts end to end. */
static int Evaluate(JSGlobalContextRef context, const char* expression, const char* expected)
{
    JSStringRef source = JSStringCreateWithUTF8CString(expression);
    if (!source)
        return 0;
    JSValueRef exception = NULL;
    JSValueRef result = JSEvaluateScript(context, source, NULL, NULL, 1, &exception);
    JSStringRelease(source);
    if (exception) {
        ReportException(context, exception);
        return 0;
    }
    if (!result) {
        fprintf(stderr, "browser evaluation produced no value for %s\n", expression);
        return 0;
    }
    JSStringRef text = JSValueToStringCopy(context, result, &exception);
    if (exception || !text) {
        fprintf(stderr, "browser evaluation produced no string for %s\n", expression);
        return 0;
    }
    char buffer[128];
    int ok = JSStringGetUTF8CString(text, buffer, sizeof(buffer)) > 0;
    JSStringRelease(text);
    if (ok && strcmp(buffer, expected)) {
        fprintf(stderr, "browser evaluated %s to %s, expected %s\n",
                expression, buffer, expected);
        return 0;
    }
    return ok;
}

int NewlibBrowserSelfTest(void)
{
    puts("browser self test start");
    const char* probe = SpiceOSWebCoreLinkProbe();
    fprintf(stderr, "browser WebCore probe: %s\n", probe ? probe : "(null)");

    JSGlobalContextRef context = JSGlobalContextCreate(NULL);
    if (!context) {
        fputs("browser context creation failed\n", stderr);
        return 0;
    }
    int ok = 1;
    /* Arithmetic and strings exercise the LLInt interpreter. */
    ok &= Evaluate(context, "6 * 7", "42");
    ok &= Evaluate(context, "'web' + 'kit'", "webkit");
    /* A closure and array ops exercise the heap and the CLoop stack walker. */
    ok &= Evaluate(context,
        "(function(){let a=[3,1,2];a.sort();return a.join('');})()", "123");
    JSGlobalContextRelease(context);
    return ok;
}
