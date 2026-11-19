// SPDX-License-Identifier: GPL-2.0+
/*
 * troot_upgrade - UEFI application version of the troot_upgrade command.
 *
 * Same HPI exchange with tRoot, but loaded from disk and run with bootefi, so
 * U-Boot builds already deployed (whose troot_upgrade stops at 4 MiB) can hand
 * tRoot a bigger blob. Arguments are taken from ${bootargs}:
 *
 *   load usb 0:1 ${rbaddr} troot_blob.be && setenv blobsize ${filesize}
 *   load usb 0:1 ${kernel_addr} troot_upgrade.efi
 *   setenv bootargs "${rbaddr} ${blobsize}"	# [-n] [-v] [-s <shmem>]
 *   bootefi ${kernel_addr}:${filesize} ${fdtcontroladdr}
 *
 * Not ${scriptaddr}: a recovery script running from there would be
 * overwritten. And pass the DT: without one bootefi takes ${fdt_addr}, where
 * the boot script loads the kernel DTB, so it is empty at this point.
 *
 * tRoot reads the blob through a DDR window whose host address depends on the
 * tRoot generation (see SHMEM_BASE_4G/_8G in troot_hpi.h), so the blob is
 * staged at both and the one tRoot picks up is followed; -s stages at one
 * address only. A candidate that is not free RAM (e.g. the 8 GB address on an
 * 8 GB SoM) is skipped.
 *
 * Copyright (c) 2026 SiMa.ai
 */

#include <efi_api.h>
#include <linux/string.h>
#include "troot_hpi.h"

static const efi_guid_t loaded_image_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;

static struct efi_boot_services *bs;
static struct efi_simple_text_output_protocol *con_out;

/* One place the blob is staged: a host address tRoot may see as its shmem */
struct stage {
	u64 base;
	efi_uintn_t pages;	/* allocated */
};

static struct stage stages[2];
static int nstages;
static u32 prev_hs;	/* a DONE/trace word an earlier run left at a window */

static void print(const char *s)
{
	u16 buf[64];
	int n = 0;

	for (; *s; s++) {
		if (*s == '\n')
			buf[n++] = '\r';
		buf[n++] = *s;
		if (n >= (int)(sizeof(buf) / sizeof(buf[0])) - 2) {
			buf[n] = 0;
			con_out->output_string(con_out, buf);
			n = 0;
		}
	}
	buf[n] = 0;
	con_out->output_string(con_out, buf);
}

/* @width: minimum number of hex digits, 0 for decimal */
static void print_num(u64 v, int width)
{
	char buf[24], *p = buf + sizeof(buf) - 1;
	unsigned int base = width ? 16 : 10;
	int n;

	*p = 0;
	for (n = 0; v || !n || n < width; n++) {
		*--p = "0123456789abcdef"[v % base];
		v /= base;
	}
	if (base == 16) {
		*--p = 'x';
		*--p = '0';
	}
	print(p);
}

/* Same cache maintenance as U-Boot's armv8 flush/invalidate_dcache_range:
 * the ARC core is not cache-coherent with the A65. */
static void dcache_range(u64 start, u64 end, int flush)
{
	u64 ctr, line;

	asm volatile("mrs %0, ctr_el0" : "=r" (ctr));
	line = 4UL << ((ctr >> 16) & 0xf);
	for (start &= ~(line - 1); start < end; start += line) {
		if (flush)
			asm volatile("dc civac, %0" : : "r" (start) : "memory");
		else
			asm volatile("dc ivac, %0" : : "r" (start) : "memory");
	}
	asm volatile("dsb sy" : : : "memory");
}

static inline u32 rd32(u64 addr)
{
	return *(volatile u32 *)(uintptr_t)addr;
}

static inline void wr32(u64 addr, u32 v)
{
	asm volatile("dsb sy" : : : "memory");	/* as writel() */
	*(volatile u32 *)(uintptr_t)addr = v;
}

