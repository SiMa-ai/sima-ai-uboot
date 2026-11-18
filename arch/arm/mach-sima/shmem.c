//SPDX-License-Identifier: (GPL-2.0+ OR MIT)
/*
 * Copyright (c) 2022 Sima ai
 */

#include <stdio.h>
#include <net.h>
#include <asm/arch/shmem.h>
#include <asm/io.h>
#include <asm/cache.h>

#if defined(CONFIG_TARGET_DAVINCI)
#define SHMEM_OCM_ADDR 0x2F0000
#elif defined(CONFIG_TARGET_MODALIX)
#define SHMEM_OCM_ADDR 0x5F0000
#elif
#error Define addresh of shared structure
#endif

typedef struct __attribute__((packed))
{
        uint8_t factory_mac[6]; // 6 bytes - 0x68, 0xE1, 0x54, 0xXX, 0xXX, 0xXX
        uint32_t hwid;
        uint32_t altboot;
        uint32_t uboot_run_status;
        uint32_t pcie_enabled;
        uint32_t atf_run_status;
        uint32_t atf_load_in_progress;
        uint16_t ddr_init_done;
        uint64_t secondary_cores_address;
        uint64_t secondary_cores_ddr_address;
        uint64_t src_addr;
        uint64_t len;
        uint16_t secure_boot;
        uint32_t mla_freq;
        uint8_t u_boot_src;
        /* New fields for QB tuning blob discovery — tRoot writes both
         * on a successful warm boot (with valid DDR_TRAI.BIN). */
        uint32_t ddr_tuning_available;
        uint32_t ddr_tuning_address;
        /* A/B: the boot0 slot BBR booted in SPI-NOR (0=A, 1=B). Not read here
         * yet, but it has to be declared to reach the field after it: the
         * structure is packed and tRoot writes both, so leaving it out would
         * put emmc_boot_slot four bytes early and read this instead. */
        uint32_t active_slot;
        /* A/B: the boot file system (eMMC or SD) tRoot loaded u-boot.bin from,
         * AB_EMMC_SLOT_* encoded. See shmem_emmc_boot_slot(). */
        uint32_t emmc_boot_slot;
        /* boot-attempt count tRoot provides */
        uint32_t boot_retry_count;
} shmem_ocm_s;
volatile shmem_ocm_s *shmem_ocm_addr = (volatile shmem_ocm_s *)(SHMEM_OCM_ADDR);
#define VERIFY_IMAGE (6)
#define ATF_LOAD_DONE (7)

int populate_mac(char *mac)
{
        invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
        if (is_valid_ethaddr(shmem_ocm_addr->factory_mac))
                memcpy(mac, shmem_ocm_addr->factory_mac, 6);
        else
                return -1;

        return 0;
}

board_id_t get_board_id(void)
{
        invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
        return (board_id_t)shmem_ocm_addr->hwid;
}

uint32_t get_boot_partitions_mode( void )
{
    return (shmem_ocm_addr->altboot);
}

/*
 * The A/B boot file system tRoot read this u-boot.bin out of, on the eMMC or
 * the SD card, or -1 when tRoot did not say.
 *
 * It reports where tRoot actually succeeded, not where it meant to go, which
 * is the point of being told rather than working it out again: tRoot tries the
 * other slot when the first will not mount, and a marker on the disk cannot
 * describe that. Everything U-Boot goes on to load -- boot script, kernel,
 * device trees, dm-table.env -- is a file on this one file system, so reading
 * the slot from tRoot is what keeps the two stages on the same one.
 *
 * -1 covers a tRoot older than the field, and any boot that did not come from
 * an A/B boot file system at all (a raw single-partition card, SPI-NOR), both
 * of which leave the field unwritten. A card laid out with the A/B boot
 * partitions does get a slot whichever medium it is: tRoot walks the SD card's
 * slots before the eMMC's, so the field is named for the eMMC by history and
 * not by restriction -- pair it with uboot_src to know which device it means.
 * The tag is what makes "no slot" detectable: slot A encodes as nonzero, so an
 * untouched field cannot pass for it.
 */
