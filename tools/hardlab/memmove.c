// SPDX-License-Identifier: GPL-3.0-only
// LLVM 23 lowers potentially overlapping struct assignments to memmove.
#include <stdint.h>
void *memmove(void *dst, const void *src, unsigned n)
{
    volatile unsigned char *d=dst;
    const volatile unsigned char *s=src;
    if ((uintptr_t)d>(uintptr_t)s) {
        while (n) { --n; d[n]=s[n]; }
    } else {
        for (unsigned i=0;i<n;++i) d[i]=s[i];
    }
    return dst;
}
