# SPDX-License-Identifier: GPL-2.0+

obj-y	+= board.o dvt.o hhhl.o som.o vdk.o emulation.o kontron.o
obj-y	+= cmd_troot_upgrade.o
obj-y	+= gzwrite_progress.o
obj-$(CONFIG_DM_I2C)	+= lm96163_fan.o

# troot_upgrade as a UEFI app run with bootefi, for deployed U-Boot builds
# whose own command cannot do the upgrade; shipped for the recovery image
apps-$(CONFIG_EFI_LOADER) += troot_upgrade

$(foreach f,$(apps-y),\
	$(eval CFLAGS_$(f).o := $(CFLAGS_EFI) -Os -ffreestanding)\
	$(eval CFLAGS_REMOVE_$(f).o := $(CFLAGS_NON_EFI)))

always += $(foreach f,$(apps-y),$(f).efi)
targets += $(foreach f,$(apps-y),$(f).o)

$(obj)/efi_freestanding.o: $(srctree)/lib/efi_loader/efi_freestanding.c FORCE
	$(call if_changed_rule,cc_o_c)
