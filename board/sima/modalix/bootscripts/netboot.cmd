# This is an example file to generate netboot.scr.uimg - a boot script for U-Boot
# This example only target for net boot.
# Generate netboot.scr.uimg:
# ./tools/mkimage -c none -A arm -T script -d netboot.cmd netboot.scr.uimg
#
# It requires a list of environment variables used below to be defined
# before load
#

target_rootfs_=$target_rootfs
booti_initrd_=$booti_initrd
netcfg=$forcenetcfg
overlay_dir=overlays
test -n "$netcfg" || netcfg=static;

nfs_linux_intf=$nfs_linux_intf
if test -n ${nfs_linux_intf}; then
	setenv nfs_linux_intf_cmd "nfs_linux_intf=${nfs_linux_intf}"
fi;

test -n "$target_rootfs" || target_rootfs_=cpio; fix_cmd=fix_rootfs_${target_rootfs_}; run $fix_cmd;

tftp $fdt_addr $fdt_name;
fdt addr ${fdt_addr}
#Loop through provided dtbos and apply them. secure_boot_dtbo (set by U-Boot on
# every boot) carries the PSCI node and the BL31/OP-TEE reservations.
for dtbo in ${dtbos} ${secure_boot_dtbo}; do
	fdt resize ${dtb_resize}
	tftp ${dtbo_addr} ${overlay_dir}/${dtbo}
	fdt apply ${dtbo_addr}
done

# The kernel is a FIT, booted via bootm -- same as mmcboot.cmd. U-Boot carries a
# `required` pubkey in its control DTB: on a secure boot it enforces the FIT
# signature, on a non-secure one it relaxes that at boot and checks only the
# image hashes. Loading a raw Image with booti here would skip that check
# entirely, so a securepalette board netbooting an unsigned kernel would look
# like a normal boot.
#
# fit_addr stages the FIT high and must NOT overlap [kernel_addr, +Image], or
# bootm aborts when it copies the kernel down to its load address. It must not
# overlap [cpio_addr, +cpio] either: at 0x1100000000 the cpio can be up to
# 2 GiB; a palette one is ~1.5 GB and ran over the old 0x10A0000000. The
# initrd length is the loaded filesize, not the fixed cpio_size default.
setenv kernel_file "fitImage"
setenv fit_addr 0x1100000000
tftp ${fit_addr} ${kernel_file};
test "$target_rootfs_" = "cpio" && tftp $cpio_addr $cpio_name && booti_initrd_=$cpio_addr:$filesize;
# Cleanup RAM variables before execution, so a failed bootm or a user stopping
# at the prompt does not leave them around to be accidentally saved.
setenv kernel_file
setenv secure_boot_dtbo
bootm ${fit_addr}#conf ${booti_initrd_} ${fdt_addr}
