// SPDX-License-Identifier: GPL-2.0+
/*
 * troot_upgrade - reflash tRoot's boot SPI-NOR via the HPI mailbox to tRoot.
 * Stages the blob at both tRoot shmem windows; troot_upgrade.c is the UEFI app twin.
 * Copyright (c) 2026 SiMa.ai
 */

#include <command.h>
#include <cpu_func.h>
#include <lmb.h>
#include <vsprintf.h>
#include <asm/io.h>
#include <dm/ofnode.h>
#include <linux/delay.h>
#include <linux/string.h>

#include "troot_hpi.h"

/* One place the blob is staged: a host address tRoot may see as its shmem */
struct stage {
	u64 base;
	ulong len;	/* reserved in the LMB */
};

static struct stage stages[2];
static int nstages;
static u32 prev_hs;	/* a DONE/trace word an earlier run left at a window */

static inline u32 hpi_rd(u32 off)	{ return readl((void __iomem *)(HPI_BASE + off)); }
static inline void hpi_wr(u32 off, u32 v) { writel(v, (void __iomem *)(HPI_BASE + off)); }
static void hpi_delay_ms(void)		{ mdelay(1); }
static inline void *shm_ptr(u64 base, ulong off) { return (void *)(uintptr_t)(base + off); }

/* The ARC core is not cache-coherent with the A65 */
static void shm_flush(u64 start, ulong len)
{
	flush_dcache_range(start & ~0x3fULL, (start + len + 0x3f) & ~0x3fULL);
}

static void shm_inval(u64 start, ulong len)
{
	invalidate_dcache_range(start & ~0x3fULL, (start + len + 0x3f) & ~0x3fULL);
}

/* The DT's base is the 8 GB-window address (SHMEM_BASE_8G) */
static u64 get_shmem_base(void)
{
	ofnode node = ofnode_by_compatible(ofnode_null(),
					   "simaai,modalix-hpi-client");
	u64 base;

	if (ofnode_valid(node) &&
	    !ofnode_read_u64_index(node, "simaai,fixed-shmem", 0, &base))
		return base;

	printf("troot_upgrade: no simaai,fixed-shmem in DT, using 0x%lx\n",
	       SHMEM_BASE_8G);
	return SHMEM_BASE_8G;
}

static void hpi_dump(const char *when)
{
	printf("  HPI[%s] IRQ_STAT=%08x  HOST_MB p0=%08x p1=%08x own=%08x  CPU_MB p0=%08x p1=%08x own=%08x\n",
	       when, hpi_rd(HPI_CPU_IRQ_STAT),
	       hpi_rd(HPI_HOST_MB_P0), hpi_rd(HPI_HOST_MB_P1), hpi_rd(HPI_HOST_MB_OWN),
	       hpi_rd(HPI_CPU_MB_P0), hpi_rd(HPI_CPU_MB_P1), hpi_rd(HPI_CPU_MB_OWN));
}

static u32 hs_read(const struct stage *st)
{
	shm_inval(st->base, 0x40);
	return readl(shm_ptr(st->base, SPI_HS_OFF));
}

/* Bytes verified so far: tRoot streams its flash read-back into the ring
 * (cleared at staging), so the ring prefix matching the blob = verify progress. */
static ulong verify_progress(const struct stage *st, ulong size)
{
	const u8 *blob = shm_ptr(st->base, SPI_BLOB_OFF);
	const u8 *rb = shm_ptr(st->base, SPI_READBACK_OFF);
	ulong n = 0, chunk;

	shm_inval(st->base + SPI_READBACK_OFF, size);
	while (n < size) {
		chunk = (size - n > 0x1000) ? 0x1000 : size - n;
		if (memcmp(blob + n, rb + n, chunk))
			break;
		n += chunk;
	}
	return n;
}

/* Reserve the window [base, read-back end) and stage blob + size + GO in it.
 * Returns 0, or -1 if that range is not free RAM (nothing written then). */
