// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>
#include <stdarg.h>
/* snprintf length semantics; SIZE_MAX for unsupported/invalid formats. */
size_t GuFormatV(char *Destination, size_t Capacity, const char *Format, va_list Args);
