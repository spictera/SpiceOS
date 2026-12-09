#include <JavaScriptCore/JavaScript.h>
#include <stdio.h>

/* The public JSGarbageCollect API only reports an abandoned object graph. */
extern void JSSynchronousGarbageCollectForDebugging(JSContextRef);

static void ReportException(JSGlobalContextRef context, JSValueRef exception)
{
    JSStringRef message = JSValueToStringCopy(context, exception, NULL);
    if (!message)
        return;
    char text[512];
    if (JSStringGetUTF8CString(message, text, sizeof(text)))
        fprintf(stderr, "JavaScriptCore evaluation exception: %s\n", text);
    JSStringRelease(message);
}

static int EvaluateNumber(JSGlobalContextRef context, const char *expression, double expected)
{
    JSStringRef source = JSStringCreateWithUTF8CString(expression);
    if (!source)
        return 0;
    JSValueRef exception = NULL;
    JSValueRef result = JSEvaluateScript(context, source, NULL, NULL, 1, &exception);
    JSStringRelease(source);
    int passed = result && !exception && JSValueIsNumber(context, result)
        && JSValueToNumber(context, result, &exception) == expected && !exception;
    if (exception)
        ReportException(context, exception);
    return passed;
}

int NewlibJavaScriptCoreSelfTest(void)
{
    JSGlobalContextRef context = JSGlobalContextCreate(NULL);
    if (!context)
        return 0;

    int passed = EvaluateNumber(context, "40 + 2", 42);
    if (passed)
        puts("JavaScriptCore evaluated source");

    JSObjectRef root = passed ? JSObjectMake(context, NULL, NULL) : NULL;
    if (root) {
        JSValueProtect(context, root);
        JSSynchronousGarbageCollectForDebugging(context);
        passed = JSValueIsObject(context, root) && EvaluateNumber(context, "40 + 3", 43);
        JSValueUnprotect(context, root);
    } else
        passed = 0;
    JSGlobalContextRelease(context);

    if (passed)
        puts("JavaScriptCore completed a full collection and evaluated source again");
    return passed;
}
