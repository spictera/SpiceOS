#include <Register.h>
#include <PurecapCallFrameStorage.h>
#include <array>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace JSC;
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"newlib check failed: register/frame %s\n",#c);return 0;}}while(0)
static unsigned returned;
static void ReturnPC(){returned++;}
__attribute__((noinline)) static Register Echo(Register v){asm volatile("":::"memory");return v;}
extern "C" int NewlibJscRegisterSelfTest()
{
    auto raw=static_cast<unsigned char*>(std::malloc(256));CHECK(raw);
    auto p=reinterpret_cast<JSCell*>(__builtin_cheri_bounds_set_exact(raw+32,16));
    auto ro=__builtin_cheri_perms_and(p,~(__CHERI_CAP_PERMISSION_PERMIT_STORE__|__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__));
    Register empty;CHECK(empty.jsValue().isEmpty());
    Register cell{JSValue(ro)};CHECK(__builtin_cheri_equal_exact(Echo(cell).unboxedCell(),ro));
    Register scalar=Register::withInt(INT32_MIN);CHECK(scalar.i()==INT32_MIN);
    CHECK(Register::withInt(-1).unboxedUInt32()==UINT32_MAX);
    scalar=JSValue::encode(JSValue(-0.0));
    CHECK(std::bit_cast<uint64_t>(scalar.unboxedDouble())==UINT64_C(0x8000000000000000));
    std::vector<Register> slots;
    for(unsigned i=0;i<128;i++)slots.emplace_back(i%2?JSValue(ro):JSValue(i));
    slots.reserve(1024);
    for(unsigned i=0;i<128;i++)CHECK(i%2?__builtin_cheri_equal_exact(slots[i].unboxedCell(),ro):slots[i].i()==static_cast<int>(i));
    Register overlap[4]={Register(JSValue(p)),Register(JSValue(ro)),Register(JSValue(19)),Register()};
    std::memmove(overlap+1,overlap,3*sizeof(Register));
    CHECK(__builtin_cheri_equal_exact(overlap[1].unboxedCell(),p)&&__builtin_cheri_equal_exact(overlap[2].unboxedCell(),ro));
    std::memmove(overlap,overlap+1,3*sizeof(Register));
    CHECK(__builtin_cheri_equal_exact(overlap[0].unboxedCell(),p)&&overlap[2].i()==19);
    PurecapCallFrameHeader caller{},header{};
    CHECK(!header.argumentCountIncludingThis&&header.callSiteIndex==UINT32_MAX);
    std::array args { JSValue::encode(JSValue(ro)), JSValue::encode(JSValue(p)),
        JSValue::encode(JSValue(42)), JSValue::encode(JSValue(99)) };
    std::array<Register,2> locals{};
    CHECK(!PurecapCallFrameStorage::bind(header,args,locals));
    header.callerFrame=&caller;header.returnPC=ReturnPC;
    header.codeBlock=reinterpret_cast<CodeBlock*>(__builtin_cheri_bounds_set_exact(raw+64,16));
    header.callee=JSValue(p);header.argumentCountIncludingThis=3;header.callSiteIndex=0x12345678;
    auto frame=PurecapCallFrameStorage::bind(header,args,locals);CHECK(frame);
    CHECK(__builtin_cheri_equal_exact(frame->thisValue()->asCell(),ro));
    CHECK(__builtin_cheri_equal_exact(frame->argument(0)->asCell(),p)&&frame->argument(1)->asInt32()==42);
    CHECK(frame->argument(2)->isUndefined()&&frame->argument(SIZE_MAX)->isUndefined());
    CHECK(!frame->setArgument(2,JSValue(1))&&JSValue::decode(args[3]).asInt32()==99);
    CHECK(!frame->setArgumentCountIncludingThis(0)&&!frame->setArgumentCountIncludingThis(5));
    CHECK(header.argumentCountIncludingThis==3&&header.callSiteIndex==0x12345678);
    CHECK(frame->setArgumentCountIncludingThis(4)&&frame->argument(2)->asInt32()==99);
    CHECK(frame->setLocal(1,JSValue(ro))&&__builtin_cheri_equal_exact(frame->local(1)->asCell(),ro));
    CHECK(!frame->local(2)&&!frame->setLocal(SIZE_MAX,JSValue(0)));
    CHECK(frame->setArgument(0,JSValue(-17))&&JSValue::decode(args[1]).asInt32()==-17);
    PurecapCallFrameHeader copy;
    std::memcpy(&copy,&header,sizeof(header));
    CHECK(__builtin_cheri_equal_exact(copy.callerFrame,&caller));
    CHECK(__builtin_cheri_equal_exact(reinterpret_cast<void*>(copy.returnPC),reinterpret_cast<void*>(ReturnPC)));
    CHECK(__builtin_cheri_equal_exact(copy.codeBlock,header.codeBlock));
    CHECK(__builtin_cheri_equal_exact(copy.callee.unboxedCell(),p));
    CHECK(copy.argumentCountIncludingThis==4&&copy.callSiteIndex==0x12345678);
    copy.returnPC();CHECK(returned==1);
    header.callSiteIndex=0;CHECK(header.argumentCountIncludingThis==4&&__builtin_cheri_equal_exact(header.callee.unboxedCell(),p));
    header.argumentCountIncludingThis=5;
    CHECK(!frame->thisValue()&&!frame->argument(0)&&!frame->setArgument(0,JSValue(1)));
    header.argumentCountIncludingThis=1;CHECK(frame->argument(0)->isUndefined());
    CHECK(frame->setArgumentCountIncludingThis(3));
    std::free(raw);
    std::puts("newlib JSC register slots and typed frame metadata passed");
    return 1;
}