int shmem_emmc_boot_slot(void)
{
    uint32_t v;

    invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
    v = shmem_ocm_addr->emmc_boot_slot;

    if (!AB_EMMC_SLOT_IS_VALID(v))
        return -1;

    return (int)AB_EMMC_SLOT_GET(v);
}

void shmem_ocm_set_uboot_run_mode(uint32_t state)
{
    shmem_ocm_addr->uboot_run_status =  state;
    flush_cache(SHMEM_OCM_ADDR, 1024);
    return;
}

uint32_t get_mla_freq( void )
{
        return (shmem_ocm_addr->mla_freq);
}

uint32_t get_pcie_enabled( void )
{
    return (shmem_ocm_addr->pcie_enabled);
}

/* How many boots this power cycle already failed before this one. Returns -1
 * when tRoot published no count, which is not the same as a count of zero. */
int shmem_boot_count(void)
{
    uint32_t v;

    invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
    v = shmem_ocm_addr->boot_retry_count;
    if (!AB_BOOTCNT_IS_VALID(v))
        return -1;

    return (int)AB_BOOTCNT_GET(v);
}

uint16_t shmem_ddr_init_done(void)
{
    invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
    return (board_id_t)shmem_ocm_addr->ddr_init_done;
}

uint16_t get_secure_boot_status(void)
{
    invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
    return shmem_ocm_addr->secure_boot;
}

bool verify_image(uint64_t src_phys, uint64_t len, uint64_t *out_len)
{
    volatile uint32_t load_state = 1;

    // OCM is also a physical address; convert to virtual
    uint8_t *ocm_addr = phys_to_virt(0x200000);
    uint64_t offset = 0;
    uint64_t chunk = 1024 * 1024;

    *out_len = 0;
    printf("Verifying secure kernel image\n");

    while (offset < len)
    {
        uint64_t cur_len = (offset + chunk) > len ? (len - offset) : chunk;

        // Map source DDR physical to virtual
        uint8_t *src_v = phys_to_virt(src_phys + offset);

        // Copy chunk from DDR to OCM
        memcpy(ocm_addr, src_v, cur_len);
        offset += cur_len;

        flush_cache((unsigned long)ocm_addr, cur_len);

        // Notify tRoot to decrypt
        shmem_ocm_addr->src_addr = (uint64_t)ocm_addr;
        shmem_ocm_addr->len = cur_len;
        shmem_ocm_addr->atf_run_status = VERIFY_IMAGE;
        shmem_ocm_addr->atf_load_in_progress = 1;
        flush_cache(SHMEM_OCM_ADDR, 1024);

        // Wait for decryption to complete
        while (1)
        {
            invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
            load_state = shmem_ocm_addr->atf_load_in_progress;
            if (load_state == 0)
            {
                cur_len = shmem_ocm_addr->len;
                break;
            }
        }
        if (cur_len == 0) {
                printf("*** kernel verification failure ****\n");
                while(1);
        }
        invalidate_dcache_range((unsigned long)ocm_addr, (unsigned long)(ocm_addr + chunk));

        // Map destination DDR physical to virtual
        uint8_t *dst_v = phys_to_virt(src_phys + *out_len);
        memcpy(dst_v, ocm_addr, cur_len);
        *out_len += cur_len;
    }

    shmem_ocm_addr->atf_run_status = ATF_LOAD_DONE;
    flush_cache(SHMEM_OCM_ADDR, 1024);

    return true;
}

uint8_t shmem_get_uboot_src(void) {
    invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
    return shmem_ocm_addr->u_boot_src;
}

uint32_t shmem_ddr_tuning_available(void)
{
    invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
    return shmem_ocm_addr->ddr_tuning_available;
}

uint32_t shmem_ddr_tuning_addr(void)
{
    invalidate_dcache_range(SHMEM_OCM_ADDR, SHMEM_OCM_ADDR + 1024);
    return shmem_ocm_addr->ddr_tuning_address;
}

void shmem_ddr_tuning_clear(void)
{
    shmem_ocm_addr->ddr_tuning_available = 0;
    shmem_ocm_addr->ddr_tuning_address = 0;
    flush_cache(SHMEM_OCM_ADDR, 1024);
}
