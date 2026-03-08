/*
 * drivers/amlogic/clocksource/aml_timer.c
 *
 * Copyright (C) 2017-2019 Amazon Lab126. All rights reserved.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/cdev.h>
#include <linux/fs.h>
#include <linux/errno.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>

#define REG_ISA_TIMERE (0x3c62*4+0xffd00000)
#define MMAP_SIZE 0x1000

static int aml_xgpt_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long off = REG_ISA_TIMERE;
	unsigned int vm_size = vma->vm_end - vma->vm_start;
	unsigned long pfn = vma->vm_pgoff << PAGE_SHIFT;

	if (vm_size == 0 || vm_size > 4096 ||
				(pfn > (REG_ISA_TIMERE + MMAP_SIZE)))
		return -EAGAIN;
	vma->vm_page_prot = phys_mem_access_prot(file, vma->vm_pgoff,
			vm_size,
			vma->vm_page_prot);
	if (remap_pfn_range(vma, vma->vm_start, off >> PAGE_SHIFT,
		vm_size, vma->vm_page_prot)) {
		pr_err("set_cached: failed remap_pfn_range\n");
		return -EAGAIN;
	}
	return 0;
}

static const struct file_operations aml_xgpt_fops = {
	.owner = THIS_MODULE,
	.mmap = aml_xgpt_mmap,
};

static struct miscdevice aml_xgpt_miscdev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "aml_xgpt",
	.fops = &aml_xgpt_fops,
};

static int __init aml_timer_mod_init(void)
{
	pr_notice("aml_timer_mod_init\n");

	/* register miscdev node for userspace accessing */
	if (misc_register(&aml_xgpt_miscdev))
		pr_err("failed to register misc device: %s\n", "mt_xgpt");

	return 0;
}

static void __exit aml_timer_mod_exit(void)
{
	pr_info("%s : %d - Err.\n", __func__, __LINE__);
}

module_init(aml_timer_mod_init);
module_exit(aml_timer_mod_exit);

MODULE_AUTHOR("Amazon Lab126 Inc.");
MODULE_DESCRIPTION("Amazon Lab126 Local HRT timer");
MODULE_LICENSE("GPL v2");
