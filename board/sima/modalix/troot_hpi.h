/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * tRoot SPI-NOR upgrade over the HPI mailbox: register map, shmem layout and
 * mailbox protocol, shared by the troot_upgrade command and troot_upgrade.efi.
 * Copyright (c) 2026 SiMa.ai
 */

#ifndef __TROOT_HPI_H
#define __TROOT_HPI_H

#include <linux/errno.h>

/* HPI mailbox registers, host (A65) view -- DT hpi-controller@0x0f0f1000 */
#define HPI_BASE		0x0f0f1000UL
#define HPI_CPU_IRQ_STAT	0x14
#define HPI_HOST_MB_P0		0x30	/* host -> tRoot, param0 */
#define HPI_HOST_MB_P1		0x34	/* host -> tRoot, param1 */
#define HPI_HOST_MB_CTRL	0x38	/* write 0x2 = doorbell  */
#define HPI_HOST_MB_OWN		0x3c	/* tRoot clears on pickup */
#define HPI_CPU_MB_P0		0x40	/* tRoot -> host mailbox */
#define HPI_CPU_MB_P1		0x44
#define HPI_CPU_MB_OWN		0x4c

#define HPI_IRQ_MB_MSG		(1u << 16)	/* IRQ_STAT: tRoot -> host message waiting */
#define HPI_IRQ_MB_RTN		(1u << 17)	/* IRQ_STAT: tRoot took the host message */
#define HPI_CPU_MB_RELEASE	0x1		/* CPU_MB_OWN: hand the mailbox back */

#define SIMA_HPI_MSG_INVALID		0x10000009
#define SIMA_HPI_MSG_UPGRADE_SPI	0x1000000E
#define SIMA_HPI_MSG_SHMEM_MAP		0x10000012
#define SIMA_HPI_MSG_SHMEM_MAP_ACK	0x10000013
#define SIMA_HPI_MSG_SHMEM_UNMAP	0x10000014
/* tRoot's "your turn" token; carries no reply */
#define HPI_TOKEN_P0		0xdeadbeef
#define HPI_TOKEN_P1		0xbeefdead

/* tRoot's fixed shmem window (0x57500000, host view): base from the DT
 * hpi_client node "simaai,fixed-shmem"; size u32 at +0, blob at +0x200. */
/* The same tRoot address lands at the 8G window (tRoot before TF-A) or the 4G
 * one (TF-A-era tRoot, window open until ATF_LOAD_DONE) at the U-Boot prompt. */
#define SHMEM_BASE_8G		0x1207500000UL	/* hpi_api.h MODALIX fallback */
#define SHMEM_BASE_4G		0x1107500000UL
#define HPI_STU_ID		4		/* STU window carrying tRoot's shmem */
#define STU_SEG_SIZE		0x20000000UL	/* a mapped window stays inside one */
#define SPI_HS_OFF		0x04
#define SPI_BLOB_OFF		0x200
#define SPI_READBACK_OFF	(SPI_BLOB_OFF + 0x1000000) /* dvboot write_spi.h */
/* 16 MiB (hpi_api.h MODALIX): the blob ends where tRoot's read-back ring
 * starts. U-Boot builds before this capped it at 4 MiB. */
#define TROOT_MAX_SIZE		(SPI_READBACK_OFF - SPI_BLOB_OFF)
/* SHMEM_MAP maps one STU segment: a -s window must not cross into the next */
#define SHMEM_FITS_STU(b)	(((b) & (STU_SEG_SIZE - 1)) + SPI_READBACK_OFF + \
				 TROOT_MAX_SIZE <= STU_SEG_SIZE)

#define SPI_HS_RUNNING		0x11223344
#define SPI_HS_DONE		0x66778899
/* dvboot spi_xip.h: tRoot traces its flashing as 0xabcdXXXX and halts with an
 * 0xabcdeNee code. Once it has taken the blob it answers HPI never again. */
#define SPI_HS_TRACE(hs)	(((hs) >> 16) == 0xabcd)
#define SPI_HS_ERASE_TIMEOUT	0xabcde1ee
#define SPI_HS_PGM_TIMEOUT	0xabcde2ee
#define SPI_HS_RX_DEAD		0xabcde3ee
#define TROOT_HALTED_ADVICE \
	"  tRoot answers nothing until reset, and the SPI may not boot. Do NOT\n" \
	"  power-cycle or reset: reflash the SPI externally first.\n"

#define ACCEPT_TIMEOUT_MS	10000		/* tRoot picking up the mailbox */
#define XFER_TIMEOUT_MS		5000		/* tRoot's reply to a mailbox request */
#define TOKEN_TIMEOUT_MS	1000		/* its "your turn" token after the reply */
/* full SPI erase+write+verify: 5 min per started 4 MiB of blob */
#define DONE_TIMEOUT_MS(size)	(300000UL * (((size) + 0x3fffff) / 0x400000))

