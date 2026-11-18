# Boot script for the "boot A/B + LVM" eMMC layout.
#
# The boot media has three partitions: one vfat boot file system per A/B
# slot, each holding that slot's u-boot.bin, Image, dtbs, boot.scr.uimg and
# dm-table.env at its root, and an LVM container holding rootfs.A, rootfs.B
# and data.
#
# There is one copy of this script per slot and every copy is identical, so the
# slot is never a name or a path here: it is distro_bootpart, the partition the
# scan settled on, and everything below is read relative to that.
#
# Generate boot.scr.uimg:
# ./tools/mkimage -C none -A arm -T script -d mmcboot.cmd boot.scr.uimg
#
# It requires a list of environment variables used below to be defined
# before load
#

target_rootfs_=$target_rootfs
booti_initrd_=$booti_initrd
netcfg=$forcenetcfg
test -n "$netcfg" || netcfg=dhcp;

nfs_linux_intf=$nfs_linux_intf
if test -n ${nfs_linux_intf}; then
	setenv nfs_linux_intf_cmd "nfs_linux_intf=${nfs_linux_intf}"
fi;

# Everything is loaded from the file system this script came from, so the
# artifacts and the rootfs always belong to the same slot. Rollback is not
# handled here or in altbootcmd: tRoot picked this slot's u-boot before U-Boot
# ran and is the only stage that can pick a different one next time.
echo "Booting from ${devtype} ${devnum}:${distro_bootpart}"

# The rootfs is a logical volume: U-Boot cannot read LVM and there is no
# initramfs, so pick up the linear device-mapper table the image build
# recorded and let the kernel map it via dm-mod.create=. Written from the
# volumes' real extents.
#
# The file describes only the slot it sits on: every boot partition carries
# its own single-slot table, so nothing on the active boot partition has to
# change when the other slot's volumes are rewritten or resized. Loading it
# from ${distro_bootpart} keys the rootfs off the same partition every other
# artifact just came from, so one slot's kernel cannot pair with the other
# slot's rootfs.
if load "${devtype}" ${devnum}:${distro_bootpart} $slotenv_addr /dm-table.env; then
	env import -t $slotenv_addr $filesize dm_name dm_flags dmoff dmlen
	echo "rootfs: offset ${dmoff} length ${dmlen} sectors"
else
	echo "WARNING: /dm-table.env not found on this boot file system"
fi;

# Settings the booted medium carries.
#
# U-Boot reads its environment before any boot device is enumerated, so that
# copy comes from the medium tRoot loaded U-Boot from, not necessarily the one
# the kernel came from. Re-reading it here is what lets fw_setenv on the booted
# medium take effect.
#
# Whitelisted to dtbos: an unrestricted import would replace this build's
# fix_rootfs_*, which runs below, with whatever build wrote the file.
# rootoverlay stays out because it is the rescue knob. -c verifies the CRC32
# header instead of importing a corrupt file. An empty import keeps the
# previous value, so a freshly flashed medium cannot clear a configured board.
setenv dtbos_base "${dtbos}"
if load "${devtype}" ${devnum}:${distro_bootpart} $slotenv_addr /uboot.env; then
	env import -c $slotenv_addr $filesize dtbos
fi;
test -n "${dtbos}" || setenv dtbos "${dtbos_base}"
setenv dtbos_base

# Rootfs overlay: stack the data volume over the rootfs so package installs
# and edited configuration survive an A/B update, which otherwise replaces the
# rootfs wholesale and takes them with it. On by default. To boot the plain
# rootfs instead, interrupt the boot and:
#
#	setenv rootoverlay 0
#	boot
#
# Only the exact value 0 turns it off, so an unset or cleared rootoverlay
# still gets the overlay. That is deliberate: the default has to be what a
# board with no environment at all comes up with, and the default is now the
# overlay.
#
# This board has no persistent environment (CONFIG_ENV_IS_NOWHERE, so no
# saveenv), so switching it off lasts for that boot only and the next reset is
# back to the overlay. What makes the overlay safe to have on by default is
# that the pre-init fails open at every step: no overlay module, no data
# volume, a mount that will not take, and it execs /sbin/init on the plain
# rootfs instead. A board that gets past those and still will not come up
# needs "setenv rootoverlay 0" at the prompt -- a power cycle alone no longer
# produces a plain boot.
#
# overlay_init holds the pre-init's path in the default environment so it never
# has to be typed -- a typo there is not a fallback but a panic, because the
# kernel fails to exec init before any of the pre-init's own error handling can
# run. Clearing overlay_init by hand would produce a bare "init=" and the same
# panic; it is a compiled-in constant precisely so that does not happen by
# accident.
#
# The whole argument is assembled here, not in bootargs, so the off case adds
# nothing at all. This runs before fix_rootfs_*, which is what builds bootargs.
if test "${rootoverlay}" != "0"; then
	if test -n "${overlay_init}"; then
		setenv rootinitarg "init=${overlay_init}"
		echo "rootfs overlay: ${rootinitarg}"
	else
		# overlay requested but overlay_init is empty (e.g. a stale
		# uboot.env that predates it). A bare "init=" would panic the
		# kernel before the pre-init's own fail-open logic runs, so drop
		# it and boot the plain rootfs instead of bricking the boot.
		setenv rootinitarg
		echo "rootfs overlay: requested but overlay_init empty; booting plain rootfs"
	fi
