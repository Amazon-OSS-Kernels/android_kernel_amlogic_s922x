/*
 * drivers/amlogic/input/keyboard/gpio_keypad.c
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
#include <linux/module.h>
#include <linux/init.h>
#include <linux/input.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/slab.h>
#include <linux/amlogic/pm.h>
#include <dt-bindings/gpio/meson-g12a-gpio.h>
#include "../../../gpio/gpiolib.h"
#include "gpio_keypad.h"

#undef pr_fmt
#define pr_fmt(fmt) "gpio-keypad: " fmt

#define DEFAULT_SCAN_PERION	20
#define	DEFAULT_POLL_MODE	0
#define KEY_JITTER_COUNT	1
#define MOD_NAME			"gpio_key"



static struct gpio_keypad *gp_kp;
static bool mode_flag = NULL;

static irqreturn_t gpio_irq_handler(int irq, void *data)
{
	struct gpio_keypad *keypad;

	keypad = (struct gpio_keypad *)data;
	keypad->current_irq  = irq;
	keypad->count++;
	mod_timer(&(keypad->polling_timer),
			jiffies+msecs_to_jiffies(20));
	return IRQ_HANDLED;
}

#ifdef CONFIG_AMZ_PRIV
struct workqueue_struct *amz_priv_get_workq(void)
{
	return priv_workq;
}

void handle_privacy_button_pressed(unsigned long pressed)
{
	unsigned int delay;
	int event_handled = 0;

	if (pw_data && priv_workq && !pressed && pw_data->cur_priv && !mode_flag) {
		/* exit priv mode right away */
		pr_info("%s:%u: exit priv mode now\n", __func__, __LINE__);
		if (amz_priv_trigger(0)) {
			pr_info("%s:%u exit priv failed\n", __func__, __LINE__);
		} else {
			pr_info("%s:%d:\n", __func__, __LINE__);
			event_handled = 1;
		}
	}

	if ((pw_data && priv_workq && !pressed) && (!pw_data->cur_priv) && mode_flag
		       && !event_handled) {
		pr_debug("%s:%d: queuing work\n", __func__, __LINE__);
		/*
		 * queue work to start priv mode in max time
		 */
		delay = 0;
		queue_delayed_work(priv_workq, &pw_data->dwork, delay);
		amz_priv_timer_sysfs(1);
	}
}
#endif


static struct pin_desc *get_current_key(struct gpio_keypad *keypad)
{
	int i;

	for (i = 0; i < keypad->key_size; i++) {
		if (keypad->current_irq == keypad->key[i].irq_num)
			return &(keypad->key[i]);
	}
	return NULL;
}
static void report_key_code(struct gpio_keypad *keypad, int gpio_val)
{
	struct pin_desc *key;

	if (keypad->count < KEY_JITTER_COUNT)
		keypad->count++;
	else {
		key = keypad->current_key;
		key->current_status = gpio_val;
		if (key->current_status) {
			if (strcmp(key->name, "mute") != 0)
				input_report_key(keypad->input_dev,
					key->code, 0);
			if (keypad->use_irq)
				enable_irq(key->irq_num);
			dev_info(&(keypad->input_dev->dev),
				"key %d up.\n",
				key->code);
		} else {
			if (strcmp(key->name, "mute") != 0)
				input_report_key(keypad->input_dev,
					key->code, 1);
			if (keypad->use_irq)
				disable_irq_nosync(key->irq_num);

			dev_info(&(keypad->input_dev->dev),
				"key %d down.\n",
				key->code);
		}

		if (strcmp(key->name, "mute") == 0) {
			input_report_key(keypad->input_dev, key->code, 1);
			input_report_key(keypad->input_dev, key->code, 0);
		}
		input_sync(keypad->input_dev);

		keypad->count = 0;
	}
}

