//SPDX-License-Identifier: (GPL-2.0+ OR MIT)
/*
 * Copyright (c) 2022 Sima ai
 */

#ifndef __SHMEM_H__
#define __SHMEM_H__

#include <stdio.h>

typedef enum board_id_t {
	/* TODO: Remove MODALIX_ZEBU after efuse related
	 * changes are included in all zebu images.
	 */
	MODALIX_ZEBU			= 0x00000000,
	DAVINCI_DVT_COMBO_BOARD 	= 0x00000011,
	DAVINCI_DVT_933MHZ_BOARD 	= 0x00001011,
	DAVINCI_CHAR_BOARD 		= 0x00000021,
	DAVINCI_8L_DUAL_M2_BOARD 	= 0x00000031,
	DAVINCI_10L_DUAL_M2_BOARD 	= 0x00001031,
	DAVINCI_HHHL 			= 0x00000041,
	MODALIX_DVT 		        = 0x00000101,
	MODALIX_HHHL 		        = 0x00000121,
	MODALIX_HHHL_8G		        = 0x00005123,
	MODALIX_HHHL_X16 		= 0x00001121,
	MODALIX_HHHL_V2 		= 0x00000123,
	MODALIX_HHHL_V2_1R 		= 0x00002123,
	MODALIX_HHHL_V2_1R_WNB 		= 0x00003123,
	MODALIX_SOM                     = 0x00000144,
	MODALIX_SOM_V2                  = 0x00002144,
	MODALIX_SOM_MICRONFLASH         = 0x00001144,
	MODALIX_SOM_8G                  = 0x00004144,
	MODALIX_SOM_8G_X64              = 0x00006144,
	MODALIX_SOM_8G_HDMI             = 0x00007144,
	MODALIX_SOM_16G                 = 0x00003144,
	MODALIX_SOM_16G_NOHDMI          = 0x00005144,
	MODALIX_SOM_16G_NOHDMI_NOUART1  = 0x00000154,
	MODALIX_SOM_8G_HDMI_NOUART1     = 0x00003154,
	MODALIX_SOM_8G_X64_NOUART1      = 0x00002154,
	MODALIX_SOM_16G_NOUART1         = 0x00001154,
	MODALIX_VDK			= 0x00000FF1,
	MODALIX_ZEBU_BASIC		= 0x00000FE5,
	MODALIX_ZEBU_PCIE		= 0x00001FE5,
	MODALIX_ZEBU_ETH		= 0x00002FE5,
	MODALIX_ZEBU_MIPI		= 0x00003FE5,
	MODALIX_KONTRON 		= 0x00020014,
	MODALIX_KONTRON_16G 		= 0x00021014,
} board_id_t;

#define IS_ZEBU(id) (((id) == MODALIX_ZEBU) || \
			((id) == MODALIX_ZEBU_BASIC) || \
			((id) == MODALIX_ZEBU_PCIE) || \
			((id) == MODALIX_ZEBU_ETH) || \
			((id) == MODALIX_ZEBU_MIPI))

/*
 * The no-UART1 SoM family (0x15).  Board "UART1" - the APU console UART -
 * is repurposed as a device UART on these, so no boot stage may transmit
 * on it while the UART itself stays functional.
 */
#define IS_NOUART1_SOM(id) (((id) == MODALIX_SOM_16G_NOHDMI_NOUART1) || \
			((id) == MODALIX_SOM_8G_HDMI_NOUART1) || \
			((id) == MODALIX_SOM_8G_X64_NOUART1) || \
			((id) == MODALIX_SOM_16G_NOUART1))

/*
 * eMMC A/B boot-slot handoff from tRoot, in the shmem OCM structure.
 *
 * Mirrors soc/slot_ab.h in dvboot, where tRoot writes it; the two declare the
 * encoding separately because the structure itself is already declared twice.
 * Keep them in step.
 *
 * Tagged rather than a bare 0/1 because slot A is 0, which is also what
 * uninitialised OCM and a tRoot too old to write the field both look like.
 * Without the tag U-Boot would read all three as "slot A" and follow a slot
 * nobody chose.
 */
#define AB_EMMC_SLOT_TAG     0x45530000u        /* 'ES', high half            */
#define AB_EMMC_SLOT_MASK    0x0000FFFFu        /* slot number, low half      */
#define AB_EMMC_SLOT_IS_VALID(v) \
	(((uint32_t)(v) & ~AB_EMMC_SLOT_MASK) == AB_EMMC_SLOT_TAG)
#define AB_EMMC_SLOT_GET(v)  ((uint32_t)(v) & AB_EMMC_SLOT_MASK)

/*
 * tRoot boot-attempt count handoff, over the shared OCM structure. Mirrors the
 * AB_BOOTCNT_* encoding in the tRoot tree (dvboot soc/ab_rollback.h).
 */
#define AB_BOOTCNT_TAG		0x42430000u	/* 'BC', high half */
#define AB_BOOTCNT_MASK 	0x0000FFFFu	/* count, low half */
#define AB_BOOTCNT_IS_VALID(v)	(((uint32_t)(v) & ~AB_BOOTCNT_MASK) == AB_BOOTCNT_TAG)
#define AB_BOOTCNT_GET(v)	((uint32_t)(v) & AB_BOOTCNT_MASK)

int populate_mac(char *mac);
board_id_t get_board_id(void);
int shmem_emmc_boot_slot(void);
uint32_t get_boot_partitions_mode( void );
void shmem_ocm_set_uboot_run_mode(uint32_t state);
uint32_t get_pcie_enabled(void);
uint16_t get_secure_boot_status(void);
/* u_boot_src encoding, as tRoot writes it. */
#define SIMA_UBOOT_SRC_EMMC	0
#define SIMA_UBOOT_SRC_SDCARD	1
#define SIMA_UBOOT_SRC_NOR	2

uint8_t shmem_get_uboot_src(void);
uint16_t shmem_ddr_init_done(void);
uint32_t get_mla_freq(void);
uint32_t shmem_ddr_tuning_available(void);
uint32_t shmem_ddr_tuning_addr(void);
void shmem_ddr_tuning_clear(void);

/* tRoot's boot-attempt count, or -1 when tRoot published none. */
int shmem_boot_count(void);

#endif /* __SHMEM_H__ */
