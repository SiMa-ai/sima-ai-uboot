#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
# sima-uboot-fitkey.sh - embed the kernel-FIT public key into U-Boot's control DTBs.
#
# Modalix builds with CONFIG_MULTI_DTB_FIT=y / CONFIG_OF_SEPARATE=y: every
# CONFIG_OF_LIST device tree is packed into fit-dtb.blob, appended to
# u-boot-nodtb.bin to form u-boot.bin (the BL33 in the FIP), and U-Boot picks one
# of them as its control FDT at runtime. FIT signature verification reads the
# public key from that control FDT, so the key must go into EVERY DTB in the
# list -- whichever one is selected must reject an unsigned kernel FIT.
# "required = conf" makes the signature mandatory rather than advisory.
#
# This only injects the key into the *.dtb files. The caller must repackage with
# U-Boot's own build (`make fit-dtb.blob u-boot.bin`) so fit-dtb.blob and
# u-boot.bin are rebuilt with the exact original flags, or pass --repack to have
# this script run that command itself.
#
# Lives in the U-Boot tree, with no Yocto dependency, so a non-Yocto build can
# reuse it.
#
# Usage:
#   sima-uboot-fitkey.sh --build-dir <B> --keydir <dir> --keyname <name> \
#       --of-list "<a b c>" [--algo sha256,rsa2048] [--dt-dir arch/arm/dts] \
#       [--fdt-add-pubkey <path>] [--repack "<make command>"]
set -eu

ALGO="sha256,rsa2048"
DT_DIR="arch/arm/dts"
FDT_ADD_PUBKEY="fdt_add_pubkey"
BUILD_DIR=""
KEYDIR=""
KEYNAME=""
OF_LIST=""
REPACK=""

die() { echo "sima-uboot-fitkey.sh: $*" >&2; exit 1; }

while [ $# -gt 0 ]; do
	case "$1" in
		--build-dir)      BUILD_DIR="$2"; shift 2;;
		--keydir)         KEYDIR="$2"; shift 2;;
		--keyname)        KEYNAME="$2"; shift 2;;
		--of-list)        OF_LIST="$2"; shift 2;;
		--algo)           ALGO="$2"; shift 2;;
		--dt-dir)         DT_DIR="$2"; shift 2;;
		--fdt-add-pubkey) FDT_ADD_PUBKEY="$2"; shift 2;;
		--repack)         REPACK="$2"; shift 2;;
		*) die "unknown argument: $1";;
	esac
done

[ -n "$BUILD_DIR" ] || die "--build-dir is required"
[ -n "$KEYDIR" ]    || die "--keydir is required"
[ -n "$KEYNAME" ]   || die "--keyname is required"
[ -n "$OF_LIST" ]   || die "--of-list is required (CONFIG_OF_LIST contents)"
[ -f "$KEYDIR/$KEYNAME.crt" ] || die "public key/cert not found: $KEYDIR/$KEYNAME.crt"

cd "$BUILD_DIR" || die "cannot enter build dir: $BUILD_DIR"

for dt in $OF_LIST; do
	dtb="$DT_DIR/$dt.dtb"
	# A DTB we cannot inject into is fatal, not skippable: it would be packed
	# into fit-dtb.blob without a required key, and if U-Boot then selected it
	# as the control FDT it would boot an unsigned kernel FIT.
	[ -f "$dtb" ] || die "DTB in CONFIG_OF_LIST was not built: $dtb"
	"$FDT_ADD_PUBKEY" -a "$ALGO" -k "$KEYDIR" -n "$KEYNAME" -r conf "$dtb"
	# Keep the .dtb newer than its sources so a repackaging `make` does not
	# recompile (and discard) the freshly injected key.
	touch "$dtb"
done

if [ -n "$REPACK" ]; then
	# shellcheck disable=SC2086
	$REPACK
fi
