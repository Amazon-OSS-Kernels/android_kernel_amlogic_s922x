ifneq ($(filter raven, $(TARGET_BOARD_PLATFORM)),)
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

AML_UBOOT_SRC_PATH_S922 := $(LOCAL_PATH)
AML_UBOOT_OUT_PATH_S922 := $(abspath $(PRODUCT_OUT)/aml_uboot)

AML_BL2_SRC_DIR_S922 := $(LOCAL_PATH)/../../../../../vendor/amlogic/s922x/spl

AML_BL33_COMPRESS_TOOL := $(LOCAL_PATH)/../fip/g12b/aml_encrypt_g12b

ifeq ($(TARGET_PRODUCT),raven)
AML_UBOOT_BOARD_S922 := raven
else
AML_UBOOT_BOARD_S922 := raven
endif

GEN_BL33 := $(AML_UBOOT_OUT_PATH_S922)
LOCAL_MODULE := aml_uboot.s922
LOCAL_MODULE_TAGS := optional
LOCAL_ADDITIONAL_DEPENDENCIES := $(GEN_BL33)

.PHONY: $(GEN_BL33)
$(GEN_BL33): | $(ACP)
	@mkdir -p $(PRODUCT_OUT)/unsigned/ $(AML_UBOOT_OUT_PATH_S922)
	$(MAKE) -C bootable/bootloader/uboot-amlogic/s922x/bl33 \
		distclean \
		O=$(AML_UBOOT_OUT_PATH_S922)

	$(MAKE) -C bootable/bootloader/uboot-amlogic/s922x/bl33 \
		KBUILD_VERBOSE=1 \
		O=$(AML_UBOOT_OUT_PATH_S922) \
			$(AML_UBOOT_BOARD_S922)_config
	$(MAKE) -j 1 SYSTEMMODE=systemroot -C bootable/bootloader/uboot-amlogic/s922x/bl33 \
		KBUILD_VERBOSE=1 \
		O=$(AML_UBOOT_OUT_PATH_S922)

	$(AML_BL33_COMPRESS_TOOL) --bl3sig  --input $(AML_UBOOT_OUT_PATH_S922)/u-boot.bin --compress lz4 --output $(AML_UBOOT_OUT_PATH_S922)/bl33.bin.enc --level v3 --type bl33
	@dd if=$(AML_UBOOT_OUT_PATH_S922)/bl33.bin.enc of=$(AML_UBOOT_OUT_PATH_S922)/bl33.bin.lz4 bs=1 skip=1824

	$(ACP) $(AML_UBOOT_OUT_PATH_S922)/bl33.bin.lz4 $(PRODUCT_OUT)/unsigned/bl33.bin
	# FIXME: This shouldn't be copied out from source path, we need to
	# fix the top-level Makefile eventually
	$(ACP) $(AML_UBOOT_OUT_PATH_S922)/board/amlogic/$(AML_UBOOT_BOARD_S922)/firmware/acs.bin \
		$(AML_UBOOT_OUT_PATH_S922)/scp_task/bl301.bin \
		$(AML_UBOOT_SRC_PATH_S922)/../fip/g12b/*.fw \
		$(PRODUCT_OUT)/unsigned

	# Assume if spl dir exists, others are also exist
	$(if $(wildcard $(AML_BL2_SRC_DIR_S922)),, \
	    $(ACP) $(AML_UBOOT_SRC_PATH_S922)/../bl2/bin/g12b/bl2.bin \
		$(AML_UBOOT_SRC_PATH_S922)/../bl30/bin/g12b/bl30.bin \
		$(AML_UBOOT_SRC_PATH_S922)/../bl31/bin/g12b/bl31.img \
		$(AML_UBOOT_SRC_PATH_S922)/../bl32/bin/g12b/bl32.img \
		$(PRODUCT_OUT)/unsigned)

#	cd device/amlogic/s922x/bl_signing_tool && \
		./amlogic-create-unsigned.sh $(abspath $(PRODUCT_OUT))/unsigned
#	$(ACP) device/amlogic/s922x/u-boot.bin $(PRODUCT_OUT)/u-boot.bin

	$(ACP) device/amazon/raven/u-boot.bin $(PRODUCT_OUT)/u-boot.bin

	$(ACP) vendor/amazon/signed-images/raven/user/arb_version.txt $(PRODUCT_OUT)/unsigned/

	@echo "Built U-Boot successfully"

include $(BUILD_PHONY_PACKAGE)
endif