static inline u32 hpi_rd(u32 off)	{ return rd32(HPI_BASE + off); }
static inline void hpi_wr(u32 off, u32 v) { wr32(HPI_BASE + off, v); }
static void hpi_delay_ms(void)		{ bs->stall(1000); }
static inline void *shm_ptr(u64 base, ulong off) { return (void *)(uintptr_t)(base + off); }

static void hpi_dump(const char *when)
{
	print("  HPI[");
	print(when);
	print("] IRQ_STAT=");
	print_num(hpi_rd(HPI_CPU_IRQ_STAT), 8);
	print("  HOST_MB p0=");
	print_num(hpi_rd(HPI_HOST_MB_P0), 8);
	print(" p1=");
	print_num(hpi_rd(HPI_HOST_MB_P1), 8);
	print(" own=");
	print_num(hpi_rd(HPI_HOST_MB_OWN), 8);
	print("  CPU_MB p0=");
	print_num(hpi_rd(HPI_CPU_MB_P0), 8);
	print(" p1=");
	print_num(hpi_rd(HPI_CPU_MB_P1), 8);
	print(" own=");
	print_num(hpi_rd(HPI_CPU_MB_OWN), 8);
	print("\n");
}

static u32 hs_read(const struct stage *st)
{
	dcache_range(st->base, st->base + 0x40, 0);
	return rd32(st->base + SPI_HS_OFF);
}

/* Bytes verified so far: tRoot streams its flash read-back into the ring
 * (cleared at staging), so the ring prefix matching the blob = verify progress. */
static u64 verify_progress(const struct stage *st, u64 size)
{
	const u8 *blob = shm_ptr(st->base, SPI_BLOB_OFF);
	const u8 *rb = shm_ptr(st->base, SPI_READBACK_OFF);
	u64 n = 0, chunk;

	dcache_range(st->base + SPI_READBACK_OFF,
		     st->base + SPI_READBACK_OFF + size, 0);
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
static int stage_at(struct stage *st, u64 base, u64 src, u64 size, int verbose)
{
	efi_physical_addr_t addr = base;
	efi_uintn_t pages = (SPI_READBACK_OFF + size + EFI_PAGE_SIZE - 1) >>
			    EFI_PAGE_SHIFT;
	efi_status_t ret;
	u32 hs;

	ret = bs->allocate_pages(EFI_ALLOCATE_ADDRESS, EFI_LOADER_DATA, pages,
				 &addr);
	if (ret != EFI_SUCCESS) {
		if (verbose) {
			print("troot_upgrade: skipping shmem ");
			print_num(base, 1);
			print(": not free RAM (status ");
			print_num(ret & ~EFI_ERROR_MASK, 0);
			print(")\n");
		}
		return -1;
	}
	st->base = base;
	st->pages = pages;
	hs = hs_read(st);
	if (hs == SPI_HS_DONE || SPI_HS_TRACE(hs))
		prev_hs = hs;

	memmove(shm_ptr(base, SPI_BLOB_OFF), (void *)(uintptr_t)src, size);
	*(volatile u32 *)shm_ptr(base, 0) = size;
	/* "go" for tRoot; also clears a stale DONE word from a previous run */
	*(volatile u32 *)shm_ptr(base, SPI_HS_OFF) = SPI_HS_RUNNING;
	/* clear the read-back ring so verify progress/compare see fresh data */
	memset(shm_ptr(base, SPI_READBACK_OFF), 0, size);
	dcache_range(base, base + 0x40, 1);
	dcache_range(base + SPI_BLOB_OFF, base + SPI_BLOB_OFF + size, 1);
	dcache_range(base + SPI_READBACK_OFF, base + SPI_READBACK_OFF + size, 1);

	if (verbose) {
		print("troot_upgrade: staged ");
		print_num(size, 1);
		print(" bytes at ");
		print_num(base + SPI_BLOB_OFF, 1);
		print("\n");
	}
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
		*(volatile u32 *)shm_ptr(stages[i].base, 0) = 0;
		if (hs == SPI_HS_RUNNING)
			*(volatile u32 *)shm_ptr(stages[i].base, SPI_HS_OFF) = prev_hs;
		dcache_range(stages[i].base, stages[i].base + 0x40, 1);
		bs->free_pages(stages[i].base, stages[i].pages);
	}
	nstages = 0;
}