static int stage_at(struct stage *st, u64 base, ulong src, ulong size,
		    int verbose)
{
	ulong len = SPI_READBACK_OFF + size;
	u32 hs;

	if (lmb_alloc_addr(base, len) != base) {
		if (verbose)
			printf("troot_upgrade: skipping shmem 0x%llx: not free RAM\n",
			       base);
		return -1;
	}
	st->base = base;
	st->len = len;
	hs = hs_read(st);
	if (hs == SPI_HS_DONE || SPI_HS_TRACE(hs))
		prev_hs = hs;

	memmove(shm_ptr(base, SPI_BLOB_OFF), (void *)src, size);
	writel(size, shm_ptr(base, 0));
	/* "go" for tRoot; also clears a stale DONE word from a previous run */
	writel(SPI_HS_RUNNING, shm_ptr(base, SPI_HS_OFF));
	/* clear the read-back ring so verify progress/compare see fresh data */
	memset(shm_ptr(base, SPI_READBACK_OFF), 0, size);
	shm_flush(base, 0x40);
	shm_flush(base + SPI_BLOB_OFF, size);
	shm_flush(base + SPI_READBACK_OFF, size);

	if (verbose)
		printf("troot_upgrade: staged 0x%lx bytes at 0x%llx\n",
		       size, base + SPI_BLOB_OFF);
	return 0;
}

static void unstage(void)
{
	int i;
	u32 hs;

	for (i = 0; i < nstages; i++) {
		/* zero size, and "go" back to an earlier run's word if tRoot never
		 * took it: no later request finds this blob, a later run sees why */
		hs = hs_read(&stages[i]);
		writel(0, shm_ptr(stages[i].base, 0));
		if (hs == SPI_HS_RUNNING)
			writel(prev_hs, shm_ptr(stages[i].base, SPI_HS_OFF));
		shm_flush(stages[i].base, 0x40);
		lmb_free(stages[i].base, stages[i].len);
	}
	nstages = 0;
}

