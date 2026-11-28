/* SPDX-License-Identifier: GPL-2.0-only */
/* Kernel build of the engine: the WDK's km/crt set has no stdbool.h. */
#ifndef GU_KERNEL_STDBOOL_H
#define GU_KERNEL_STDBOOL_H
#define bool _Bool
#define true 1
#define false 0
#define __bool_true_false_are_defined 1
#endif