/* "[-n] [-v] [-s <shmem>] <blob_addr> <size>", numbers in hex */
static int parse_hex(const char *t, u64 *out)
{
	u64 v = 0;
	int digits = 0;
	char c;

	if (t[0] == '0' && (t[1] | 0x20) == 'x')
		t += 2;
	for (; *t; t++, digits++) {
		c = *t | 0x20;
		if (v >> 60)
			return -1;
		if (c >= '0' && c <= '9')
			v = v * 16 + c - '0';
		else if (c >= 'a' && c <= 'f')
			v = v * 16 + c - 'a' + 10;
		else
			return -1;
	}
	if (!digits)
		return -1;
	*out = v;
	return 0;
}

static int parse_args(const u16 *opt, u32 len, u64 *src, u64 *size,
		      u64 *shm, int *dry, int *verbose)
{
	const u16 *end = opt + len / sizeof(u16);
	char tok[8][24];
	u64 val[2];
	int ntok = 0, nval = 0, i, n;
	const char *t;

	/* split the UCS-2 load options into ASCII tokens */
	while (opt < end && *opt) {
		if (*opt == ' ') {
			opt++;
			continue;
		}
		if (ntok == 8)
			return -1;
		for (n = 0; opt < end && *opt && *opt != ' '; opt++) {
			if (*opt > 0x7f || n == (int)sizeof(tok[0]) - 1)
				return -1;
			tok[ntok][n++] = *opt;
		}
		tok[ntok++][n] = 0;
	}

	for (i = 0; i < ntok; i++) {
		t = tok[i];
		if (t[0] != '-') {
			if (nval == 2 || parse_hex(t, &val[nval]))
				return -1;
			nval++;
			continue;
		}
		for (t++; *t; t++) {
			if (*t == 'n') {
				*dry = 1;
			} else if (*t == 'v') {
				*verbose = 1;
			} else if (*t == 's' && !t[1] && i + 1 < ntok) {
				if (parse_hex(tok[++i], shm) || !*shm)
					return -1;
				break;
			} else {
				return -1;
			}
		}
	}
	if (nval != 2)
		return -1;
	*src = val[0];
	*size = val[1];
	return 0;
}

efi_status_t EFIAPI efi_main(efi_handle_t handle,
			     struct efi_system_table *systab)
{
	static const u64 bases[] = { SHMEM_BASE_4G, SHMEM_BASE_8G };
	struct efi_loaded_image *img;
	struct stage *act = NULL;
	u64 src, size, shm = 0, prog, i, done_ms, last_print = 0;
	int dry = 0, verbose = 0, accepted = 0, mapped, k;
	efi_status_t ret;
	u32 p0, p1, hs;

	bs = systab->boottime;
	con_out = systab->con_out;

	if (bs->handle_protocol(handle, &loaded_image_guid,
				(void **)&img) != EFI_SUCCESS ||
	    parse_args(img->load_options, img->load_options_size,
		       &src, &size, &shm, &dry, &verbose)) {
		print("usage: setenv bootargs \"[-n] [-v] [-s <shmem>] <blob_addr> <size>\"; bootefi <app_addr>:<app_size> ${fdtcontroladdr}\n"
		      "    hand troot_blob.be (at <blob_addr>, <size> bytes, hex) to tRoot over HPI\n"
		      "      -n  dry-run: stage the blob, do not send the request\n"
		      "      -v  verbose: dump the HPI mailbox registers around the exchange\n"
		      "      -s  stage only at this shmem address (default: both 0x1107500000\n"
		      "          and 0x1207500000, whichever tRoot's DDR window shows it)\n");
		return EFI_INVALID_PARAMETER;
	}

