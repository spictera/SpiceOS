#include <EncodedValueDescriptor.h>
#include <wtf/UnalignedAccess.h>
#include <array>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
using Value=JSC::EncodedJSValue;
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"newlib check failed: JSC value %s\n",#c);return 0;}}while(0)
extern "C" int NewlibJscValueSelfTest()
{
    static_assert(!std::is_convertible_v<Value,uint64_t>);
    static_assert(!std::is_constructible_v<Value,uint64_t>);
    CHECK(Value{}.kind()==Value::Kind::Empty);
    std::array<Value,10> values={Value::empty(),Value::deleted(),Value::undefined(),Value::null(),
        Value::boolean(false),Value::boolean(true),Value::int32(INT32_MIN),Value::int32(INT32_MAX),
        Value::number(0.0),Value::number(-0.0)};
    for(size_t i=0;i<values.size();i++){
        CHECK(!values[i].cellForTracing());
        for(size_t j=0;j<values.size();j++)CHECK(values[i].sameRepresentation(values[j])==(i==j));
    }
    bool flag=false;int32_t integer=19;double number=27;
    CHECK(values[5].tryBoolean(flag)&&flag);
    CHECK(!values[5].tryInt32(integer)&&integer==19);
    CHECK(values[6].tryInt32(integer)&&integer==INT32_MIN);
    CHECK(!values[6].tryNumber(number)&&number==27);
    const uint64_t bits[]={0,UINT64_C(0x8000000000000000),UINT64_C(0x7ff0000000000000),
        UINT64_C(0xfff0000000000000),UINT64_C(0x7ff8000000000042),UINT64_C(0xfffe000000000001),
        UINT64_C(0x0000000080000000),UINT64_C(0x3ff8000000000000)};
    for(auto bit:bits){auto v=Value::number(std::bit_cast<double>(bit));
        CHECK(v.tryNumber(number)&&std::bit_cast<uint64_t>(number)==bit&&!v.cellForTracing());}
    auto raw=static_cast<unsigned char*>(std::malloc(256));CHECK(raw);
    auto p=reinterpret_cast<JSC::JSCell*>(__builtin_cheri_bounds_set_exact(raw+32,16));
    auto q=reinterpret_cast<JSC::JSCell*>(__builtin_cheri_perms_and(p,
        ~(__CHERI_CAP_PERMISSION_PERMIT_STORE__|__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__)));
    auto cell=Value::tryCell(p),readonly=Value::tryCell(q);CHECK(cell&&readonly);
    CHECK(!Value::tryCell(static_cast<JSC::JSCell*>(nullptr)));
    CHECK(!Value::tryCell(__builtin_cheri_tag_clear(p)));
    CHECK(!Value::tryCell(__builtin_cheri_perms_and(p,~__CHERI_CAP_PERMISSION_PERMIT_LOAD__)));
    CHECK(!cell->sameRepresentation(*readonly));
    JSC::JSCell* recovered=nullptr;CHECK(cell->tryGetCell(recovered)&&__builtin_cheri_equal_exact(recovered,p));
    CHECK(!Value::null().tryGetCell(recovered)&&__builtin_cheri_equal_exact(recovered,p));
    CHECK(__builtin_cheri_equal_exact(readonly->cellForTracing(),q));
    Value copy;
    WTF::copySmallMemory<sizeof(Value),sizeof(Value)>(reinterpret_cast<uint8_t*>(&copy),
        reinterpret_cast<const uint8_t*>(&*readonly),sizeof(Value));CHECK(copy.sameRepresentation(*readonly));
    std::vector<Value> slots;
    for(unsigned i=0;i<128;i++)slots.push_back(i%3==0?*cell:i%3==1?*readonly:Value::number(-0.0));
    slots.reserve(1024);
    unsigned traced=0;
    for(unsigned i=0;i<128;i++){
        const auto& expected=i%3==0?*cell:i%3==1?*readonly:Value::number(-0.0);
        CHECK(slots[i].sameRepresentation(expected));
        if(auto root=slots[i].cellForTracing()){
            CHECK(__builtin_cheri_equal_exact(root,i%3==0?p:q));traced++;
        }
    }
    CHECK(traced==86);
    Value overlap[4]={*cell,*readonly,Value::number(-0.0),Value::empty()};
    std::memmove(overlap+1,overlap,3*sizeof(Value));
    CHECK(overlap[1].sameRepresentation(*cell)&&overlap[2].sameRepresentation(*readonly));
    std::memmove(overlap,overlap+1,3*sizeof(Value));
    CHECK(overlap[0].sameRepresentation(*cell)&&overlap[1].sameRepresentation(*readonly));
    /* Publication/GC integration is deliberately absent: these slots have one owner. */
    std::free(raw);
    std::puts("newlib JSC tagged value states, capability slots and tracing extraction passed");
    return 1;
}
