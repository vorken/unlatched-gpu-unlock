/* Modified for Unlatched, 2026-11-27: Windows integration/publication preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#define pr_info(...) fprintf(stderr, __VA_ARGS__)
#define pr_err(...) fprintf(stderr, __VA_ARGS__)