	if (!src || !size || size > TROOT_MAX_SIZE) {
		print("troot_upgrade: bad blob ");
		print_num(src, 1);
		print(" size ");
		print_num(size, 1);
		print(" (max ");
		print_num(TROOT_MAX_SIZE, 1);
		print(")\n");
		return EFI_INVALID_PARAMETER;
	}

	if (shm && !SHMEM_FITS_STU(shm)) {
		print("troot_upgrade: bad -s address (must fit one 512 MiB window)\n");
		return EFI_INVALID_PARAMETER;
	}

	/* bootefi arms the UEFI 5 min watchdog, shorter than the flashing may
	 * take. U-Boot's own watchdog is still serviced from Stall(). */
	bs->set_watchdog_timer(0, 0, 0, NULL);

	/* Stage at every candidate window (flushed to DRAM: the ARC core is
	 * not cache-coherent with the A65). */
	for (k = 0; k < 2; k++) {
		if (shm && k)
			break;
		if (!stage_at(&stages[nstages], shm ? shm : bases[k], src, size,
			      verbose))
			nstages++;
	}
	if (!nstages) {
		print("troot_upgrade: nowhere to stage the blob; nothing sent.\n");
		return EFI_OUT_OF_RESOURCES;
	}

	if (verbose)
		hpi_dump("pre ");

	if (dry) {
		print("troot_upgrade: dry-run - would send SHMEM_MAP, then HOST_MB_P0=");
		print_num(SIMA_HPI_MSG_UPGRADE_SPI, 8);
		print(", doorbell CTRL=0x2. Not sent.\n");
		if (hpi_rd(HPI_HOST_MB_OWN) & 0x1)
			print("troot_upgrade: HOST_MB_OWN is set -- tRoot has not picked up an earlier\n"
			      "  request, so a real run would not be accepted.\n");
		else
			print("troot_upgrade: HOST_MB_OWN is clear -- tRoot's mailbox is free.\n");
		unstage();
		return EFI_SUCCESS;
	}

	/* A reply left over from an earlier exchange would read as the answer
	 * to this one: take it now. */
	if (hpi_take_reply(&p0, &p1) && verbose) {
		print("troot_upgrade: dropped a stale tRoot message p0=");
		print_num(p0, 8);
		print(" p1=");
		print_num(p1, 8);
		print("\n");
	}

	/* tRoot's default window may not exist on this board: point it at the
	 * first staged one. */
	mapped = shmem_map(stages[0].base);
	if (mapped < 0) {
		print("troot_upgrade: tRoot did NOT take SHMEM_MAP (HOST_MB_OWN still set).\n");
		print(not_taken_advice(prev_hs));
		unstage();
		return EFI_NOT_READY;
	}
	if (verbose)
		print(mapped ? "troot_upgrade: tRoot reads the staged window\n" :
		      "troot_upgrade: no SHMEM_MAP ACK, using tRoot's fixed windows\n");

	/* Send the request and ring the doorbell (sequence from swsoc-hpidrv
	 * hpi_drv.c). */
	hpi_post(SIMA_HPI_MSG_UPGRADE_SPI, 0);

	if (verbose) {
		hpi_dump("sent");
		print("troot_upgrade: asking tRoot to reflash SPI...\n");
	}

	/* Acceptance = HOST_MB_OWN clearing when tRoot picks up the mailbox. */
	for (i = 0; i < ACCEPT_TIMEOUT_MS; i++) {
		if (!(hpi_rd(HPI_HOST_MB_OWN) & 0x1)) {
			accepted = 1;
			break;
		}
		bs->stall(1000);
	}

	if (verbose)
		hpi_dump("post");

