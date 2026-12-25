#ifndef MOTECH_PROFILER_XRAY_ABI_H
#define MOTECH_PROFILER_XRAY_ABI_H

#include <stddef.h>
#include <stdint.h>

/* The C ABI of the XRay runtime. Its own header is C++. */

int __xray_set_handler(void (*handler)(int32_t function, int type));
int __xray_remove_handler(void);
int __xray_patch(void);
int __xray_unpatch(void);
size_t __xray_max_function_id(void);

#endif