static void polling_timer_handler(unsigned long data)
{
	struct gpio_keypad *keypad;
	struct pin_desc *key;
	int gpio_val;
	int i;

	keypad = (struct gpio_keypad *)data;
	if (keypad->use_irq) {//irq mode
		keypad->current_key = get_current_key(keypad);
		if (!(keypad->current_key))
			return;
		key = keypad->current_key;
		gpio_val = gpiod_get_value(key->desc);
		if (key->current_status != gpio_val)
			report_key_code(keypad, gpio_val);
		else
			keypad->count = 0;
		if (key->current_status == 0)
			mod_timer(&(keypad->polling_timer),
				jiffies+msecs_to_jiffies(keypad->scan_period));
	} else {//polling mode
		//kp_work(keypad);
		for (i = 0; i < keypad->key_size; i++) {
			gpio_val = gpiod_get_value(keypad->key[i].desc);
			if (keypad->key[i].current_status != gpio_val) {
				keypad->index = i;
				keypad->current_key = &(keypad->key[i]);
				report_key_code(keypad, gpio_val);
#ifdef CONFIG_AMZ_PRIV
				if (strcmp(keypad->key[i].name, "mute") == 0)
						handle_privacy_button_pressed(0);
				if (gpio_val) {
					if (strcmp(keypad->key[i].name, "mute") == 0)
						mode_flag = 1;
				} else {
					if (strcmp(keypad->key[i].name, "mute") == 0)
						mode_flag = 0;
				}
#endif
				} else if (keypad->index ==  i)
					keypad->count = 0;
			mod_timer(&(keypad->polling_timer),
			jiffies+msecs_to_jiffies(keypad->scan_period));
		}
	}
}

int amlogic_gpio_name_map_num(struct platform_device *pdev, const char *value)
{
	return of_property_read_string(pdev->dev.of_node, "key_pin",  &value);
}

static int gpio_key_config_open(struct inode *inode,  struct file *file)
{
	file->private_data = gp_kp;
	return 0;
}

static int gpio_key_config_release(struct inode *inode,  struct file *file)
{
	file->private_data = NULL;
	return 0;
}

static const struct file_operations keypad_fops = {
	.owner      = THIS_MODULE,
	.open       = gpio_key_config_open,
	.release    = gpio_key_config_release,
};


static int register_keypad_dev(struct gpio_keypad  *kp)
{
	int ret = 0;

	strcpy(kp->config_name, "gpio_keyboard");
	ret = register_chrdev(0, kp->config_name, &keypad_fops);
	if (ret <= 0) {
		dev_info(&kp->input_dev->dev, "register char device error\n");
		return  ret;
	}
	kp->config_major = ret;
	dev_info(&kp->input_dev->dev, "gpio keypad major:%d\n", ret);
	kp->config_class = class_create(THIS_MODULE, kp->config_name);
	kp->config_dev = device_create(kp->config_class, NULL,
		MKDEV(kp->config_major, 0), NULL, kp->config_name);
	return ret;
}


