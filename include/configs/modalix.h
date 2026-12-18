/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * (C) Copyright 2023 SiMa.ai
 */

#ifndef __CONFIG_MODALIX_H
#define __CONFIG_MODALIX_H

#include <linux/sizes.h>
//#define CONFIG_SYS_SDRAM_BASE		0x000000
//#define CONFIG_SYS_SDRAM_SIZE		0x800000
//#define CONFIG_SYS_LOAD_ADDR		CONFIG_SYS_TEXT_BASE
//#define CONFIG_SYS_MONITOR_BASE	CONFIG_SYS_TEXT_BASE
//#define CONFIG_SYS_MALLOC_LEN		SZ_256K
//#define CONFIG_SYS_CBSIZE		    SZ_2K

#define COUNTER_FREQUENCY 25000000
#define CONFIG_DW_WDT_CLOCK_KHZ 25000

#define CFG_SYS_BAUDRATE_TABLE	{ 9600, 19200, 38400, 57600, 115200, \
				  230400, 460800, 921600, 1500000, 3000000, 3500000, 4000000, 10000000, 15625000 }

#define GIC_BASE 0x05400000
#define GICD_BASE (GIC_BASE + 0x000000)
#define GITS_BASE (GIC_BASE + 0x040000)
#define GICR_BASE (GIC_BASE + 0x0C0000)

//#define CONFIG_ARMV8_SWITCH_TO_EL1 1
//#define CPU_RELEASE_ADDR 0x2000fff8
#define CPU_RELEASE_ADDR 0x1003fffff0

#define CONFIG_SYS_NS16550_MEM32
#define CONFIG_DW_ALTDESCRIPTOR
#define CONFIG_ETHPRIME "eth0"
#define CONFIG_PHY_ADDR 0

#define CFG_SYS_MEM_RESERVE_SECURE 0x8000000

#include <config_distro_bootcmd.h>

#define BOOTENV_DEFAULT_NETCFG \
	"ipaddr=192.168.1.20\0" \
	"serverip=192.168.1.10\0" \
	"autoload=no\0" \
	"forcenetcfg=\0"

/*
 * The rootfs is a logical volume inside the LVM container on partition 3,
 * after the two per-slot boot file systems. U-Boot has no LVM support and the
 * board boots without an initramfs, so the kernel is handed a linear
 * device-mapper table for this slot's volume via dm-mod.create= and mounts
 * /dev/dm-0 as root. dmoff and dmlen come from dm-table.env at the root of
 * the boot file system U-Boot was started from, written by the image build
 * from the volume's real extents. Nothing selects a slot: the file describes
 * the one rootfs that belongs to the boot file system holding it.
 *
 * The table contains spaces, so the kernel command line parser needs it
 * double quoted to keep it a single parameter. Getting a literal " into
 * bootargs takes care, because hush consumes the quote character it parses
 * (cli_hush.c handles '"' by toggling dest->quote, never emitting it) and
 * keeps a backslash together with the character it escapes. A plain " and a
 * \" therefore both come out wrong, and the table reaches the kernel
 * unquoted, where dm-init sees nothing past its first field and the boot
 * hangs waiting for a root device that was never created. Characters inside
 * single quotes are copied through verbatim, so '"' emits one quote; keeping
 * the ${...} outside them leaves expansion working, and env set rejoins the
 * words it is handed with single spaces, which puts the table back together
 * unchanged.
 *
 * rootinitarg is the rootfs overlay, which is on by default and turned off
 * for one boot at the U-Boot prompt with "setenv rootoverlay 0". The boot
 * script builds the whole "init=..." there rather than here, so the off case
 * adds nothing at all instead of a bare "init=" that the kernel would read as
 * an empty init path and fail on. Unset, it expands to nothing and this line
 * is what it was before the overlay existed.
 *
 * dm-mod.waitfor= names the LVM partition dm-init must see before it maps
 * the table. It once also listed mmcblk*boot1: naming the partition alone
 * used to be insufficient because early_lookup_bdev() resolves the name a
 * few milliseconds before the block device can be opened, so dm-init
 * rejected the table with -ENXIO, and waiting for the eMMC boot area (which
 * the MMC driver registers only after the main partitions) closed that
 * window. That race is now fixed in the kernel itself: dm-init calls
 * wait_for_device_probe() after the waitfor loop, so the partition name is
 * enough and the boot-area proxy is no longer needed.
 *
 * The proxy has been removed because it was not just redundant but wrong on
 * SD: fix_rootfs_mmc serves both the eMMC (mmcblk0) and the SD card
 * (mmcblk1), and only eMMC exposes mmcblk*boot1 hardware boot areas. On an
 * SD boot /dev/mmcblk1boot1 never appears, and since dm-init waits without a
 * timeout the board hung there forever.
 *
 * simaai.bootdev= is set here AND in mmcboot.cmd, on purpose. mmcboot.cmd
 * derives it from devtype/devnum/distro_bootpart: the only source that is
 * right when target_rootfs disagrees with devtype, and the only one covering
 * USB and NVMe. Keeping it here too is what survives an update, which replaces
 * boot.scr.uimg but RETAINS uboot.env from the running slot: without it a
 * release branch whose boot script does not set the token inherits an
 * environment that does not either, boots with no token at all, and its
 * installer can no longer find the boot slots. The value is
 * computed at boot, never stored, so a retained environment stays correct in
 * whatever slot it lands in. The token therefore appears twice on an mmc boot;
 * mmcboot.cmd appends last and simaai-mount-boot keeps the last match.
 */
