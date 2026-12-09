/* Resident allocation and failure paths for the no-exceptions C++ runtime. */
#include <new>
#include <cstdlib>
#include <exception>
#include <malloc.h>
#include <reent.h>

namespace std 
{
	const nothrow_t nothrow{}; 

	[[noreturn]] void terminate() noexcept { std::abort(); }
}

extern "C" 
{ 
	void *__dso_handle=&__dso_handle; 

	[[noreturn]] void __cxa_bad_cast() { std::abort(); }
	[[noreturn]] void __cxa_bad_typeid() { std::abort(); }
}

static void *Allocate(std::size_t size,std::size_t alignment,bool optional)
{
	void *p = alignment ? _memalign_r(__getreent(),alignment,size) : std ::malloc(size);
	if(!p && !optional) std::abort();
	return p;
}

void *operator new(std::size_t n)
{
	return Allocate(n,0,false);
}

void *operator new[](std::size_t n)
{
	return Allocate(n,0,false);
}

void *operator new(std::size_t n,const std::nothrow_t &) noexcept
{
	return Allocate(n,0,true);
}

void *operator new[](std::size_t n,const std::nothrow_t &) noexcept
{
	return Allocate(n,0,true);
}

void *operator new(std::size_t n,std::align_val_t a)
{
	return Allocate(n,static_cast<std::size_t>(a),false);
}

void *operator new[](std::size_t n,std::align_val_t a)
{
	return Allocate(n,static_cast<std::size_t>(a),false);
}

void *operator new(std::size_t n,std::align_val_t a,const std::nothrow_t &) noexcept
{
	return Allocate(n,static_cast<std::size_t>(a),true);
}

void *operator new[](std::size_t n,std::align_val_t a,const std::nothrow_t &) noexcept
{
	return Allocate(n,static_cast<std::size_t>(a),true);
}

void operator delete(void *p) noexcept
{
	std::free(p);
}

void operator delete[](void *p) noexcept
{
	std::free(p);
}

void operator delete(void *p,std::size_t) noexcept
{
	std::free(p);
}

void operator delete[](void *p,std::size_t) noexcept
{
	std::free(p);
}

void operator delete(void *p,const std::nothrow_t &) noexcept
{
	std::free(p);
}

void operator delete[](void *p,const std::nothrow_t &) noexcept
{
	std::free(p);
}

void operator delete(void *p,std::align_val_t) noexcept
{
	std::free(p);
}

void operator delete[](void *p,std::align_val_t) noexcept
{
	std::free(p);
}

void operator delete(void *p,std::size_t,std::align_val_t) noexcept
{
	std::free(p);
}

void operator delete[](void *p,std::size_t,std::align_val_t) noexcept
{
	std::free(p);
}

void operator delete(void *p,std::align_val_t,const std::nothrow_t &) noexcept
{
	std::free(p);
}

void operator delete[](void *p,std::align_val_t,const std::nothrow_t &) noexcept
{
	std::free(p);
}

