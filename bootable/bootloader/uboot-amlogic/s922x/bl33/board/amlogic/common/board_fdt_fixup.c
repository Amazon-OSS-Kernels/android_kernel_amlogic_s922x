/*
 * board_fdt_fixup.c
 *
 * Copyright 2017 Amazon.com, Inc. or its affiliates. All Rights Reserved.
 */

#include "amzn_secure_boot.h"
#include <common.h>
#include <malloc.h>
#include <fdt_support.h>
#include <libfdt.h>

#if defined(UFBL_FEATURE_UNLOCK)
extern int amzn_device_unlock_status;
#endif
void amzn_disable_vendor_verity_maybe(void *fdt);

extern bool secure_boot_enabled(void);

/*
 * read fos_flags from idme
 */
unsigned long get_fos_flags(void)
{
	unsigned long flags = 0;

#ifdef  CONFIG_IDME
	char fos_buf[16];
	int ret = 0;
	ret = idme_get_var_external("fos_flags", fos_buf, sizeof(fos_buf));

	if (ret < 0) {
		printf("get idme fos_flags Error\n");
		return 0;
	}
	flags =  simple_strtoul(fos_buf, NULL, 16);
#endif
	printf("fos_flags=%x\n", flags);
	return flags;
}


/*
 * Checks whether dm-verity is disabled
 * For locked production device , always return false
 * For unlocked/engineering device, check amazon fos_flags
 *      if bit7 is set, return true
 *      if bit7 is clear, return false
 */
/* TODO: Update code to use FOS_FLAGS_DM_VERITY_OFF inside idme.h */
#define	PLATFORM_FOS_FLAGS_DM_VERITY_OFF   (1 << 7)
bool amzn_dm_verity_is_off(int unlock_status)
{
	int lock_state;
	lock_state = ((unlock_status == 0)
		&& (amzn_target_device_type() != AMZN_ENGINEERING_DEVICE));

	if (lock_state) {
		/* Locked device: dm-verity is on and cannot be off */
		return false;
	} else if (get_fos_flags() & PLATFORM_FOS_FLAGS_DM_VERITY_OFF) {
		/*
		 * Unlocked/Engineering device with bit 7 set
		 * in fos_flags, dm-verity is off
		 */
		return true;
	} else {
		/* dm-verity is on otherwise */
		return false;
	}
}

int board_fixup_fdt(void *blob)
{
	int err, nodeoffset, len = 0;
	const char *str = NULL;
	char *new_str = NULL;
	size_t new_str_size = 0;

	printf("begin amzn fdt fixup\n");

	amzn_disable_vendor_verity_maybe(blob);

	err = fdt_check_header(blob);

	if (err < 0) {
		printf("%s: Invalid FDT blob: %s\n",
			__FUNCTION__, fdt_strerror(err));
		return err;
	}

	err = fdt_path_offset(blob, "/chosen");

	if (err < 0) {
		printf("%s: Cannot find /chosen node: %s\n",
			__FUNCTION__, fdt_strerror(err));
		return err;
	}
	nodeoffset = err;

	/* Retrieve the cmdline string */
	str = fdt_getprop_namelen(blob, nodeoffset,
			"bootargs", strlen("bootargs"), &len);

	if (!str) {
		printf("%s: Unable to locate bootargs property",
			__FUNCTION__);
		return -FDT_ERR_NOTFOUND;
	}

	/* Construct a new string adding our own fields */
	new_str_size = strlen(str) +
		strlen(" androidboot.secure_cpu=1 androidboot.prod=1" \
		       " androidboot.arb_enabled=1") + 1;
	new_str = malloc(new_str_size);

	if (!new_str) {
		printf("%s: Unable to allocate memory\n",
			__FUNCTION__);
		return -FDT_ERR_NOSPACE;
	}

	err = snprintf(new_str, new_str_size,
		"%s androidboot.secure_cpu=%d androidboot.prod=%d" \
		" androidboot.arb_enabled=%d", str,
		(secure_boot_enabled() == true) ? 1 : 0,
		(amzn_target_device_type() == AMZN_ENGINEERING_DEVICE) ? 0 : 1,
		run_command("query ARB", 0));

	if (err < 0) {
		printf("%s: snprintf error\n", __FUNCTION__);
	} else if (err >= new_str_size) {
		printf("%s: Truncated bootargs string\n", __FUNCTION__);
		free(new_str);
		return -FDT_ERR_TRUNCATED;
	}

#if defined(UFBL_FEATURE_UNLOCK)
#define MAX_UNLOCK_STR_SIZE 150
	char unlock_str[MAX_UNLOCK_STR_SIZE] = {0};

	err = snprintf(unlock_str, MAX_UNLOCK_STR_SIZE," androidboot.unlocked_kernel=%s androidboot.veritymode=%s root=/dev/%s ",
		(amzn_device_unlock_status == 1) ? "true" : "false",
		(amzn_dm_verity_is_off(amzn_device_unlock_status) == true) ? "disabled" : "eio",
		(amzn_dm_verity_is_off(amzn_device_unlock_status) == true) ? "mmcblk0p10" : "dm-0 dm=\"system none ro,0 1 android-verity /dev/mmcblk0p10\"");

        if (err < 0) {
                printf("%s: snprintf error\n", __FUNCTION__);
        } else if (err >= MAX_UNLOCK_STR_SIZE) {
                printf("%s: Truncated bootargs string\n", __FUNCTION__);
                free(new_str);
                return -FDT_ERR_TRUNCATED;
        }

	new_str_size += strlen(unlock_str) +1;
	new_str = realloc(new_str, new_str_size);
	if (!new_str) {
		printf("%s: Unable to allocate memory\n",
			__FUNCTION__);
		return -FDT_ERR_NOSPACE;
	}
	strncat(new_str, unlock_str, strlen(unlock_str) + 1);
#endif

	err = fdt_setprop(blob, nodeoffset,
		"bootargs", new_str, strlen(new_str) + 1);

	if (err < 0)
		printf("%s: fdt_setprop failed: %s",
			__FUNCTION__, fdt_strerror(err));

	free(new_str);

	printf("finish amzn fdt fixup\n");
	return err;
}