	if (!accepted) {
		print("troot_upgrade: tRoot did NOT accept the request (HOST_MB_OWN still set).\n"
		      "  Is tRoot alive/idle? SPI unchanged -- safe to retry.\n");
		if (mapped > 0)
			shmem_unmap();
		unstage();
		return EFI_NOT_READY;
	}

	print("troot_upgrade: request accepted, waiting for tRoot to start...\n");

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
				print("troot_upgrade: tRoot replied p0=");
				print_num(p0, 8);
				print(" after it started writing (hs=");
				print_num(hs_read(act), 8);
				print(").\n  Do NOT power-cycle. Retry the upgrade, or recover externally.\n");
				unstage();
				return EFI_DEVICE_ERROR;
			}
			if (p0 == SIMA_HPI_MSG_INVALID) {
				print("troot_upgrade: tRoot REFUSED the request (reply INVALID): it found no\n"
				      "  valid size at its shmem. Its console says why.\n");
			} else {
				print("troot_upgrade: tRoot gave up before starting (reply ");
				print_num(p0, 8);
				print("): it never saw the staged blob.\n");
			}
			print("  Nothing was erased -- SPI unchanged, safe to retry.\n");
			if (mapped > 0)
				shmem_unmap();
			unstage();
			return EFI_ABORTED;
		}

		bs->stall(1000);
		/* sample every 1s: verify is short and prints as soon as it
		 * starts; erase/program keeps the quieter 10s cadence */
		if ((i % 1000) || !i)
			continue;
		prog = act ? verify_progress(act, size) : 0;
		if (prog >= 0x1000) {
			print("... verifying ");
			print_num(prog * 100 / size, 0);
			print("%\n");
			last_print = i;
		} else if (i - last_print >= 10000) {
			print(act ? "... erasing/programming" :
				    "... waiting for tRoot to pick up the blob");
			if (verbose && act) {
				print(" (hs=");
				print_num(hs_read(act), 8);
				print(")");
			}
			print("\n");
			last_print = i;
		}
	}

	if (!act) {
		print("troot_upgrade: TIMEOUT - tRoot never picked up the blob (handshake still\n"
		      "  \"go\" at every staging). Nothing was erased -- SPI unchanged.\n");
		if (mapped > 0)
			shmem_unmap();
		unstage();
		return EFI_TIMEOUT;
	}

	hs = hs_read(act);
	if (hs_halt_reason(hs)) {
		print("troot_upgrade: tRoot HALTED: ");
		print(hs_halt_reason(hs));
		print(" (hs=");
		print_num(hs, 8);
		print(").\n" TROOT_HALTED_ADVICE);
		unstage();
		return EFI_DEVICE_ERROR;
	}
	if (hs != SPI_HS_DONE) {
		print("troot_upgrade: TIMEOUT waiting for done word (hs=");
		print_num(hs, 8);
		print(").\n  tRoot may still be flashing -- do NOT power-cycle; re-check with:\n    md.l ");
		print_num(act->base + SPI_HS_OFF, 1);
		print(" 1   (expect ");
		print_num(SPI_HS_DONE, 8);
		print(")\n");
		/* left staged: tRoot may still be reading the blob */
		return EFI_TIMEOUT;
	}

	/* Data match: compare tRoot's flash read-back against the input blob. */
	dcache_range(act->base + SPI_READBACK_OFF,
		     act->base + SPI_READBACK_OFF + size, 0);
	ret = memcmp(shm_ptr(act->base, SPI_BLOB_OFF),
		     shm_ptr(act->base, SPI_READBACK_OFF), size) ?
	      EFI_CRC_ERROR : EFI_SUCCESS;
	unstage();
	if (ret != EFI_SUCCESS) {
		print("troot_upgrade: DATA MATCH FAILED - flash read-back differs from blob.\n"
		      TROOT_HALTED_ADVICE);
		return ret;
	}

	print("troot_upgrade: SUCCESS - SPI reflashed and read-back verified (");
	print_num(size, 1);
	print(" bytes).\n");
	return EFI_SUCCESS;
}
