/*
 * drivers/amlogic/input/keyboard/gpio_keypad.h
 *
 * Copyright (C) 2017 Amlogic, Inc. All rights reserved.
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
#ifdef CONFIG_AMZ_PRIV
#include "../../../misc/amz_priv.h"
extern struct priv_work_data *pw_data;
static struct workqueue_struct *priv_workq;
#endif


struct pin_desc {
	int current_status;
	struct gpio_desc *desc;
	int irq_num;
	u32 code;
	const char *name;
};

struct gpio_keypad {
	int key_size;
	int use_irq;//1:irq mode ; 0:polling mode
	int scan_period;
	int current_irq;
	int count;
	int index;
	int config_major;
	char config_name[20];
	struct class *config_class;
	struct device *config_dev;
	struct pin_desc *key;
	struct pin_desc *current_key;
	struct timer_list polling_timer;
	struct input_dev *input_dev;
};