static int meson_gpio_kp_probe(struct platform_device *pdev)
{
	struct gpio_desc *desc;
	int ret, i;
	struct input_dev *input_dev;
	struct gpio_keypad *keypad;
	const char *str;
	int *key_param = NULL;

#ifdef CONFIG_AMZ_PRIV
	amz_priv_kickoff(&pdev->dev);
	if (pw_data) {
		priv_workq = alloc_workqueue("priv_workq", WQ_UNBOUND, 1);
		if (priv_workq) {
			INIT_DELAYED_WORK(&pw_data->dwork,
					  start_privacy_timer_func);
			pr_debug("%s:%u created priv_workq..\n",
				 __func__, __LINE__);
		} else {
			pr_err("%s:%u create priv_workq failed continuing..\n",
			       __func__, __LINE__);
		}
	} else {
		pr_warn("%s:%u: pw_data is NULL\n", __func__, __LINE__);
	}
#endif

	if (!(pdev->dev.of_node)) {
		dev_err(&pdev->dev,
			"pdev->dev.of_node == NULL!\n");
		return -EINVAL;
	}
	keypad = devm_kzalloc(&pdev->dev,
		sizeof(struct gpio_keypad), GFP_KERNEL);
	if (!keypad)
		return -EINVAL;
	ret = of_property_read_u32(pdev->dev.of_node,
		"detect_mode", &(keypad->use_irq));
	if (ret)
		//The default mode is polling.
		keypad->use_irq = DEFAULT_POLL_MODE;
	ret = of_property_read_u32(pdev->dev.of_node,
		"scan_period", &(keypad->scan_period));
	if (ret)
		//The default scan period is 20.
		keypad->scan_period = DEFAULT_SCAN_PERION;
	ret = of_property_read_u32(pdev->dev.of_node,
		"key_num", &(keypad->key_size));
	if (ret) {
		dev_err(&pdev->dev,
			"failed to get key_num!\n");
		return -EINVAL;
	}
	pr_info("key_num is %d\n", keypad->key_size);
	keypad->key = devm_kzalloc(&pdev->dev,
		(keypad->key_size)*sizeof(*(keypad->key)), GFP_KERNEL);
	if (!(keypad->key))
		return -EINVAL;

	for (i = 0; i < keypad->key_size; i++) {
		ret = of_property_read_string_index(pdev->dev.of_node,
			 "key_name", i, &(keypad->key[i].name));
		if (ret < 0) {
			dev_info(&pdev->dev,
				 "gpio_key: find key_name=%d finished\n", i);
			break;
		}
	}

	key_param = kzalloc((sizeof(*key_param))*(keypad->key_size),
						GFP_KERNEL);
	if (!key_param)
		goto get_param_mem_fail;

	ret = of_property_read_u32_array(pdev->dev.of_node,
		 "key_code", key_param,  keypad->key_size);
	if (ret) {
		dev_info(&pdev->dev, "gpio_key: failed to get key_code!\n");
		goto get_key_param_failed;
	}

	for (i = 0; i < keypad->key_size; i++) {
		keypad->key[i].code = *(key_param+i);
		keypad->key[i].current_status = 1;
	}

	for (i = 0; i < keypad->key_size; i++) {
		//get all gpio desc.

		ret = of_property_read_string_index(pdev->dev.of_node,
			"key_pin", i, &str);
		dev_info(&pdev->dev, "gpio_key: %d name(%s) pin(%s)\n",
			 i, (keypad->key[i].name), str);
		if (ret < 0) {
			dev_info(&pdev->dev,
				 "gpio_key: find key_name=%d finished\n", i);
			break;
		}
		ret = amlogic_gpio_name_map_num(pdev, str);
		dev_info(&pdev->dev, "amlogic_gpio_name_map_num pin %d!%s::\n",
			 ret, str);
		if (ret < 0) {
			dev_info(&pdev->dev, "gpio_key bad pin !\n");
			goto get_key_param_failed;
		}
		desc = of_get_named_gpiod_flags(pdev->dev.of_node,
			"key_pin",  i,  NULL);
		keypad->key[i].desc = desc;

		gpiod_direction_input(keypad->key[i].desc);
		gpiod_set_pull(keypad->key[i].desc, GPIOD_PULL_UP);
	}
	//input
	input_dev = input_allocate_device();
	if (!input_dev)
		return -EINVAL;
	set_bit(EV_KEY,  input_dev->evbit);
	for (i = 0; i < keypad->key_size; i++) {
		set_bit(keypad->key[i].code,  input_dev->keybit);
		dev_info(&pdev->dev, "%s key(%d) registed.\n",
			keypad->key[i].name, keypad->key[i].code);
	}
	input_dev->name = "gpio_keypad";
	input_dev->phys = "gpio_keypad/input0";
	input_dev->dev.parent = &pdev->dev;
	input_dev->id.bustype = BUS_ISA;
	input_dev->id.vendor = 0x0001;
	input_dev->id.product = 0x0001;
	input_dev->id.version = 0x0100;
	input_dev->rep[REP_DELAY] = 0xffffffff;
	input_dev->rep[REP_PERIOD] = 0xffffffff;
	input_dev->keycodesize = sizeof(unsigned short);
	input_dev->keycodemax = 0x1ff;
	keypad->input_dev = input_dev;
	ret = input_register_device(keypad->input_dev);
	if (ret < 0) {
		input_free_device(keypad->input_dev);
		return -EINVAL;
	}
	platform_set_drvdata(pdev, keypad);
	keypad->count = 0;
	keypad->index = -1;
	setup_timer(&(keypad->polling_timer),
		polling_timer_handler, (unsigned long) keypad);
	if (keypad->use_irq) {
		for (i = 0; i < keypad->key_size; i++) {
			keypad->key[i].irq_num =
				gpiod_to_irq(keypad->key[i].desc);
			ret = devm_request_irq(&pdev->dev,
				keypad->key[i].irq_num,
				gpio_irq_handler, IRQF_TRIGGER_FALLING,
				"gpio_keypad", keypad);
			if (ret) {
				dev_err(&pdev->dev,
					"Requesting irq failed!\n");
				input_free_device(keypad->input_dev);
				del_timer(&(keypad->polling_timer));
				return -EINVAL;
			}
		}
	} else {
		mod_timer(&(keypad->polling_timer),
			jiffies+msecs_to_jiffies(keypad->scan_period));
	}
	gp_kp = keypad;

	register_keypad_dev(keypad);
	mode_flag = gpiod_get_value(keypad->key[0].desc);
	handle_privacy_button_pressed(0);

	return 0;
get_key_param_failed:
	kfree(key_param);
get_param_mem_fail:
	kfree(keypad->key);
	kfree(keypad);
	return -1;
}

