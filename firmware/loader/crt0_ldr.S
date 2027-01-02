/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Felucca update loader entry. The SPL decompresses the loader to its load
 * address (0x01C0A800) and calls its first byte. Interrupts off,
 * our own stacks, clear .bss, then C. Never returns. */
	.section .text.crt0,"ax",@progbits
	.globl _start
_start:
	goto 1f
#if COMPUTE_SERVICE_V3
    .ascii "FELUCCA-LOADER-1"
#if FROM_LIB6 && COMPUTE_MODERN
    .ascii "RFS8"
#elif FROM_LIB6
    .ascii "RFS7"
#elif COMPUTE_MODERN
    .ascii "RFS5"
#else
    .ascii "RFS2"
#endif
#elif COMPUTE_STOCK
    .ascii "COMPUTE-STOCK-20"
#else
	.ascii "FELUCCA-LOADER-1"	/* 16 bytes: Felucca recognises its loader in a package by this */
#if COMPUTE_LIB6 && COMPUTE_MODERN
    .ascii "UFS8"
#elif COMPUTE_LIB6
    .ascii "UFS7"
#elif COMPUTE_MODERN
    .ascii "UFS6"
#elif COMPUTE_UNIFIED
    .ascii "UFS5"
#endif
#if COMPUTE_LIB6
    .ascii "OTR1"
#endif
#endif
	.balign 2
1:	cli
	sp = _stack_top
	ssp = _sstack_top
	call ldr_cstart
	goto .
