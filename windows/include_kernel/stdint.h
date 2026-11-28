/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Kernel build of the engine. The WDK's km/crt set has no stdint.h, and the
 * compiler's own copy pulls the user-mode runtime header into kernel
 * translation units. Types only: size_t, ptrdiff_t, intptr_t and uintptr_t
 * already come from km/crt/crtdefs.h.
 */
#ifndef GU_KERNEL_STDINT_H
#define GU_KERNEL_STDINT_H
typedef signed char int8_t;
typedef short int16_t;
typedef int int32_t;
typedef __int64 int64_t;
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned __int64 uint64_t;
#endif
