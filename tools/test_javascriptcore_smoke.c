#include <JavaScriptCore/JavaScript.h>
#include <stdio.h>

/* The public JSGarbageCollect API only reports an abandoned object graph. */
extern void JSSynchronousGarbageCollectForDebugging(JSContextRef);

static void ReportException(JSGlobalContextRef context, JSValueRef exception)
{
    JSStringRef message = JSValueToStringCopy(context, exception, NULL);
    char text[512];
    if (message && JSStringGetUTF8CString(message, text, sizeof(text)))
        fprintf(stderr, "JavaScriptCore evaluation exception: %s\n", text);
    else
        fputs("JavaScriptCore evaluation raised an exception with no printable message\n", stderr);
    if (message)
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
    if (exception) {
        ReportException(context, exception);
        return 0;
    }
    if (!result || !JSValueIsNumber(context, result)) {
        fprintf(stderr, "JavaScriptCore evaluation returned %s for %s\n",
            result ? "a non-numeric value" : "no value", expression);
        return 0;
    }
    double actual = JSValueToNumber(context, result, &exception);
    if (exception) {
        ReportException(context, exception);
        return 0;
    }
    if (actual != expected) {
        fprintf(stderr, "JavaScriptCore evaluated %s to %.17g, expected %.17g\n",
            expression, actual, expected);
        return 0;
    }
    return 1;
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
        JSStringRef key = JSStringCreateWithUTF8CString("beforeCollection");
        JSValueRef exception = NULL;
        passed = key != NULL;
        if (key) {
            JSObjectSetProperty(context, root, key, JSValueMakeNumber(context, 42),
                kJSPropertyAttributeNone, &exception);
            if (!exception) {
                JSSynchronousGarbageCollectForDebugging(context);
                JSValueRef value = JSObjectGetProperty(context, root, key, &exception);
                passed = value && !exception && JSValueIsNumber(context, value)
                    && JSValueToNumber(context, value, &exception) == 42 && !exception;
            } else
                passed = 0;
            if (exception)
                ReportException(context, exception);
            JSStringRelease(key);
        }
        JSValueUnprotect(context, root);
        if (passed)
            passed = EvaluateNumber(context, "40 + 3", 43);
    } else
        passed = 0;
    JSGlobalContextRelease(context);

    if (passed)
        puts("JavaScriptCore completed a full collection and evaluated source again");
    return passed;
}
