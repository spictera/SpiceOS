#include "../apps/browser/webkit/port/resources/SpiceOSSuffix.h"
#include <cassert>

int main()
{
    using namespace SpiceOSSuffix;
    assert(registrableDomain("").empty());
    assert(registrableDomain("com").empty());
    assert(registrableDomain("co.uk").empty());
    assert(registrableDomain("a.example.co.uk") == "example.co.uk");
    assert(registrableDomain("foo.example.test") == "example.test");
    assert(registrableDomain("a.b.github.io") == "b.github.io");
    assert(registrableDomain("a.ck").empty());
    assert(registrableDomain("b.a.ck") == "b.a.ck");
    assert(registrableDomain("a.www.ck") == "www.ck");
    assert(registrableDomain("www.city.kawasaki.jp") == "city.kawasaki.jp");
    assert(registrableDomain("www.example.xn--55qx5d.cn") == "example.xn--55qx5d.cn");
}