/* The mailbox protocol below is shared by both; each includer defines these */
static u32 hpi_rd(u32 off);
static void hpi_wr(u32 off, u32 v);
static void hpi_delay_ms(void);

/* Take a pending tRoot -> host message and release the mailbox, in the kernel's
 * simaai-hpi ISR order. Returns 1 with p0/p1 filled in, 0 if nothing waits. */
static int hpi_take_reply(u32 *p0, u32 *p1)
{
	if (!(hpi_rd(HPI_CPU_IRQ_STAT) & HPI_IRQ_MB_MSG))
		return 0;
	*p0 = hpi_rd(HPI_CPU_MB_P0);
	*p1 = hpi_rd(HPI_CPU_MB_P1);
	hpi_wr(HPI_CPU_MB_OWN, HPI_CPU_MB_RELEASE);
	/* MB_RTN too, as the kernel clears it: Linux's HPI startup reads any bit
	 * left in IRQ_STAT as "wait for a token" */
	hpi_wr(HPI_CPU_IRQ_STAT, HPI_IRQ_MB_MSG | HPI_IRQ_MB_RTN);
	return 1;
}

static void hpi_post(u32 p0, u32 p1)
{
	hpi_wr(HPI_HOST_MB_P0, p0);
	hpi_wr(HPI_HOST_MB_P1, p1);
	hpi_wr(HPI_HOST_MB_CTRL, 0x2);
}

/* tRoot sends a "your turn" token after each message the host releases; the
 * kernel posts its next request only after it. */
static void hpi_wait_token(void)
{
	u32 i, t0, t1;

	for (i = 0; i < TOKEN_TIMEOUT_MS && !hpi_take_reply(&t0, &t1); i++)
		hpi_delay_ms();
}

/* Post p0/p1, wait for tRoot's reply (skipping tokens), then the token after it.
 * -EBUSY: tRoot never took the request; -ETIMEDOUT: it took it but never replied. */
static int hpi_xfer(u32 p0, u32 p1, u32 *r0, u32 *r1)
{
	u32 i;

	if (hpi_rd(HPI_HOST_MB_OWN) & 0x1)
		return -EBUSY;
	hpi_post(p0, p1);
	for (i = 0; hpi_rd(HPI_HOST_MB_OWN) & 0x1; i++) {
		if (i >= ACCEPT_TIMEOUT_MS)
			return -EBUSY;
		hpi_delay_ms();
	}
	for (i = 0; !hpi_take_reply(r0, r1) ||
	     (*r0 == HPI_TOKEN_P0 && *r1 == HPI_TOKEN_P1); i++) {
		if (i >= XFER_TIMEOUT_MS)
			return -ETIMEDOUT;
		hpi_delay_ms();
	}
	hpi_wait_token();
	return 0;
}

/* Point tRoot's shmem at base. 1 = mapped; 0 = no ACK, so keep tRoot's fixed
 * windows as the kernel does; -1 = tRoot's mailbox never took the request. */
static int shmem_map(u64 base)
{
	u32 p0, p1;
	int ret = hpi_xfer(SIMA_HPI_MSG_SHMEM_MAP,
			   (u32)((base >> 8) & ~0xfULL) | HPI_STU_ID, &p0, &p1);

	if (ret == -EBUSY)
		return -1;
	return !ret && p0 == SIMA_HPI_MSG_SHMEM_MAP_ACK;
}

/* Give tRoot's window back before giving up; best effort. Not once tRoot has
 * taken the blob: it then masks interrupts and never answers HPI again. */
static void shmem_unmap(void)
{
	u32 p0, p1;

	hpi_wait_token();
	hpi_xfer(SIMA_HPI_MSG_SHMEM_UNMAP, HPI_STU_ID, &p0, &p1);
}

/* Why tRoot gave up flashing, or NULL if hs is not one of its halt codes */
static const char *hs_halt_reason(u32 hs)
{
	switch (hs) {
	case SPI_HS_ERASE_TIMEOUT:
		return "chip erase never finished";
	case SPI_HS_PGM_TIMEOUT:
		return "page program stuck busy";
	case SPI_HS_RX_DEAD:
		return "SPI status reads return nothing";
	}
	return NULL;
}

/* Advice when tRoot ignores the mailbox, from the word an earlier run left */
static const char *not_taken_advice(u32 prev_hs)
{
	if (prev_hs == SPI_HS_DONE)
		return "  An earlier upgrade finished and left tRoot halted: reset if it\n"
		       "  reported SUCCESS, else reflash the SPI externally first.\n";
	if (SPI_HS_TRACE(prev_hs))
		return "  An earlier upgrade left tRoot mid-flash or halted.\n"
		       TROOT_HALTED_ADVICE;
	return "  Is tRoot alive/idle? SPI unchanged -- safe to retry.\n";
}

#endif /* __TROOT_HPI_H */