static int meson_gpio_kp_remove(struct platform_device *pdev)
{
	struct gpio_keypad *keypad;

	keypad = platform_get_drvdata(pdev);
	input_unregister_device(keypad->input_dev);
	input_free_device(keypad->input_dev);
	del_timer(&(keypad->polling_timer));
	return 0;
}

static const struct of_device_id key_dt_match[] = {
	{	.compatible = "amlogic, gpio_keypad", },
	{},
};

static int meson_gpio_kp_suspend(struct platform_device *dev,
	pm_message_t state)
{
	struct gpio_keypad *pdata;

	pdata = (struct gpio_keypad *)platform_get_drvdata(dev);
	if (!pdata->use_irq)
		del_timer(&(pdata->polling_timer));
	return 0;
}

static int meson_gpio_kp_resume(struct platform_device *dev)
{
	int i;
	struct gpio_keypad *pdata;

	pdata = (struct gpio_keypad *)platform_get_drvdata(dev);
	if (!pdata->use_irq)
		mod_timer(&(pdata->polling_timer),
			jiffies+msecs_to_jiffies(5));
	if (get_resume_method() == POWER_KEY_WAKEUP) {
		for (i = 0; i < pdata->key_size; i++) {
			if (pdata->key[i].code == KEY_POWER) {
				pr_info("gpio keypad wakeup\n");
				input_report_key(pdata->input_dev,
					KEY_POWER,  1);
				input_sync(pdata->input_dev);
				input_report_key(pdata->input_dev,
					KEY_POWER,  0);
				input_sync(pdata->input_dev);
				break;
			}
		}
	}
	return 0;
}

static struct platform_driver meson_gpio_kp_driver = {
	.probe = meson_gpio_kp_probe,
	.remove = meson_gpio_kp_remove,
	.suspend = meson_gpio_kp_suspend,
	.resume = meson_gpio_kp_resume,
	.driver = {
		.name = "gpio-keypad",
		.of_match_table = key_dt_match,
	},
};


static int __init gpio_key_init(void)
{
	return platform_driver_register(&meson_gpio_kp_driver);
}

static void __exit gpio_key_exit(void)
{
	platform_driver_unregister(&meson_gpio_kp_driver);
}

module_init(gpio_key_init);
module_exit(gpio_key_exit);

MODULE_AUTHOR("Amlogic");
MODULE_DESCRIPTION("GPIO Keypad Driver");
MODULE_LICENSE("GPL");