#define BOOTENV_BOOTARGS \
	"bootargs_common=console=ttyS0,115200n8 uio_pdrv_genirq.of_id=generic-uio\0"\
	"lvm_partid=3\0"\
	"dm_name=rootfs\0"\
	"dm_flags=rw\0"\
	"fix_rootfs_mmc=setenv bootargs ${bootargs_common} netcfg=${netcfg} ${nfs_linux_intf_cmd} simaai.bootdev=/dev/mmcblk${devnum}p${distro_bootpart} dm-mod.waitfor=/dev/mmcblk${devnum}p${lvm_partid} dm-mod.create='\"'${dm_name},,,${dm_flags},0 ${dmlen} linear /dev/mmcblk${devnum}p${lvm_partid} ${dmoff}'\"' root=/dev/dm-0 rootfstype=ext4 rw rootwait=60 watchdog.open_timeout=90 ${rootinitarg}\0" \
	"fix_rootfs_cpio=setenv bootargs ${bootargs_common} netcfg=${netcfg} ${nfs_linux_intf_cmd} root=/dev/ram0 rw rootfstype=ramfs\0" \
	"fix_rootfs_nfs=setenv bootargs ${bootargs_common} netcfg=${netcfg} ${nfs_linux_intf_cmd} root=/dev/nfs rw nfsroot=${serverip}:${npath},v3 ip=${ipaddr}:::::eth0:none nfsrootdebug\0" \
	"fix_rootfs_usb=setenv bootargs ${bootargs_common} netcfg=${netcfg} ${nfs_linux_intf_cmd} dm-mod.waitfor=/dev/sda${lvm_partid} dm-mod.create='\"'${dm_name},,,${dm_flags},0 ${dmlen} linear /dev/sda${lvm_partid} ${dmoff}'\"' root=/dev/dm-0 rootfstype=ext4 rw rootwait=60 watchdog.open_timeout=90 ${rootinitarg}\0" \
	"fix_rootfs_nvme=setenv bootargs ${bootargs_common} netcfg=${netcfg} ${nfs_linux_intf_cmd} dm-mod.waitfor=/dev/nvme${devnum}n1p${lvm_partid} dm-mod.create='\"'${dm_name},,,${dm_flags},0 ${dmlen} linear /dev/nvme${devnum}n1p${lvm_partid} ${dmoff}'\"' root=/dev/dm-0 rootfstype=ext4 rw rootwait=60 watchdog.open_timeout=90 ${rootinitarg}\0" \
	"target_rootfs=\0" \
	"overlay_init=/usr/sbin/simaai-overlay-init\0" \
	"rootoverlay=1\0"

#define BOOTENV_DEV_NET(devtypeu, devtypel, instance) \
	"bootfile=netboot.scr.uimg\0" \
	"bootcmd_net=tftp ${scriptaddr} ${serverip}:${bootfile}; source ${scriptaddr}\0"
#define BOOTENV_DEV_NAME_NET(devtypeu, devtypel, instance) \
	"net "
#undef BOOTENV_DEV_DHCP
#define BOOTENV_DEV_DHCP(devtypeu, devtypel, instance) \
	"bootcmd_dhcp=previpaddr=${ipaddr}; dhcp; dns ${tftpserver} serverip; run bootcmd_net; setenv ipaddr ${previpaddr}\0"

#define BOOT_TARGET_DEVICES(func) \
	func(USB, usb, 0) \
	func(MMC, mmc, 1) \
	func(MMC, mmc, 0) \
	func(NVME, nvme, 0) \
	func(DHCP, dhcp, na) \
	func(NET, staticip, na) \


#define ENV_MEM_LAYOUT_SETTINGS \
        "fdt_addr=0x1079000000\0" \
        "dtbo_addr=0x107A000000\0" \
        "dtb_resize=0x10000\0" \
        "slotenv_addr=0x107B000000\0" \
        "scriptaddr=0x107C000000\0" \
        "kernel_addr=0x1075000000\0" \
        "cpio_addr=0x107D000000\0" \
        "cpio_size=0x1F000000\0" \
        "cpio_name=simaai-image-palette-modalix.cpio.gz\0" \
        "rbaddr=0x1010000000\0" \
        "initrd_high=0xFFFFFFFFFFFFFFFF\0" \
        "fdt_high=0xFFFFFFFFFFFFFFFF\0" \
        "booti_initrd=-\0"

