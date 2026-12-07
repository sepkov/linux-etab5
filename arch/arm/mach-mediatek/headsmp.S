/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * MT6592 dual-cluster secondary CPU entry trampoline.
 *
 * Cluster 1 cores (MPIDR Aff1 != 0) must clear ACINACTM in MP1_AXI_CONFIG
 * and enable CCI-400 SI3 snooping/DVM before entering secondary_startup_arm
 * with the MMU off.
 */

#include <linux/linkage.h>
#include <linux/init.h>

	.arm

ENTRY(mt6592_secondary_startup)
	mrc	p15, 0, r0, c0, c0, 5		@ MPIDR
	ubfx	r0, r0, #8, #4			@ Cluster ID (Aff1)
	cmp	r0, #0
	beq	1f

	ldr	r2, =0x10200118			@ MP1_AXI_CONFIG
	ldr	r1, [r2]
	bic	r1, r1, #0x10			@ clear ACINACTM
	str	r1, [r2]

	ldr	r2, =0x10394000			@ CCI400_SI3_SNOOP_CONTROL
	ldr	r1, [r2]
	orr	r1, r1, #0x3			@ SNOOP_REQ | DVM_MSG_REQ
	str	r1, [r2]

	ldr	r2, =0x1039000c			@ CCI400_STATUS
0:
	dsb
	ldr	r1, [r2]
	tst	r1, #1				@ CHANGE_PENDING
	bne	0b

1:
	b	secondary_startup_arm
ENDPROC(mt6592_secondary_startup)
