#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H

#include <stddef.h>
#include <stdint.h>

#define BYTE_ORDER LITTLE_ENDIAN
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_CTYPE_H 1
#define LWIP_NO_UNISTD_H 1
#define LWIP_CONST_CAST(target_type, value) ((target_type)(value))
#define LWIP_PLATFORM_DIAG(message) do { (void)0; } while (0)
#define LWIP_PLATFORM_ASSERT(message) do { (void)(message); } while (0)
#define PACK_STRUCT_BEGIN
#define PACK_STRUCT_END
#define PACK_STRUCT_STRUCT __attribute__((packed))
#define PACK_STRUCT_FIELD(field) field
#define PACK_STRUCT_FLD_8(field) field
#define PACK_STRUCT_FLD_S(field) field
#define X8_F "02x"
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "zu"

#ifndef INT_MAX
#define INT_MAX 2147483647
#endif
/* Integer rounding of pointer-valued capabilities loses provenance. */
#define LWIP_MEM_ALIGN(p) ((void *)((unsigned char *)(p) + \
    ((MEM_ALIGNMENT - (__builtin_cheri_address_get(p) % MEM_ALIGNMENT)) % MEM_ALIGNMENT)))

typedef unsigned int sys_prot_t;

#endif