else
	setenv rootinitarg
	echo "rootfs overlay: off for this boot"
fi;

test -n "$target_rootfs" || target_rootfs_=${devtype}; fix_cmd=fix_rootfs_${target_rootfs_}; run $fix_cmd;

# simaai.bootdev: where THIS kernel came from. simaai-mount-boot mounts it at
# /boot, and update_modalix.sh derives the inactive slot from it.
#
# Here rather than in the fix_rootfs_* variants, which answer where the ROOTFS
# is: target_rootfs can make fix_rootfs_usb run with the kernel still on the
# eMMC. Only this script has devtype, devnum and distro_bootpart together. Only
# fix_rootfs_mmc ever set it, so USB and NVMe boots got nothing at all.
setenv simaai_bootdev
test "${devtype}" = "mmc"  && setenv simaai_bootdev /dev/mmcblk${devnum}p${distro_bootpart}
test "${devtype}" = "usb"  && setenv simaai_bootdev /dev/sda${distro_bootpart}
test "${devtype}" = "nvme" && setenv simaai_bootdev /dev/nvme${devnum}n1p${distro_bootpart}
test -n "${simaai_bootdev}" && setenv bootargs "${bootargs} simaai.bootdev=${simaai_bootdev}"

load "${devtype}" ${devnum}:${distro_bootpart} $fdt_addr ${boot_path}$fdt_name;
fdt addr ${fdt_addr}
setenv all_dtbos
if test -n "${dtbos}"; then setenv all_dtbos ${dtbos}; fi
if test -n "${secure_boot_dtbo}"; then setenv all_dtbos ${all_dtbos} ${secure_boot_dtbo}; fi
#Loop through provided dtbos and apply them
for dtbo in ${all_dtbos}; do
	# Skip if the variable happens to be empty
	if test -n "${dtbo}"; then
		fdt resize ${dtb_resize}
		load "${devtype}" ${devnum}:${distro_bootpart} ${dtbo_addr} ${boot_path}${dtbo}
		fdt apply ${dtbo_addr}
	fi
done
# The kernel is a FIT, booted via bootm on every flavour. U-Boot carries a
# `required` pubkey in its control DTB: on a secure boot it enforces the FIT
# signature, on a non-secure one it relaxes that at boot and checks only the
# image hashes.
# fit_addr stages the FIT high and must NOT overlap [kernel_addr, +Image], or
# bootm aborts when it copies the kernel down to its load address. It must not
# overlap [cpio_addr, +cpio] either: at 0x1100000000 the cpio can be up to
# 2 GiB; a palette one is ~1.5 GB and ran over the old 0x10A0000000. The
# initrd length is the loaded filesize, not the fixed cpio_size default.
setenv kernel_file "fitImage"
setenv fit_addr 0x1100000000
fatload "${devtype}" ${devnum}:${distro_bootpart} ${fit_addr} ${boot_path}${kernel_file};
test "$target_rootfs_" = "cpio" && fatload mmc ${devnum}:${distro_bootpart} $cpio_addr $cpio_name && booti_initrd_=$cpio_addr:$filesize;
# Cleanup RAM variables before execution
# This ensures that even if bootm fails or a user stops at the prompt,
# these temporary variables aren't sitting around to be accidentally saved.
#
# rootinitarg for a different reason: it is derived from rootoverlay, so
# leaving it set would outlive the flag it came from. Clearing rootoverlay at
# the prompt after a failed boot and running "boot" again would otherwise boot
# the overlay anyway. rootoverlay itself is left alone -- it is what was typed.
setenv kernel_file
setenv secure_boot_mode
setenv secure_boot_dtbo
setenv rootinitarg
bootm ${fit_addr}#conf ${booti_initrd_} ${fdt_addr}