/*
 * A/B slots. Each slot has a boot file system of its own, and tRoot decides
 * which one's u-boot.bin to load. Every per-slot artifact -- the boot script,
 * the kernel, the device trees, and the rootfs dm table in dm-table.env -- is
 * a file at the root of that same file system, so the slot is not a path or a
 * name here: it is entirely the partition the scan settles on.
 *
 * Which is why that partition has to be the one tRoot used. tRoot passes it in
 * the shmem OCM structure and board_late_init() publishes it as bootslot_part
 * (see sima_set_boot_slot_part()), which the scan below prefers over looking
 * for a bootable flag. Deriving it independently on both sides was the earlier
 * approach and is what this replaces: two readers of one on-disk marker agree
 * only while the marker is right, and it is wrong in exactly the case the
 * slots exist for -- tRoot falling back to the peer because the marked slot
 * would not mount leaves the marker on the slot that just failed, and U-Boot
 * would load a kernel from it.
 *
 * boot_prefixes is therefore just the root: the scan walks the partitions, and
 * the boot file system it finds a script on supplies that slot's artifacts.
 */
#define BOOTENV_DEFAULT_PATH \
	"boot_path=/\0"

#define BOOTENV_PREFIXES \
	"boot_prefixes=/\0"

/*
 * Take the boot partition from tRoot, overriding the copy in
 * config_distro_bootcmd.h. Redefining it here works because this comes after
 * BOOTENV in CFG_EXTRA_ENV_SETTINGS and the later definition of a duplicate
 * key wins, which is how BOOTENV_PREFIXES above already replaces the
 * boot_prefixes that BOOTENV sets.
 *
 * Only the first line is new; the rest is the original scan verbatim, so a
 * board that gets no slot from tRoot behaves exactly as it did. That is the
 * whole fallback chain, in order: the slot tRoot booted, then the bootable
 * flag, then partition 1. The flag stays in the image and stays honoured, so
 * this U-Boot boots on a board with an older tRoot that cannot name a slot.
 *
 * The guard keeps it to the device tRoot actually booted: this scan is shared
 * with USB, the peer MMC and NVMe, which have no reason to share the boot
 * device's partition numbering. Comparing devtype and devnum as one string is
 * enough to pin it, and an unset bootslot_id matches nothing, so the override
 * needs both halves published to take effect. board_late_init() builds the id
 * from uboot_src, so it names the medium U-Boot was loaded from.
 *
 * setenv with an argument that expands to nothing deletes the variable rather
 * than emptying it, which is what makes "env exists" the right test on the
 * next line and why devplist is cleared first: a stale value from the previous
 * device in the scan must not look like a decision about this one.
 */
#define BOOTENV_SCAN_SLOT \
	"scan_dev_for_boot_part=" \
		"setenv devplist; " \
		"test \"${devtype}${devnum}\" = \"${bootslot_id}\" && " \
			"setenv devplist ${bootslot_part}; " \
		"env exists devplist || " \
			"part list ${devtype} ${devnum} -bootable devplist; " \
		"env exists devplist || setenv devplist 1; " \
		"for distro_bootpart in ${devplist}; do " \
			"if fstype ${devtype} " \
					"${devnum}:${distro_bootpart} " \
					"bootfstype; then " \
				"part uuid ${devtype} " \
					"${devnum}:${distro_bootpart} " \
					"distro_bootpart_uuid ; " \
				"run scan_dev_for_boot; " \
			"fi; " \
		"done; " \
		"setenv devplist\0"

/*
 * No automatic slot flip. U-Boot cannot perform one in this layout: tRoot
 * chose which slot's u-boot is running before U-Boot existed, and U-Boot has
 * no way to tell it to choose differently on the next boot. Rollback lives in
 * tRoot, which owns the slot and can count boots for a u-boot that never
 * starts -- the failure a U-Boot-side counter can never see.
 */
#define BOOTENV_ALTBOOTCMD \
	"altbootcmd=echo Rollback is owned by tRoot; run bootcmd\0"

/*
 * bootcmd wraps the generated distro_bootcmd (the boot_targets loop) with a
 * tail that runs only when every target has failed to hand off: stop feeding
 * the watchdog so the boot WDT resets the board and tRoot's A/B rollback
 * counter advances. distro_bootcmd itself is left untouched (it is generated
 * from boot_targets by config_distro_bootcmd.h); the tail belongs after it,
 * which is exactly what bootcmd is for.
 */
#define BOOTENV_BOOTCMD \
	"bootcmd=run distro_bootcmd; " \
		"echo Board failed to boot from any boot target - " \
		"stopping the watchdog service so the boot WDT resets it; " \
		"wdt dev watchdog@0x40a0000; wdt stop; mw.l 0x40a0000 3\0"

#define CFG_EXTRA_ENV_SETTINGS \
	BOOTENV_BOOTARGS \
	ENV_MEM_LAYOUT_SETTINGS \
	BOOTENV_DEFAULT_NETCFG \
	BOOTENV_DEFAULT_PATH \
	BOOTENV_ALTBOOTCMD \
	BOOTENV_BOOTCMD \
	BOOTENV \
	BOOTENV_PREFIXES \
	BOOTENV_SCAN_SLOT

#endif /* __CONFIG_MODALIX_H */