/* If dm-verity is OFF by fos_flags, we need to remove the 'verity' for vendor parititon */
void amzn_disable_vendor_verity_maybe(void *fdt) {
	int offset = 0;
	int len = 0;
	const void* vendor_fsmgr_flags = NULL;
	const char* node_name = "fsmgr_flags";
	// under /sys/firmware/devicetree/base
	const char* node_dir_name = "/firmware/android/fstab/vendor";
	char* buffer = NULL;
	char* target_buffer = NULL;
	int unlocked = amzn_device_unlock_status;

	/* do nothing if dm-verity is ON */
	if (amzn_dm_verity_is_off(unlocked) == 0) {
		return;
	}

	offset = fdt_path_offset(fdt, node_dir_name);
	if (offset < 0) {
		printf("[DM-VERITY] Couldn't find vendor node, do nothing!\n");
		return;
	}

	vendor_fsmgr_flags = fdt_getprop(fdt, offset, node_name, &len);
	if (!vendor_fsmgr_flags || !len) {
		printf("[DM-VERITY] couldn't get node %s/%sm, do nothing!\n",
				node_dir_name, node_name);
		return;
	}

	buffer = malloc(len+1);
	if (!buffer) {
		printf("[DM-VERITY] allocate temp buffer failed, do nothing!\n");
		return;
	}
	memcpy(buffer, vendor_fsmgr_flags, len);
	buffer[len] = '\0';

	len = strlen(buffer);

	printf("[DM-VERITY] Found vendor fsmgr_flags value is [%s]\n", buffer);

	char *found_ptr = strstr(buffer, "verify");
	int len_verify = strlen("verify");
	int i = 0;
	if (found_ptr && (found_ptr == buffer || *(found_ptr - 1) == ',') &&
	    (found_ptr + len_verify == buffer + len || *(found_ptr + len_verify) == ',')) {
		printf("[DM-VERITY] found verify, erase it!\n");
		char *from = found_ptr + len_verify;
		char *to = found_ptr;
		while (from < buffer + len) {
			if (from == found_ptr + len_verify &&
			    *from == ',' &&
			    (found_ptr == buffer || *(found_ptr - 1) == ',')) {
				// skip coping the unnecessary ','
				++from;
			} else {
				*to = *from;
				++to;
				++from;
			}
		}
		*to = '\0';
		if (to > buffer && *(to-1) == ',') {  // remove the possible trailing ','
			*(to-1) = '\0';
		}
	} else {
		printf("[DM-VERITY] don't find verify, do nothing!\n");
		free(buffer);
		return;
	}
	printf("[DM-VERITY] change fsmgr_flags to [%s]\n", buffer);
	fdt_setprop(fdt, offset, "fsmgr_flags", buffer, strlen(buffer) + 1);
	free(buffer);
}