static int do_troot_upgrade(struct cmd_tbl *cmdtp, int flag, int argc,
			    char *const argv[])
{
	struct stage *act = NULL;
	u64 bases[2], only = 0;
	ulong src, size, prog, i, done_ms, last_print = 0;
	int dry = 0, verbose = 0, accepted = 0, nbases, k, mapped;
	u32 p0, p1, hs;

	/* optional leading flags: -n dry-run (stage only), -v verbose regs,
	 * -s <shmem> stage at that address only */
	while (argc > 1 && argv[1][0] == '-') {
		const char *p = &argv[1][1];

		if (!strcmp(p, "s")) {
			if (argc < 3)
				return CMD_RET_USAGE;
			only = hextoul(argv[2], NULL);
			if (!only)
				return CMD_RET_USAGE;
			if (!SHMEM_FITS_STU(only)) {
				printf("troot_upgrade: bad -s address (must fit one 512 MiB window)\n");
				return CMD_RET_FAILURE;
			}
			argc -= 2;
			argv += 2;
			continue;
		}
		for (; *p; p++) {
			if (*p == 'n')
				dry = 1;
			else if (*p == 'v')
				verbose = 1;
			else
				return CMD_RET_USAGE;
		}
		argc--;
		argv++;
	}

	if (argc != 3)
		return CMD_RET_USAGE;

	src  = hextoul(argv[1], NULL);
	size = hextoul(argv[2], NULL);
	if (!size || size > TROOT_MAX_SIZE) {
		printf("troot_upgrade: bad size 0x%lx (max 0x%x)\n",
		       size, TROOT_MAX_SIZE);
		return CMD_RET_FAILURE;
	}

	if (only) {
		bases[0] = only;
		nbases = 1;
	} else {
		bases[0] = SHMEM_BASE_4G;
		bases[1] = get_shmem_base();
		nbases = bases[1] == bases[0] ? 1 : 2;
	}

	nstages = 0;
	prev_hs = 0;
	for (k = 0; k < nbases; k++)
		if (!stage_at(&stages[nstages], bases[k], src, size, verbose))
			nstages++;
	if (!nstages) {
		printf("troot_upgrade: nowhere to stage the blob; nothing sent.\n");
		return CMD_RET_FAILURE;
	}

	if (verbose)
		hpi_dump("pre ");

	if (dry) {
		printf("troot_upgrade: dry-run - would send SHMEM_MAP, then HOST_MB_P0=0x%08x, doorbell CTRL=0x2. Not sent.\n",
		       SIMA_HPI_MSG_UPGRADE_SPI);
		if (hpi_rd(HPI_HOST_MB_OWN) & 0x1)
			printf("troot_upgrade: HOST_MB_OWN is set -- tRoot has not picked up an earlier\n"
			       "  request, so a real run would not be accepted.\n");
		else
			printf("troot_upgrade: HOST_MB_OWN is clear -- tRoot's mailbox is free.\n");
		unstage();
		return CMD_RET_SUCCESS;
	}

	/* A reply left over from an earlier exchange would read as the answer
	 * to this one: take it now. */
	if (hpi_take_reply(&p0, &p1) && verbose)
		printf("troot_upgrade: dropped a stale tRoot message p0=%08x p1=%08x\n",
		       p0, p1);

	/* tRoot's default window may not exist on this board: point it at the
	 * first staged one. */
	mapped = shmem_map(stages[0].base);
	if (mapped < 0) {
		printf("troot_upgrade: tRoot did NOT take SHMEM_MAP (HOST_MB_OWN still set).\n%s",
		       not_taken_advice(prev_hs));
		unstage();
		return CMD_RET_FAILURE;
	}
	if (verbose)
		printf(mapped ? "troot_upgrade: tRoot reads the staged window\n" :
		       "troot_upgrade: no SHMEM_MAP ACK, using tRoot's fixed windows\n");

	/* Send the request and ring the doorbell (sequence from swsoc-hpidrv
	 * hpi_drv.c). */
	hpi_post(SIMA_HPI_MSG_UPGRADE_SPI, 0);

	if (verbose) {
		hpi_dump("sent");
		printf("troot_upgrade: asking tRoot to reflash SPI...\n");
	}

	/* Acceptance = HOST_MB_OWN clearing when tRoot picks up the mailbox. */
	for (i = 0; i < ACCEPT_TIMEOUT_MS; i++) {
		if (!(hpi_rd(HPI_HOST_MB_OWN) & 0x1)) {
			accepted = 1;
			break;
		}
		mdelay(1);
	}

	if (verbose)
		hpi_dump("post");

	if (!accepted) {
		printf("troot_upgrade: tRoot did NOT accept the request (HOST_MB_OWN still set).\n"
		       "  Is tRoot alive/idle? SPI unchanged -- safe to retry.\n");
		if (mapped > 0)
			shmem_unmap();
		unstage();
		return CMD_RET_FAILURE;
	}

	printf("troot_upgrade: request accepted, waiting for tRoot to start...\n");

	/* Wait for DONE in whichever window tRoot moves off "go"; a successful
	 * reflash never replies, so any reply means tRoot is not writing. */
	done_ms = DONE_TIMEOUT_MS(size);
	for (i = 0; i < done_ms; i++) {
		for (k = 0; !act && k < nstages; k++) {
			hs = hs_read(&stages[k]);
			if (hs != SPI_HS_RUNNING)
				act = &stages[k];
		}
		if (act) {
			hs = hs_read(act);
			if (hs == SPI_HS_DONE || hs_halt_reason(hs))
				break;
		}

		if (hpi_take_reply(&p0, &p1) &&
		    !(p0 == HPI_TOKEN_P0 && p1 == HPI_TOKEN_P1)) {
			if (act) {
				printf("troot_upgrade: tRoot replied p0=%08x after it started writing (hs=0x%08x).\n"
				       "  Do NOT power-cycle. Retry the upgrade, or recover externally.\n",
				       p0, hs_read(act));
				unstage();
				return CMD_RET_FAILURE;
			}
			if (p0 == SIMA_HPI_MSG_INVALID)
				printf("troot_upgrade: tRoot REFUSED the request (reply INVALID): it found no\n"
				       "  valid size at its shmem. Its console says why.\n");
			else
				printf("troot_upgrade: tRoot gave up before starting (reply %08x): it never saw the staged blob.\n",
				       p0);
			printf("  Nothing was erased -- SPI unchanged, safe to retry.\n");
			if (mapped > 0)
				shmem_unmap();
			unstage();
			return CMD_RET_FAILURE;
		}

		mdelay(1);
		/* sample every 1s: verify is short and prints as soon as it
		 * starts; erase/program keeps the quieter 10s cadence */
		if ((i % 1000) || !i)
			continue;
		prog = act ? verify_progress(act, size) : 0;
		if (prog >= 0x1000) {
			printf("... verifying %lu%%\n", prog * 100 / size);
			last_print = i;
		} else if (i - last_print >= 10000) {
			if (!act)
				printf("... waiting for tRoot to pick up the blob\n");
			else if (verbose)
				printf("... erasing/programming (hs=0x%08x)\n",
				       hs_read(act));
			else
				printf("... erasing/programming\n");
			last_print = i;
		}
	}

	if (!act) {
		printf("troot_upgrade: TIMEOUT - tRoot never picked up the blob (handshake still\n"
		       "  \"go\" at every staging). Nothing was erased -- SPI unchanged.\n");
		if (mapped > 0)
			shmem_unmap();
		unstage();
		return CMD_RET_FAILURE;
	}

	hs = hs_read(act);
	if (hs_halt_reason(hs)) {
		printf("troot_upgrade: tRoot HALTED: %s (hs=0x%08x).\n" TROOT_HALTED_ADVICE,
		       hs_halt_reason(hs), hs);
		unstage();
		return CMD_RET_FAILURE;
	}
	if (hs != SPI_HS_DONE) {
		printf("troot_upgrade: TIMEOUT waiting for done word (hs=0x%08x).\n"
		       "  tRoot may still be flashing -- do NOT power-cycle; re-check with:\n"
		       "    md.l 0x%llx 1   (expect 0x%08x)\n",
		       hs, act->base + SPI_HS_OFF, SPI_HS_DONE);
		/* left staged: tRoot may still be reading the blob */
		return CMD_RET_FAILURE;
	}

	/* Data match: compare tRoot's flash read-back against the input blob. */
	shm_inval(act->base + SPI_READBACK_OFF, size);
	if (memcmp(shm_ptr(act->base, SPI_BLOB_OFF),
		   shm_ptr(act->base, SPI_READBACK_OFF), size)) {
		unstage();
		printf("troot_upgrade: DATA MATCH FAILED - flash read-back differs from blob.\n"
		       TROOT_HALTED_ADVICE);
		return CMD_RET_FAILURE;
	}
	unstage();

	printf("troot_upgrade: SUCCESS - SPI reflashed and read-back verified (0x%lx bytes).\n",
	       size);
	return CMD_RET_SUCCESS;
}

U_BOOT_CMD(troot_upgrade, 7, 0, do_troot_upgrade,
	"reflash tRoot boot SPI-NOR via the HPI mailbox to tRoot",
	"[-n] [-v] [-s <shmem>] <blob_addr> <size>\n"
	"    - hand troot_blob.be (already at <blob_addr>, length <size> hex) to\n"
	"      tRoot over HPI; tRoot erases+writes its boot SPI-NOR and verifies.\n"
	"      -n  dry-run: stage the blob and print the request, do not send it\n"
	"      -v  verbose: dump the HPI mailbox registers around the exchange\n"
	"      -s  stage only at this shmem address (default: both 0x1107500000\n"
	"          and the DT's simaai,fixed-shmem, whichever tRoot's DDR window shows)\n"
	"      e.g.  fatload usb 0:1 ${loadaddr} troot_blob.be\n"
	"            troot_upgrade ${loadaddr} ${filesize}");
