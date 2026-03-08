/*
 * linux/sound/soc/codecs/tlv320adc3101.c
 *
 * Copyright 2011 Amlogic
 * Author: Alex Deng <alex.deng@amlogic.com>
 * Based on sound/soc/codecs/tlv320aic320x and
 * TI driver for kernel 2.6.27.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */

#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/init.h>
#include <linux/delay.h>
#include <linux/pm.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/i2c.h>
#include <linux/cdev.h>
#include <linux/slab.h>

#include <sound/core.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include <sound/soc-dapm.h>
#include <sound/initval.h>
#include <sound/tlv.h>

#include "tlv320adc3101.h"

#define NUM_ADC3101		4

#define CLKIN_MCLK_PLL    3
#define CLKIN_BCLK_PLL    7
/* don't use pll */
#define CODEC_CLKIN_MCLK  0
/* don't use pll */
#define CODEC_CLKIN_BCLK  1

struct adc3101_tdm_rate_divs {
	u8 tdm_slot_num;
	u8 tdm_slot_width;
	u8 codec_clk_src;
	u8 r_val;
	u8 nadc;
	u8 madc;
	u8 aosr;
	u8 blck_N;
};

struct adc3101_priv {
	struct regmap *regmap;
	u32 sysclk;
	u32 power_cfg;
	u32 micpga_routing;
	bool swapdacs;
	int rstn_gpio;
	struct snd_soc_codec *codec;
	/* for more control */
	int codec_cnt;
	int codec_mask;
	unsigned int slot_number;
	struct i2c_client *client[NUM_ADC3101];
	u8 page_no;
	/* differential_pair
	 * 0: Single-ended;
	 * 1: Differential Pair;
	 */
	unsigned int differential_pair;
	u8 tdm_slot_num;
	u8 tdm_slot_width;
	struct workqueue_struct *enable_wq;
	struct work_struct nadc_enable_work;
	struct mutex codecMutex;
	u8 dsp_a_val;
};

enum{
	MASK_1 = 1 << 0,
	MASK_2 = 1 << 1,
	MASK_3 = 1 << 2,
	MASK_4 = 1 << 3
};

static int	lr_gain = 0x28;
module_param(lr_gain, int, 0664);
MODULE_PARM_DESC(lr_gain, "PGA Level Volume");

static struct snd_soc_codec *adc3101_codec_global[NUM_ADC3101];
static struct i2c_client *adc3101_i2c_global;

/* Creates an array of the Single Ended Widgets for ADC3101 */
static const DECLARE_TLV_DB_SCALE(adc_3101_vol_tlv, -1200, -50, 0);
static const DECLARE_TLV_DB_SCALE(micpga_gain_tlv, 0, 50, 0);

static const struct snd_kcontrol_new adc3101a_snd_controls[] = {
	SOC_DOUBLE_R_SX_TLV("ADC_A Digital Volume Control",
			    ADC3101_LADCVOL, ADC3101_RADCVOL, 0, 0x28,
			    0x68, adc_3101_vol_tlv),
	SOC_SINGLE("ADC_A Left Fine Volume", ADC3101_ADCFGA, 4, 4, 1),
	SOC_SINGLE("ADC_A Right Fine Volume", ADC3101_ADCFGA, 0, 4, 1),
	SOC_DOUBLE_R_TLV("ADC_A MICPGA Volume Ctrl",
			 ADC3101_LMICPGAVOL, ADC3101_RMICPGAVOL, 0, 0x50,
			 0, micpga_gain_tlv),
	SOC_SINGLE("ADC_A IN1_L Input Gain", ADC3101_LMICPGAPIN, 0, 1, 0),
	SOC_SINGLE("ADC_A IN2_L Input Gain", ADC3101_LMICPGAPIN, 2, 1, 0),
	SOC_SINGLE("ADC_A IN3_L Input Gain", ADC3101_LMICPGAPIN, 4, 1, 0),
	SOC_SINGLE("ADC_A DIF1_L Input Gain", ADC3101_LMICPGAPIN, 6, 1, 0),
	SOC_SINGLE("ADC_A DIF2_L Input Gain", ADC3101_LMICPGANIN, 4, 1, 0),
	SOC_SINGLE("ADC_A DIF3_L Input Gain", ADC3101_LMICPGANIN, 2, 1, 0),
	SOC_SINGLE("ADC_A IN1_R Input Gain", ADC3101_RMICPGAPIN, 0, 1, 0),
	SOC_SINGLE("ADC_A IN2_R Input Gain", ADC3101_RMICPGAPIN, 2, 1, 0),
	SOC_SINGLE("ADC_A IN3_R Input Gain", ADC3101_RMICPGAPIN, 4, 1, 0),
	SOC_SINGLE("ADC_A DIF1_R Input Gain", ADC3101_RMICPGAPIN, 6, 1, 0),
	SOC_SINGLE("ADC_A DIF2_R Input Gain", ADC3101_RMICPGANIN, 4, 1, 0),
	SOC_SINGLE("ADC_A DIF3_R Input Gain", ADC3101_RMICPGANIN, 2, 1, 0),
	SOC_SINGLE("ADC_A Left Mute", ADC3101_ADCFGA, 7, 1, 0),
	SOC_SINGLE("ADC_A Right Mute", ADC3101_ADCFGA, 3, 1, 0),
};

static const struct snd_kcontrol_new adc3101b_snd_controls[] = {
	SOC_DOUBLE_R_SX_TLV("ADC_B Digital Volume Control",
			    ADC3101_LADCVOL, ADC3101_RADCVOL, 0, 0x28,
			    0x68, adc_3101_vol_tlv),
	SOC_SINGLE("ADC_B Left Fine Volume", ADC3101_ADCFGA, 4, 4, 1),
	SOC_SINGLE("ADC_B Right Fine Volume", ADC3101_ADCFGA, 0, 4, 1),
	SOC_DOUBLE_R_TLV("ADC_B MICPGA Volume Ctrl",
			 ADC3101_LMICPGAVOL, ADC3101_RMICPGAVOL, 0, 0x50,
			 0, micpga_gain_tlv),
	SOC_SINGLE("ADC_B IN1_L Input Gain", ADC3101_LMICPGAPIN, 0, 1, 0),
	SOC_SINGLE("ADC_B IN2_L Input Gain", ADC3101_LMICPGAPIN, 2, 1, 0),
	SOC_SINGLE("ADC_B IN3_L Input Gain", ADC3101_LMICPGAPIN, 4, 1, 0),
	SOC_SINGLE("ADC_B DIF1_L Input Gain", ADC3101_LMICPGAPIN, 6, 1, 0),
	SOC_SINGLE("ADC_B DIF2_L Input Gain", ADC3101_LMICPGANIN, 4, 1, 0),
	SOC_SINGLE("ADC_B DIF3_L Input Gain", ADC3101_LMICPGANIN, 2, 1, 0),
	SOC_SINGLE("ADC_B IN1_R Input Gain", ADC3101_RMICPGAPIN, 0, 1, 0),
	SOC_SINGLE("ADC_B IN2_R Input Gain", ADC3101_RMICPGAPIN, 2, 1, 0),
	SOC_SINGLE("ADC_B IN3_R Input Gain", ADC3101_RMICPGAPIN, 4, 1, 0),
	SOC_SINGLE("ADC_B DIF1_R Input Gain", ADC3101_RMICPGAPIN, 6, 1, 0),
	SOC_SINGLE("ADC_B DIF2_R Input Gain", ADC3101_RMICPGANIN, 4, 1, 0),
	SOC_SINGLE("ADC_B DIF3_R Input Gain", ADC3101_RMICPGANIN, 2, 1, 0),
	SOC_SINGLE("ADC_B Left Mute", ADC3101_ADCFGA, 7, 1, 0),
	SOC_SINGLE("ADC_B Right Mute", ADC3101_ADCFGA, 3, 1, 0),
};

static const struct snd_kcontrol_new adc3101c_snd_controls[] = {
	SOC_DOUBLE_R_SX_TLV("ADC_C Digital Volume Control",
			    ADC3101_LADCVOL, ADC3101_RADCVOL, 0, 0x28,
			    0x68, adc_3101_vol_tlv),
	SOC_SINGLE("ADC_C Left Fine Volume", ADC3101_ADCFGA, 4, 4, 1),
	SOC_SINGLE("ADC_C Right Fine Volume", ADC3101_ADCFGA, 0, 4, 1),
	SOC_DOUBLE_R_TLV("ADC_C MICPGA Volume Ctrl",
			 ADC3101_LMICPGAVOL, ADC3101_RMICPGAVOL, 0, 0x50,
			 0, micpga_gain_tlv),
	SOC_SINGLE("ADC_C IN1_L Input Gain", ADC3101_LMICPGAPIN, 0, 1, 0),
	SOC_SINGLE("ADC_C IN2_L Input Gain", ADC3101_LMICPGAPIN, 2, 1, 0),
	SOC_SINGLE("ADC_C IN3_L Input Gain", ADC3101_LMICPGAPIN, 4, 1, 0),
	SOC_SINGLE("ADC_C DIF1_L Input Gain", ADC3101_LMICPGAPIN, 6, 1, 0),
	SOC_SINGLE("ADC_C DIF2_L Input Gain", ADC3101_LMICPGANIN, 4, 1, 0),
	SOC_SINGLE("ADC_C DIF3_L Input Gain", ADC3101_LMICPGANIN, 2, 1, 0),
	SOC_SINGLE("ADC_C IN1_R Input Gain", ADC3101_RMICPGAPIN, 0, 1, 0),
	SOC_SINGLE("ADC_C IN2_R Input Gain", ADC3101_RMICPGAPIN, 2, 1, 0),
	SOC_SINGLE("ADC_C IN3_R Input Gain", ADC3101_RMICPGAPIN, 4, 1, 0),
	SOC_SINGLE("ADC_C DIF1_R Input Gain", ADC3101_RMICPGAPIN, 6, 1, 0),
	SOC_SINGLE("ADC_C DIF2_R Input Gain", ADC3101_RMICPGANIN, 4, 1, 0),
	SOC_SINGLE("ADC_C DIF3_R Input Gain", ADC3101_RMICPGANIN, 2, 1, 0),
	SOC_SINGLE("ADC_C Left Mute", ADC3101_ADCFGA, 7, 1, 0),
	SOC_SINGLE("ADC_C Right Mute", ADC3101_ADCFGA, 3, 1, 0),
};

static const struct snd_kcontrol_new adc3101d_snd_controls[] = {
	SOC_DOUBLE_R_SX_TLV("ADC_D Digital Volume Control",
			    ADC3101_LADCVOL, ADC3101_RADCVOL, 0, 0x28,
			    0x68, adc_3101_vol_tlv),
	SOC_SINGLE("ADC_D Left Fine Volume", ADC3101_ADCFGA, 4, 4, 1),
	SOC_SINGLE("ADC_D Right Fine Volume", ADC3101_ADCFGA, 0, 4, 1),
	SOC_DOUBLE_R_TLV("ADC_D MICPGA Volume Ctrl",
			 ADC3101_LMICPGAVOL, ADC3101_RMICPGAVOL, 0, 0x50,
			 0, micpga_gain_tlv),
	SOC_SINGLE("ADC_D IN1_L Input Gain", ADC3101_LMICPGAPIN, 0, 1, 0),
	SOC_SINGLE("ADC_D IN2_L Input Gain", ADC3101_LMICPGAPIN, 2, 1, 0),
	SOC_SINGLE("ADC_D IN3_L Input Gain", ADC3101_LMICPGAPIN, 4, 1, 0),
	SOC_SINGLE("ADC_D DIF1_L Input Gain", ADC3101_LMICPGAPIN, 6, 1, 0),
	SOC_SINGLE("ADC_D DIF2_L Input Gain", ADC3101_LMICPGANIN, 4, 1, 0),
	SOC_SINGLE("ADC_D DIF3_L Input Gain", ADC3101_LMICPGANIN, 2, 1, 0),
	SOC_SINGLE("ADC_D IN1_R Input Gain", ADC3101_RMICPGAPIN, 0, 1, 0),
	SOC_SINGLE("ADC_D IN2_R Input Gain", ADC3101_RMICPGAPIN, 2, 1, 0),
	SOC_SINGLE("ADC_D IN3_R Input Gain", ADC3101_RMICPGAPIN, 4, 1, 0),
	SOC_SINGLE("ADC_D DIF1_R Input Gain", ADC3101_RMICPGAPIN, 6, 1, 0),
	SOC_SINGLE("ADC_D DIF2_R Input Gain", ADC3101_RMICPGANIN, 4, 1, 0),
	SOC_SINGLE("ADC_D DIF3_R Input Gain", ADC3101_RMICPGANIN, 2, 1, 0),
	SOC_SINGLE("ADC_D Left Mute", ADC3101_ADCFGA, 7, 1, 0),
	SOC_SINGLE("ADC_D Right Mute", ADC3101_ADCFGA, 3, 1, 0),
};

#define NADC_DIV_BCLK_SLOT16_B24 1
static const struct adc3101_tdm_rate_divs adc3101_tdm_divs[] = {
	/* tdm_slot_num tdm_slot_width nadc madc aosr blk_N */
	/* blck = tdm_slot_num*tdm_slot_width */
	/* codec_clk = nadc*madc*aosr */
	/* slot_width:16 */
	{2, 16, CLKIN_BCLK_PLL, 0x98, 1, 2, 128, 1},
	{4, 16, CLKIN_BCLK_PLL, 0x94, 1, 2, 128, 1},
	{8, 16, CLKIN_BCLK_PLL, 0x92, 1, 2, 128, 1},
	{16, 16, CODEC_CLKIN_BCLK, 0x11, 1, 2, 128, 1},

	/* slot_width:24 */
	{2, 24, CLKIN_BCLK_PLL, 0x98, 1, 2, 128, 1},
	{4, 24, CLKIN_BCLK_PLL, 0x94, 1, 3, 128, 1},
	{8, 24, CLKIN_BCLK_PLL, 0x92, 1, 3, 128, 1},
	{16, 24, CODEC_CLKIN_BCLK, 0x51, NADC_DIV_BCLK_SLOT16_B24, 3, 128, 1},

	/* slot_width:32 */
	{2, 32, CLKIN_BCLK_PLL, 0x94, 1, 2, 128, 1},
	{4, 32, CLKIN_BCLK_PLL, 0x92, 1, 2, 128, 1},
	{8, 32, CODEC_CLKIN_BCLK, 0x11, 1, 2, 128, 1},
	{16, 32, CODEC_CLKIN_BCLK, 0x11, 1, 2, 0, 1},
};

/* ADC_A Left input selection, Single Ended inputs and Differential inputs */
static const struct snd_kcontrol_new adc_a_left_input_mixer_controls[] = {
	SOC_DAPM_SINGLE("ADC_A IN1_L switch", ADC3101_LMICPGAPIN, 1, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A IN2_L switch", ADC3101_LMICPGAPIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A IN3_L switch", ADC3101_LMICPGAPIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A DIF1_L switch", ADC3101_LMICPGAPIN, 7, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A DIF2_L switch", ADC3101_LMICPGANIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A DIF3_L switch", ADC3101_LMICPGANIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A IN1_R switch", ADC3101_LMICPGANIN, 1, 0x1, 1),
};

/* ADC_A Right input selection, Single Ended inputs and Differential inputs */
static const struct snd_kcontrol_new adc_a_right_input_mixer_controls[] = {
	SOC_DAPM_SINGLE("ADC_A IN1_R switch", ADC3101_RMICPGAPIN, 1, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A IN2_R switch", ADC3101_RMICPGAPIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A IN3_R switch", ADC3101_RMICPGAPIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A DIF1_R switch", ADC3101_RMICPGAPIN, 7, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A DIF2_R switch", ADC3101_RMICPGANIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A DIF3_R switch", ADC3101_RMICPGANIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_A IN1_L switch", ADC3101_RMICPGANIN, 1, 0x1, 1),
};

/* ADC_A Left Digital Mic input for left ADC */
static const struct snd_kcontrol_new adc_a_left_input_dmic_controls[] = {
	SOC_DAPM_SINGLE("ADC_A Left ADC switch", ADC3101_ADCSETUP, 3, 0x1, 0),
};

/* ADC_A Right Digital Mic input for Right ADC */
static const struct snd_kcontrol_new adc_a_right_input_dmic_controls[] = {
	SOC_DAPM_SINGLE("ADC_A Right ADC switch", ADC3101_ADCSETUP, 2, 0x1, 0),
};

static const struct snd_soc_dapm_widget adc3101a_dapm_widgets[] = {
	/* Left Input Selection */
	SND_SOC_DAPM_MIXER("ADC_A Left Ip Select", SND_SOC_NOPM, 0, 0,
			   &adc_a_left_input_mixer_controls[0],
			   ARRAY_SIZE(adc_a_left_input_mixer_controls)),
	/* Right Input Selection */
	SND_SOC_DAPM_MIXER("ADC_A Right Ip Select", SND_SOC_NOPM, 0, 0,
			   &adc_a_right_input_mixer_controls[0],
			   ARRAY_SIZE(adc_a_right_input_mixer_controls)),
	/*PGA selection */
	SND_SOC_DAPM_PGA("ADC_A Left PGA", ADC3101_LMICPGAVOL, 7, 1, NULL,
			 0),
	SND_SOC_DAPM_PGA("ADC_A Right PGA", ADC3101_RMICPGAVOL, 7, 1, NULL,
			 0),

	/*Digital Microphone Input Control for Left/Right ADC */
	SND_SOC_DAPM_MIXER("ADC_A Left DMic Ip", SND_SOC_NOPM, 0, 0,
			   &adc_a_left_input_dmic_controls[0],
			   ARRAY_SIZE(adc_a_left_input_dmic_controls)),
	SND_SOC_DAPM_MIXER("ADC_A Right DMic Ip", SND_SOC_NOPM, 0, 0,
			   &adc_a_right_input_dmic_controls[0],
			   ARRAY_SIZE(adc_a_right_input_dmic_controls)),

	SND_SOC_DAPM_ADC("ADC_A Left ADC", "Capture",
			 ADC3101_ADCSETUP,
			 7, 0),
	SND_SOC_DAPM_ADC("ADC_A Right ADC", "Capture",
			 ADC3101_ADCSETUP, 6, 0),

	/* Inputs */
	SND_SOC_DAPM_INPUT("ADC_A_IN1_L"),
	SND_SOC_DAPM_INPUT("ADC_A_IN1_R"),
	SND_SOC_DAPM_INPUT("ADC_A_IN2_L"),
	SND_SOC_DAPM_INPUT("ADC_A_IN2_R"),
	SND_SOC_DAPM_INPUT("ADC_A_IN3_L"),
	SND_SOC_DAPM_INPUT("ADC_A_IN3_R"),
	SND_SOC_DAPM_INPUT("ADC_A_DIF1_L"),
	SND_SOC_DAPM_INPUT("ADC_A_DIF2_L"),
	SND_SOC_DAPM_INPUT("ADC_A_DIF3_L"),
	SND_SOC_DAPM_INPUT("ADC_A_DIF1_R"),
	SND_SOC_DAPM_INPUT("ADC_A_DIF2_R"),
	SND_SOC_DAPM_INPUT("ADC_A_DIF3_R"),
	SND_SOC_DAPM_INPUT("ADC_A_DMic_L"),
	SND_SOC_DAPM_INPUT("ADC_A_DMic_R"),
};


/* ADC_B Left input selection, Single Ended inputs and Differential inputs */
static const struct snd_kcontrol_new adc_b_left_input_mixer_controls[] = {
	SOC_DAPM_SINGLE("ADC_B IN1_L switch", ADC3101_LMICPGAPIN, 1, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B IN2_L switch", ADC3101_LMICPGAPIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B IN3_L switch", ADC3101_LMICPGAPIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B DIF1_L switch", ADC3101_LMICPGAPIN, 7, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B DIF2_L switch", ADC3101_LMICPGANIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B DIF3_L switch", ADC3101_LMICPGANIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B IN1_R switch", ADC3101_LMICPGANIN, 1, 0x1, 1),
};

/* ADC_B Right input selection, Single Ended inputs and Differential inputs */
static const struct snd_kcontrol_new adc_b_right_input_mixer_controls[] = {
	SOC_DAPM_SINGLE("ADC_B IN1_R switch", ADC3101_RMICPGAPIN, 1, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B IN2_R switch", ADC3101_RMICPGAPIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B IN3_R switch", ADC3101_RMICPGAPIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B DIF1_R switch", ADC3101_RMICPGAPIN, 7, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B DIF2_R switch", ADC3101_RMICPGANIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B DIF3_R switch", ADC3101_RMICPGANIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_B IN1_L switch", ADC3101_RMICPGANIN, 1, 0x1, 1),
};

/* ADC_B Left Digital Mic input for left ADC */
static const struct snd_kcontrol_new adc_b_left_input_dmic_controls[] = {
	SOC_DAPM_SINGLE("ADC_B Left ADC switch", ADC3101_ADCSETUP, 3, 0x1, 0),
};

/* ADC_B Right Digital Mic input for Right ADC */
static const struct snd_kcontrol_new adc_b_right_input_dmic_controls[] = {
	SOC_DAPM_SINGLE("ADC_B Right ADC switch", ADC3101_ADCSETUP, 2, 0x1, 0),
};

static const struct snd_soc_dapm_widget adc3101b_dapm_widgets[] = {
	/* Left Input Selection */
	SND_SOC_DAPM_MIXER("ADC_B Left Ip Select", SND_SOC_NOPM, 0, 0,
			   &adc_b_left_input_mixer_controls[0],
			   ARRAY_SIZE(adc_b_left_input_mixer_controls)),
	/* Right Input Selection */
	SND_SOC_DAPM_MIXER("ADC_B Right Ip Select", SND_SOC_NOPM, 0, 0,
			   &adc_b_right_input_mixer_controls[0],
			   ARRAY_SIZE(adc_b_right_input_mixer_controls)),
	/*PGA selection */
	SND_SOC_DAPM_PGA("ADC_B Left PGA", ADC3101_LMICPGAVOL, 7, 1, NULL,
			 0),
	SND_SOC_DAPM_PGA("ADC_B Right PGA", ADC3101_RMICPGAVOL, 7, 1, NULL,
			 0),

	/*Digital Microphone Input Control for Left/Right ADC */
	SND_SOC_DAPM_MIXER("ADC_B Left DMic Ip", SND_SOC_NOPM, 0, 0,
			   &adc_b_left_input_dmic_controls[0],
			   ARRAY_SIZE(adc_b_left_input_dmic_controls)),
	SND_SOC_DAPM_MIXER("ADC_B Right DMic Ip", SND_SOC_NOPM, 0, 0,
			   &adc_b_right_input_dmic_controls[0],
			   ARRAY_SIZE(adc_b_right_input_dmic_controls)),

	SND_SOC_DAPM_ADC("ADC_B Left ADC", "Capture",
			 ADC3101_ADCSETUP,
			 7, 0),
	SND_SOC_DAPM_ADC("ADC_B Right ADC", "Capture",
			 ADC3101_ADCSETUP, 6, 0),

	/* Inputs */
	SND_SOC_DAPM_INPUT("ADC_B_IN1_L"),
	SND_SOC_DAPM_INPUT("ADC_B_IN1_R"),
	SND_SOC_DAPM_INPUT("ADC_B_IN2_L"),
	SND_SOC_DAPM_INPUT("ADC_B_IN2_R"),
	SND_SOC_DAPM_INPUT("ADC_B_IN3_L"),
	SND_SOC_DAPM_INPUT("ADC_B_IN3_R"),
	SND_SOC_DAPM_INPUT("ADC_B_DIF1_L"),
	SND_SOC_DAPM_INPUT("ADC_B_DIF2_L"),
	SND_SOC_DAPM_INPUT("ADC_B_DIF3_L"),
	SND_SOC_DAPM_INPUT("ADC_B_DIF1_R"),
	SND_SOC_DAPM_INPUT("ADC_B_DIF2_R"),
	SND_SOC_DAPM_INPUT("ADC_B_DIF3_R"),
	SND_SOC_DAPM_INPUT("ADC_B_DMic_L"),
	SND_SOC_DAPM_INPUT("ADC_B_DMic_R"),
};


/* ADC_C Left input selection, Single Ended inputs and Differential inputs */
static const struct snd_kcontrol_new adc_c_left_input_mixer_controls[] = {
	SOC_DAPM_SINGLE("ADC_C IN1_L switch", ADC3101_LMICPGAPIN, 1, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C IN2_L switch", ADC3101_LMICPGAPIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C IN3_L switch", ADC3101_LMICPGAPIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C DIF1_L switch", ADC3101_LMICPGAPIN, 7, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C DIF2_L switch", ADC3101_LMICPGANIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C DIF3_L switch", ADC3101_LMICPGANIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C IN1_R switch", ADC3101_LMICPGANIN, 1, 0x1, 1),
};

/* ADC_C Right input selection, Single Ended inputs and Differential inputs */
static const struct snd_kcontrol_new adc_c_right_input_mixer_controls[] = {
	SOC_DAPM_SINGLE("ADC_C IN1_R switch", ADC3101_RMICPGAPIN, 1, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C IN2_R switch", ADC3101_RMICPGAPIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C IN3_R switch", ADC3101_RMICPGAPIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C DIF1_R switch", ADC3101_RMICPGAPIN, 7, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C DIF2_R switch", ADC3101_RMICPGANIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C DIF3_R switch", ADC3101_RMICPGANIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_C IN1_L switch", ADC3101_RMICPGANIN, 1, 0x1, 1),
};

/* ADC_C Left Digital Mic input for left ADC */
static const struct snd_kcontrol_new adc_c_left_input_dmic_controls[] = {
	SOC_DAPM_SINGLE("ADC_C Left ADC switch", ADC3101_ADCSETUP, 3, 0x1, 0),
};

/* ADC_C Right Digital Mic input for Right ADC */
static const struct snd_kcontrol_new adc_c_right_input_dmic_controls[] = {
	SOC_DAPM_SINGLE("ADC_C Right ADC switch", ADC3101_ADCSETUP, 2, 0x1, 0),
};

static const struct snd_soc_dapm_widget adc3101c_dapm_widgets[] = {
	/* Left Input Selection */
	SND_SOC_DAPM_MIXER("ADC_C Left Ip Select", SND_SOC_NOPM, 0, 0,
			   &adc_c_left_input_mixer_controls[0],
			   ARRAY_SIZE(adc_c_left_input_mixer_controls)),
	/* Right Input Selection */
	SND_SOC_DAPM_MIXER("ADC_C Right Ip Select", SND_SOC_NOPM, 0, 0,
			   &adc_c_right_input_mixer_controls[0],
			   ARRAY_SIZE(adc_c_right_input_mixer_controls)),
	/*PGA selection */
	SND_SOC_DAPM_PGA("ADC_C Left PGA", ADC3101_LMICPGAVOL, 7, 1, NULL,
			 0),
	SND_SOC_DAPM_PGA("ADC_C Right PGA", ADC3101_RMICPGAVOL, 7, 1, NULL,
			 0),

	/*Digital Microphone Input Control for Left/Right ADC */
	SND_SOC_DAPM_MIXER("ADC_C Left DMic Ip", SND_SOC_NOPM, 0, 0,
			   &adc_c_left_input_dmic_controls[0],
			   ARRAY_SIZE(adc_c_left_input_dmic_controls)),
	SND_SOC_DAPM_MIXER("ADC_C Right DMic Ip", SND_SOC_NOPM, 0, 0,
			   &adc_c_right_input_dmic_controls[0],
			   ARRAY_SIZE(adc_c_right_input_dmic_controls)),

	SND_SOC_DAPM_ADC("ADC_C Left ADC", "Capture",
			 ADC3101_ADCSETUP,
			 7, 0),
	SND_SOC_DAPM_ADC("ADC_C Right ADC", "Capture",
			 ADC3101_ADCSETUP, 6, 0),

	/* Inputs */
	SND_SOC_DAPM_INPUT("ADC_C_IN1_L"),
	SND_SOC_DAPM_INPUT("ADC_C_IN1_R"),
	SND_SOC_DAPM_INPUT("ADC_C_IN2_L"),
	SND_SOC_DAPM_INPUT("ADC_C_IN2_R"),
	SND_SOC_DAPM_INPUT("ADC_C_IN3_L"),
	SND_SOC_DAPM_INPUT("ADC_C_IN3_R"),
	SND_SOC_DAPM_INPUT("ADC_C_DIF1_L"),
	SND_SOC_DAPM_INPUT("ADC_C_DIF2_L"),
	SND_SOC_DAPM_INPUT("ADC_C_DIF3_L"),
	SND_SOC_DAPM_INPUT("ADC_C_DIF1_R"),
	SND_SOC_DAPM_INPUT("ADC_C_DIF2_R"),
	SND_SOC_DAPM_INPUT("ADC_C_DIF3_R"),
	SND_SOC_DAPM_INPUT("ADC_C_DMic_L"),
	SND_SOC_DAPM_INPUT("ADC_C_DMic_R"),
};


/* ADC_D Left input selection, Single Ended inputs and Differential inputs */
static const struct snd_kcontrol_new adc_d_left_input_mixer_controls[] = {
	SOC_DAPM_SINGLE("ADC_D IN1_L switch", ADC3101_LMICPGAPIN, 1, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D IN2_L switch", ADC3101_LMICPGAPIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D IN3_L switch", ADC3101_LMICPGAPIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D DIF1_L switch", ADC3101_LMICPGAPIN, 7, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D DIF2_L switch", ADC3101_LMICPGANIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D DIF3_L switch", ADC3101_LMICPGANIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D IN1_R switch", ADC3101_LMICPGANIN, 1, 0x1, 1),
};

/* ADC_D Right input selection, Single Ended inputs and Differential inputs */
static const struct snd_kcontrol_new adc_d_right_input_mixer_controls[] = {
	SOC_DAPM_SINGLE("ADC_D IN1_R switch", ADC3101_RMICPGAPIN, 1, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D IN2_R switch", ADC3101_RMICPGAPIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D IN3_R switch", ADC3101_RMICPGAPIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D DIF1_R switch", ADC3101_RMICPGAPIN, 7, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D DIF2_R switch", ADC3101_RMICPGANIN, 5, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D DIF3_R switch", ADC3101_RMICPGANIN, 3, 0x1, 1),
	SOC_DAPM_SINGLE("ADC_D IN1_L switch", ADC3101_RMICPGANIN, 1, 0x1, 1),
};

/* ADC_D Left Digital Mic input for left ADC */
static const struct snd_kcontrol_new adc_d_left_input_dmic_controls[] = {
	SOC_DAPM_SINGLE("ADC_D Left ADC switch", ADC3101_ADCSETUP, 3, 0x1, 0),
};

/* ADC_D Right Digital Mic input for Right ADC */
static const struct snd_kcontrol_new adc_d_right_input_dmic_controls[] = {
	SOC_DAPM_SINGLE("ADC_D Right ADC switch", ADC3101_ADCSETUP, 2, 0x1, 0),
};

static const struct snd_soc_dapm_widget adc3101d_dapm_widgets[] = {
	/* Left Input Selection */
	SND_SOC_DAPM_MIXER("ADC_D Left Ip Select", SND_SOC_NOPM, 0, 0,
			   &adc_d_left_input_mixer_controls[0],
			   ARRAY_SIZE(adc_d_left_input_mixer_controls)),
	/* Right Input Selection */
	SND_SOC_DAPM_MIXER("ADC_D Right Ip Select", SND_SOC_NOPM, 0, 0,
			   &adc_d_right_input_mixer_controls[0],
			   ARRAY_SIZE(adc_d_right_input_mixer_controls)),
	/*PGA selection */
	SND_SOC_DAPM_PGA("ADC_D Left PGA", ADC3101_LMICPGAVOL, 7, 1, NULL,
			 0),
	SND_SOC_DAPM_PGA("ADC_D Right PGA", ADC3101_RMICPGAVOL, 7, 1, NULL,
			 0),

	/*Digital Microphone Input Control for Left/Right ADC */
	SND_SOC_DAPM_MIXER("ADC_D Left DMic Ip", SND_SOC_NOPM, 0, 0,
			   &adc_d_left_input_dmic_controls[0],
			   ARRAY_SIZE(adc_d_left_input_dmic_controls)),
	SND_SOC_DAPM_MIXER("ADC_D Right DMic Ip", SND_SOC_NOPM, 0, 0,
			   &adc_d_right_input_dmic_controls[0],
			   ARRAY_SIZE(adc_d_right_input_dmic_controls)),

	SND_SOC_DAPM_ADC("ADC_D Left ADC", "Capture",
			 ADC3101_ADCSETUP,
			 7, 0),
	SND_SOC_DAPM_ADC("ADC_D Right ADC", "Capture",
			 ADC3101_ADCSETUP, 6, 0),

	/* Inputs */
	SND_SOC_DAPM_INPUT("ADC_D_IN1_L"),
	SND_SOC_DAPM_INPUT("ADC_D_IN1_R"),
	SND_SOC_DAPM_INPUT("ADC_D_IN2_L"),
	SND_SOC_DAPM_INPUT("ADC_D_IN2_R"),
	SND_SOC_DAPM_INPUT("ADC_D_IN3_L"),
	SND_SOC_DAPM_INPUT("ADC_D_IN3_R"),
	SND_SOC_DAPM_INPUT("ADC_D_DIF1_L"),
	SND_SOC_DAPM_INPUT("ADC_D_DIF2_L"),
	SND_SOC_DAPM_INPUT("ADC_D_DIF3_L"),
	SND_SOC_DAPM_INPUT("ADC_D_DIF1_R"),
	SND_SOC_DAPM_INPUT("ADC_D_DIF2_R"),
	SND_SOC_DAPM_INPUT("ADC_D_DIF3_R"),
	SND_SOC_DAPM_INPUT("ADC_D_DMic_L"),
	SND_SOC_DAPM_INPUT("ADC_D_DMic_R"),
};


static const struct snd_soc_dapm_route adc3101a_dapm_routes[] = {
	/* Left input selection from switches */
	{"ADC_A Left Ip Select", "ADC_A IN1_L switch", "ADC_A_IN1_L"},
	{"ADC_A Left Ip Select", "ADC_A IN2_L switch", "ADC_A_IN2_L"},
	{"ADC_A Left Ip Select", "ADC_A IN3_L switch", "ADC_A_IN3_L"},
	{"ADC_A Left Ip Select", "ADC_A DIF1_L switch", "ADC_A_DIF1_L"},
	{"ADC_A Left Ip Select", "ADC_A DIF2_L switch", "ADC_A_DIF2_L"},
	{"ADC_A Left Ip Select", "ADC_A DIF3_L switch", "ADC_A_DIF3_L"},
	{"ADC_A Left Ip Select", "ADC_A IN1_R switch", "ADC_A_IN1_R"},

	/* Left input selection to left PGA */
	{"ADC_A Left PGA", NULL, "ADC_A Left Ip Select"},

	/* Left PGA to left ADC */
	{"ADC_A Left ADC", NULL, "ADC_A Left PGA"},

	/* Right input selection from switches */
	{"ADC_A Right Ip Select", "ADC_A IN1_R switch", "ADC_A_IN1_R"},
	{"ADC_A Right Ip Select", "ADC_A IN2_R switch", "ADC_A_IN2_R"},
	{"ADC_A Right Ip Select", "ADC_A IN3_R switch", "ADC_A_IN3_R"},
	{"ADC_A Right Ip Select", "ADC_A DIF1_R switch", "ADC_A_DIF1_R"},
	{"ADC_A Right Ip Select", "ADC_A DIF2_R switch", "ADC_A_DIF2_R"},
	{"ADC_A Right Ip Select", "ADC_A DIF3_R switch", "ADC_A_DIF3_R"},
	{"ADC_A Right Ip Select", "ADC_A IN1_L switch", "ADC_A_IN1_L"},

	/* Right input selection to right PGA */
	{"ADC_A Right PGA", NULL, "ADC_A Right Ip Select"},

	/* Right PGA to right ADC */
	{"ADC_A Right ADC", NULL, "ADC_A Right PGA"},

	/* Left DMic Input selection from switch */
	{"ADC_A Left DMic Ip", "ADC_A Left ADC switch", "ADC_A_DMic_L"},

	/* Left DMic to left ADC */
	{"ADC_A Left ADC", NULL, "ADC_A Left DMic Ip"},

	/* Right DMic Input selection from switch */
	{"ADC_A Right DMic Ip", "ADC_A Right ADC switch", "ADC_A_DMic_R"},

	/* Right DMic to right ADC */
	{"ADC_A Right ADC", NULL, "ADC_A Right DMic Ip"},
};

static const struct snd_soc_dapm_route adc3101b_dapm_routes[] = {
	/* Left input selection from switches */
	{"ADC_B Left Ip Select", "ADC_B IN1_L switch", "ADC_A_IN1_L"},
	{"ADC_B Left Ip Select", "ADC_B IN2_L switch", "ADC_A_IN2_L"},
	{"ADC_B Left Ip Select", "ADC_B IN3_L switch", "ADC_A_IN3_L"},
	{"ADC_B Left Ip Select", "ADC_B DIF1_L switch", "ADC_A_DIF1_L"},
	{"ADC_B Left Ip Select", "ADC_B DIF2_L switch", "ADC_A_DIF2_L"},
	{"ADC_B Left Ip Select", "ADC_B DIF3_L switch", "ADC_A_DIF3_L"},
	{"ADC_B Left Ip Select", "ADC_B IN1_R switch", "ADC_A_IN1_R"},

	/* Left input selection to left PGA */
	{"ADC_B Left PGA", NULL, "ADC_B Left Ip Select"},

	/* Left PGA to left ADC */
	{"ADC_B Left ADC", NULL, "ADC_B Left PGA"},

	/* Right input selection from switches */
	{"ADC_B Right Ip Select", "ADC_B IN1_R switch", "ADC_B_IN1_R"},
	{"ADC_B Right Ip Select", "ADC_B IN2_R switch", "ADC_B_IN2_R"},
	{"ADC_B Right Ip Select", "ADC_B IN3_R switch", "ADC_B_IN3_R"},
	{"ADC_B Right Ip Select", "ADC_B DIF1_R switch", "ADC_B_DIF1_R"},
	{"ADC_B Right Ip Select", "ADC_B DIF2_R switch", "ADC_B_DIF2_R"},
	{"ADC_B Right Ip Select", "ADC_B DIF3_R switch", "ADC_B_DIF3_R"},
	{"ADC_B Right Ip Select", "ADC_B IN1_L switch", "ADC_B_IN1_L"},

	/* Right input selection to right PGA */
	{"ADC_B Right PGA", NULL, "ADC_B Right Ip Select"},

	/* Right PGA to right ADC */
	{"ADC_B Right ADC", NULL, "ADC_B Right PGA"},

	/* Left DMic Input selection from switch */
	{"ADC_B Left DMic Ip", "ADC_B Left ADC switch", "ADC_B_DMic_L"},

	/* Left DMic to left ADC */
	{"ADC_B Left ADC", NULL, "ADC_B Left DMic Ip"},

	/* Right DMic Input selection from switch */
	{"ADC_B Right DMic Ip", "ADC_B Right ADC switch", "ADC_B_DMic_R"},

	/* Right DMic to right ADC */
	{"ADC_B Right ADC", NULL, "ADC_B Right DMic Ip"},
};

static const struct snd_soc_dapm_route adc3101c_dapm_routes[] = {
	/* Left input selection from switches */
	{"ADC_C Left Ip Select", "ADC_C IN1_L switch", "ADC_C_IN1_L"},
	{"ADC_C Left Ip Select", "ADC_C IN2_L switch", "ADC_C_IN2_L"},
	{"ADC_C Left Ip Select", "ADC_C IN3_L switch", "ADC_C_IN3_L"},
	{"ADC_C Left Ip Select", "ADC_C DIF1_L switch", "ADC_C_DIF1_L"},
	{"ADC_C Left Ip Select", "ADC_C DIF2_L switch", "ADC_C_DIF2_L"},
	{"ADC_C Left Ip Select", "ADC_C DIF3_L switch", "ADC_C_DIF3_L"},
	{"ADC_C Left Ip Select", "ADC_C IN1_R switch", "ADC_C_IN1_R"},

	/* Left input selection to left PGA */
	{"ADC_C Left PGA", NULL, "ADC_C Left Ip Select"},

	/* Left PGA to left ADC */
	{"ADC_C Left ADC", NULL, "ADC_C Left PGA"},

	/* Right input selection from switches */
	{"ADC_C Right Ip Select", "ADC_C IN1_R switch", "ADC_C_IN1_R"},
	{"ADC_C Right Ip Select", "ADC_C IN2_R switch", "ADC_C_IN2_R"},
	{"ADC_C Right Ip Select", "ADC_C IN3_R switch", "ADC_C_IN3_R"},
	{"ADC_C Right Ip Select", "ADC_C DIF1_R switch", "ADC_C_DIF1_R"},
	{"ADC_C Right Ip Select", "ADC_C DIF2_R switch", "ADC_C_DIF2_R"},
	{"ADC_C Right Ip Select", "ADC_C DIF3_R switch", "ADC_C_DIF3_R"},
	{"ADC_C Right Ip Select", "ADC_C IN1_L switch", "ADC_C_IN1_L"},

	/* Right input selection to right PGA */
	{"ADC_C Right PGA", NULL, "ADC_C Right Ip Select"},

	/* Right PGA to right ADC */
	{"ADC_C Right ADC", NULL, "ADC_C Right PGA"},

	/* Left DMic Input selection from switch */
	{"ADC_C Left DMic Ip", "ADC_C Left ADC switch", "ADC_C_DMic_L"},

	/* Left DMic to left ADC */
	{"ADC_C Left ADC", NULL, "ADC_C Left DMic Ip"},

	/* Right DMic Input selection from switch */
	{"ADC_C Right DMic Ip", "ADC_C Right ADC switch", "ADC_C_DMic_R"},

	/* Right DMic to right ADC */
	{"ADC_C Right ADC", NULL, "ADC_C Right DMic Ip"},
};

static const struct snd_soc_dapm_route adc3101d_dapm_routes[] = {
	/* Left input selection from switches */
	{"ADC_D Left Ip Select", "ADC_D IN1_L switch", "ADC_D_IN1_L"},
	{"ADC_D Left Ip Select", "ADC_D IN2_L switch", "ADC_D_IN2_L"},
	{"ADC_D Left Ip Select", "ADC_D IN3_L switch", "ADC_D_IN3_L"},
	{"ADC_D Left Ip Select", "ADC_D DIF1_L switch", "ADC_D_DIF1_L"},
	{"ADC_D Left Ip Select", "ADC_D DIF2_L switch", "ADC_D_DIF2_L"},
	{"ADC_D Left Ip Select", "ADC_D DIF3_L switch", "ADC_D_DIF3_L"},
	{"ADC_D Left Ip Select", "ADC_D IN1_R switch", "ADC_D_IN1_R"},

	/* Left input selection to left PGA */
	{"ADC_D Left PGA", NULL, "ADC_D Left Ip Select"},

	/* Left PGA to left ADC */
	{"ADC_D Left ADC", NULL, "ADC_D Left PGA"},

	/* Right input selection from switches */
	{"ADC_D Right Ip Select", "ADC_D IN1_R switch", "ADC_D_IN1_R"},
	{"ADC_D Right Ip Select", "ADC_D IN2_R switch", "ADC_D_IN2_R"},
	{"ADC_D Right Ip Select", "ADC_D IN3_R switch", "ADC_D_IN3_R"},
	{"ADC_D Right Ip Select", "ADC_D DIF1_R switch", "ADC_D_DIF1_R"},
	{"ADC_D Right Ip Select", "ADC_D DIF2_R switch", "ADC_D_DIF2_R"},
	{"ADC_D Right Ip Select", "ADC_D DIF3_R switch", "ADC_D_DIF3_R"},
	{"ADC_D Right Ip Select", "ADC_D IN1_L switch", "ADC_D_IN1_L"},

	/* Right input selection to right PGA */
	{"ADC_D Right PGA", NULL, "ADC_D Right Ip Select"},

	/* Right PGA to right ADC */
	{"ADC_D Right ADC", NULL, "ADC_D Right PGA"},

	/* Left DMic Input selection from switch */
	{"ADC_D Left DMic Ip", "ADC_D Left ADC switch", "ADC_D_DMic_L"},

	/* Left DMic to left ADC */
	{"ADC_D Left ADC", NULL, "ADC_D Left DMic Ip"},

	/* Right DMic Input selection from switch */
	{"ADC_D Right DMic Ip", "ADC_D Right ADC switch", "ADC_D_DMic_R"},

	/* Right DMic to right ADC */
	{"ADC_D Right ADC", NULL, "ADC_D Right DMic Ip"},
};


static const struct regmap_range_cfg adc3101_regmap_pages[] = {
	{
		.range_min = 0,
		.range_max = ADC3101_RMICPGAVOL,
		.selector_reg = ADC3101_PSEL,
		.selector_mask = 0xff,
		.selector_shift = 0,
		.window_start = 0,
		.window_len = 128,
	},
};

static const struct regmap_config adc3101_i2c_regmap = {
	.reg_bits = 8,
	.val_bits = 8,
	.ranges = adc3101_regmap_pages,
	.num_ranges = ARRAY_SIZE(adc3101_regmap_pages),
	.max_register = ADC3101_RMICPGAVOL,
};

static int adc3101_tdm_get_divs(struct snd_soc_codec *codec, int rate)
{
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);
	int slot_num, slot_width, i, j;
	int tdm_rate[] = {16000, 32000, 44100, 48000};

	slot_num = adc3101->tdm_slot_num;
	slot_width = adc3101->tdm_slot_width;

	for (i = 0, j = 0;
		i < ARRAY_SIZE(tdm_rate) && j < ARRAY_SIZE(adc3101_tdm_divs);) {
		if (tdm_rate[i] != rate) {
			i++;
		} else {
			if ((adc3101_tdm_divs[j].tdm_slot_num != slot_num) ||
			(adc3101_tdm_divs[j].tdm_slot_width != slot_width)) {
				j++;
			} else
				return j;
		}
	}

	return -EINVAL;
}

static int adc3101_dai_set_tdm_slot(struct snd_soc_dai *dai,
		unsigned int tx_mask, unsigned int rx_mask,
		int slots, int slot_width)
{
	struct snd_soc_codec *codec = dai->codec;
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);

	pr_info("%s tx_mask=%x rx_mask=%x slots=%d slot_width=%d\n",
		__func__, tx_mask, rx_mask, slots, slot_width);

	adc3101->tdm_slot_num = slots;
	adc3101->tdm_slot_width = slot_width;

	return 0;
}

static int adc3101_set_dai_sysclk(struct snd_soc_dai *codec_dai,
				  int clk_id, unsigned int freq, int dir)
{
	struct snd_soc_codec *codec = codec_dai->codec;
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);

	pr_info("%s freq:%d\n", __func__, freq);
	switch (freq) {
	case ADC3101_FREQ_12000000:
	case ADC3101_FREQ_24000000:
	case ADC3101_FREQ_25000000:
	case ADC3101_FREQ_11289600:
	case ADC3101_FREQ_12288000:
	case ADC3101_FREQ_2048000:
	case ADC3101_FREQ_4096000:
	case ADC3101_FREQ_8192000:
		adc3101->sysclk = freq;

		return 0;
	}

	pr_err("adc3101: invalid frequency to set DAI system clock\n");
	return -1;
}

static int adc3101_set_dai_fmt(struct snd_soc_dai *codec_dai, unsigned int fmt)
{
	struct snd_soc_codec *codec = codec_dai->codec;
	struct adc3101_priv *adc3101 = NULL;
	u8 iface_reg_1, iface_reg_2;

	adc3101 = snd_soc_codec_get_drvdata(codec);
	if (adc3101 == NULL)
		return -EINVAL;

	pr_info("[%s]:slot_number=%d, fmt %x\n",
		__func__, adc3101->slot_number, fmt);

	iface_reg_1 = snd_soc_read(codec, ADC3101_IFACE1);
	iface_reg_1 = iface_reg_1 & ~(3 << 6 | 3 << 2);
	iface_reg_2 = snd_soc_read(codec, ADC3101_IFACE3);
	iface_reg_2 = iface_reg_2 & ~(1 << 3);

	/* set master/slave audio interface */
	switch (fmt & SND_SOC_DAIFMT_MASTER_MASK) {
	case SND_SOC_DAIFMT_CBM_CFM:
		iface_reg_1 |= ADC3101_BCLKMASTER | ADC3101_WCLKMASTER;
		pr_info("%s DAIFMT_CBM_CFM\n", __func__);
		break;
	case SND_SOC_DAIFMT_CBS_CFS:
		break;
	default:
		pr_err("adc3101: invalid DAI master/slave interface\n");
		return -EINVAL;
	}
	/* set lrclk/bclk invertion */
	switch (fmt & SND_SOC_DAIFMT_INV_MASK) {
	case SND_SOC_DAIFMT_IB_IF:
	case SND_SOC_DAIFMT_IB_NF:
		iface_reg_2 |= (1 << 3); /* invert bit clock */
		break;
	case SND_SOC_DAIFMT_NB_IF:
	case SND_SOC_DAIFMT_NB_NF:
		break;
	default:
		break;
	}

	adc3101->dsp_a_val = 0;
	switch (fmt & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAIFMT_I2S:
		break;
	case SND_SOC_DAIFMT_DSP_A:
		adc3101->dsp_a_val = 1;
	case SND_SOC_DAIFMT_DSP_B:
		iface_reg_1 |= (ADC3101_DSP_MODE << ADC3101_PLLJ_SHIFT);
		break;
	case SND_SOC_DAIFMT_RIGHT_J:
		iface_reg_1 |=
			(ADC3101_RIGHT_JUSTIFIED_MODE << ADC3101_PLLJ_SHIFT);
		break;
	case SND_SOC_DAIFMT_LEFT_J:
		iface_reg_1 |=
			(ADC3101_LEFT_JUSTIFIED_MODE << ADC3101_PLLJ_SHIFT);
		break;
	default:
		pr_err("adc3101: invalid DAI interface format\n");
		return -EINVAL;
	}

	/* set output to high-impedance state */
	iface_reg_1 |= (ADC3101_DOUT3STAT_EN << ADC3101_DOUT3STAT_SHIFT);
	snd_soc_write(codec, ADC3101_IFACE1, iface_reg_1);
	snd_soc_write(codec, ADC3101_IFACE3, iface_reg_2);

	return 0;
}

static int __maybe_unused adc3101_hw_high_pass_filter(
	struct snd_soc_codec *codec)
{
	/*page 4*/
	char datas[4][31] = {
		/* data 1*/
		{
			0x0E,
			0x7F, 0xBE, 0x80, 0x42,
			0x7F, 0xBE, 0x7F, 0xBE,
			0x80, 0x84, 0x7F, 0xFF,
			0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00,
			0x7F, 0xFF, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00,
			0x00, 0x00
		},
		/* data 2 */
		{
			0x2c,
			0x7F, 0xFF, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x7F, 0xFF,
			0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00,
		},
		/* data 3 */
		{
			0x4E,
			0x7F, 0xBE, 0x80,
			0x42, 0x7F, 0xBE, 0x7F,
			0xBE, 0x80, 0x84, 0x7F,
			0xFF, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00,
			0x00, 0x7F, 0xFF, 0x00,
			0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00
		},
		/* data 4 */
		{
			0x6C,
			0x7F, 0xFF, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x7F, 0xFF,
			0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00,
		}
	};
	int i = 0, j = 0, c = 0;
	int ret = 0;
	int nums[] = {31, 21, 31, 21};
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);

	pr_info("%s ...\n", __func__);

	snd_soc_write(codec, 0x3D, 2);
	snd_soc_write(codec, 0x51, 0);
	/* page 4 */
	snd_soc_write(codec, ADC3101_PSEL, 0x4);

	for (i = 0; i < adc3101->codec_cnt; i++) {
		for (c = 0; c < 4; c++) {
			for (j = 0; j < nums[c]; j++) {
				ret = i2c_smbus_write_byte(
						adc3101->client[i],
						datas[c][j]);
				if (ret < 0)
					pr_err("%x write error\n",
						adc3101->client[i]->addr);
			}
		}
	}

	snd_soc_write(codec, 0x51, 0xC0);
	snd_soc_write(codec, 0x52, 0x00);
	pr_info("%s done\n", __func__);

	return 0;
}

static int adc3101_dai_apply_tdm_slot(struct snd_soc_codec *codec)
{
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);

	/*for ADC A/B/C/D: left channel, right channel. 1 to 8*/
	u8 mic_channelmap[] = {
		0x07, 0x08, 0x05, 0x04,
		0x01, 0x02, 0x03, 0x06
	};
	u8 left  = mic_channelmap[2*adc3101->slot_number];
	u8 right = mic_channelmap[2*adc3101->slot_number + 1];

	if (left > right) {
		snd_soc_write(codec, ADC3101_TDMCTL, 0x13);
		snd_soc_write(codec, ADC3101_DATASLOTOFFSETCTL,
		  (right - 1) * adc3101->tdm_slot_width + adc3101->dsp_a_val);
		snd_soc_write(codec, ADC3101_DATASLOTOFFSETCTL2,
		  (left - right - 1) * adc3101->tdm_slot_width);
	} else {
		snd_soc_write(codec, ADC3101_TDMCTL, 0x03);
		snd_soc_write(codec, ADC3101_DATASLOTOFFSETCTL,
		  (left - 1) * adc3101->tdm_slot_width + adc3101->dsp_a_val);
		snd_soc_write(codec, ADC3101_DATASLOTOFFSETCTL2,
		  (right - left - 1) * adc3101->tdm_slot_width);
	}

	return 0;
}


static int adc3101_general_write(unsigned int reg,
		unsigned int value)
{
	int ret = 0;
	u8 data[2];
	u16 page;
	unsigned int reg_no;

	page = reg / 128;
	reg_no = reg & 0x7f;

	pr_debug("adc3101_general_write: Write page %d reg %#x val %#x\n",
		page, reg_no, value);

	data[0] = 0x0;
	data[1] = page;
	if (i2c_master_send(adc3101_i2c_global, data, 2) != 2) {
		pr_info("adc3101_change_page %d: I2C Wrte Error\n", page);
		return -1;
	}

	data[0] = reg_no;
	data[1] = value;
	if (i2c_master_send(adc3101_i2c_global, data, 2) != 2) {
		pr_info("adc3101_general_write: Error in i2c write in i2c dev: %p\n",
		adc3101_i2c_global);
		ret = -EIO;
	}

	return ret;
}

/* Sequence to  sync devices recommended by TI
 * Configure all the ADC3101 devices using their assigned slave address,
 *   but do not power-up NADC clock divider (setting available in Page 0,
 *   Register 18)
 * Enable I2C general call address (setting available in Page 0, Register 34)
 *   of each ADC3101 one-by-one using their assigned slave address
 * Using I2C slave address 0x00, simultaneously power-up NADC clock divider
 *   (setting available in Page 0, Register 18) for all the ADC3101s
 * Using I2C slave address 0x00, simultaneously disable I2C general call
 *   address (setting available in Page 0, Register 34) for all the ADC3101s
 */
static void  adc3101_enable_output(struct work_struct *work)
{
	int i;

	pr_info("%s:\n", __func__);

	/* enable bclk */
	tdmin_c_clk_pad_connt();

	for (i = 0; i < NUM_ADC3101; i++)
		snd_soc_update_bits(adc3101_codec_global[i],
			ADC3101_I2SSYNC, 1 << 5, 1 << 5);

	//snd_soc_write(adc3101_codec_global[4], ADC3101_NADC, 0x81);
	adc3101_general_write(ADC3101_NADC, (0x80 | NADC_DIV_BCLK_SLOT16_B24));

	adc3101_general_write(ADC3101_I2SSYNC, 0x00);

	mdelay(100);

	for (i = 0; i < NUM_ADC3101; i++)
		adc3101_dai_apply_tdm_slot(adc3101_codec_global[i]);


	for (i = 0; i < NUM_ADC3101; i++)
		snd_soc_update_bits(adc3101_codec_global[i],
			ADC3101_I2SSYNC, 1 << 5, 1 << 5);

	adc3101_general_write(ADC3101_DOUTCTL, 0x12);

	adc3101_general_write(ADC3101_I2SSYNC, 0x00);
}

static int adc3101_hw_params(struct snd_pcm_substream *substream,
			     struct snd_pcm_hw_params *params,
			     struct snd_soc_dai *dai)
{
	struct snd_soc_codec *codec = dai->codec;
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);
	u8 data, i;

	pr_info("%s ...\n", __func__);

	/* 1. set clk divs for tdm */
	/* DOUT disable: bus keeper disabled */
	snd_soc_write(codec, ADC3101_DOUTCTL, 0x10);
	snd_soc_write(codec, ADC3101_TDMCTL, 0x0C);

	i = adc3101_tdm_get_divs(codec, params_rate(params));
	if (i < 0) {
		pr_err("adc3101: tdm fmt not supported\n");
		return i;
	} else
		pr_info("adc3101 select array[%d]\n", i);

	/* Use BCLK as CODEC_CLKIN */
	snd_soc_write(codec, ADC3101_CLKMUX, adc3101_tdm_divs[i].codec_clk_src);

	/* We will fix P & K=J.D value to 1 for tdm mode */
	snd_soc_write(codec, ADC3101_PLLPR, adc3101_tdm_divs[i].r_val);
	snd_soc_write(codec, ADC3101_PLLJ, 0x4);
	snd_soc_write(codec, ADC3101_PLLDMSB, 0);
	snd_soc_write(codec, ADC3101_PLLDLSB, 0);

	/* NADC divider value */
	/* Keep nadc off until triggered starting */
	data = 0x0;
	snd_soc_write(codec, ADC3101_NADC, data | adc3101_tdm_divs[i].nadc);

	/* MADC divider value */
	data = 0x80;
	snd_soc_write(codec, ADC3101_MADC, data | adc3101_tdm_divs[i].madc);

	/* AOSR value */
	snd_soc_write(codec, ADC3101_AOSR, adc3101_tdm_divs[i].aosr);

	/* 2. set PCM format */
	data = snd_soc_read(codec, ADC3101_IFACE1);
	data = data & ~(3 << 4);
	switch (params_format(params)) {
	case SNDRV_PCM_FORMAT_S16_LE:
		break;
	case SNDRV_PCM_FORMAT_S20_3LE:
		data |= (ADC3101_WORD_LEN_20BITS << ADC3101_DOSRMSB_SHIFT);
		break;
	case SNDRV_PCM_FORMAT_S24_3LE:
	case SNDRV_PCM_FORMAT_S24_LE:
		data |= (ADC3101_WORD_LEN_24BITS << ADC3101_DOSRMSB_SHIFT);
		break;
	case SNDRV_PCM_FORMAT_S32_LE:
		data |= (ADC3101_WORD_LEN_32BITS << ADC3101_DOSRMSB_SHIFT);
		break;
	}
	snd_soc_write(codec, ADC3101_IFACE1, data);

	/* 3. Set pga gain & Power-up adc */
	snd_soc_write(codec, ADC3101_LMICPGAVOL, lr_gain);
	snd_soc_write(codec, ADC3101_RMICPGAVOL, lr_gain);
	snd_soc_write(codec, ADC3101_ADCSETUP, 0xc2);
	snd_soc_write(codec, ADC3101_ADCFGA, 0);

	pr_info("%s nadc:%02x madc:%02x aosr:%02x\n",
			__func__,
			snd_soc_read(codec, ADC3101_NADC),
			snd_soc_read(codec, ADC3101_MADC),
			snd_soc_read(codec, ADC3101_AOSR));
	pr_info("%s tdoutctl:%02x iface1:%02x adcsetup:%02x\n",
			__func__,
			snd_soc_read(codec, ADC3101_DOUTCTL),
			snd_soc_read(codec, ADC3101_IFACE1),
			snd_soc_read(codec, ADC3101_ADCSETUP));

	/* Init adc-enable work only for ADC at slot 3,
	 * where all four ADCs will be turned on
	 */
	if (adc3101->slot_number == 3) {
		adc3101->codec = codec;
		adc3101->enable_wq = alloc_workqueue("adc3101_enable_wq",
					WQ_MEM_RECLAIM, 0);
		if (adc3101->enable_wq == NULL) {
			pr_err("%s:Couldn't alloc_workqueue\n", __func__);
			return -ENOMEM;
		}

		INIT_WORK(&(adc3101->nadc_enable_work), adc3101_enable_output);
	}

	return 0;
}

static int adc3101_mute(struct snd_soc_dai *dai, int mute)
{
	struct snd_soc_codec *codec = dai->codec;
	u8 dac_reg;

	dac_reg = snd_soc_read(codec, ADC3101_DACMUTE) & ~ADC3101_MUTEON;
	if (mute)
		snd_soc_write(codec, ADC3101_DACMUTE, dac_reg | ADC3101_MUTEON);
	else
		snd_soc_write(codec, ADC3101_DACMUTE, dac_reg);

	return 0;
}

static int adc3101_set_bias_level(struct snd_soc_codec *codec,
				  enum snd_soc_bias_level level)
{
	pr_debug("%s ..\n", __func__);
	switch (level) {
	case SND_SOC_BIAS_ON:
		break;
	case SND_SOC_BIAS_PREPARE:
		break;
	case SND_SOC_BIAS_STANDBY:
		break;
	case SND_SOC_BIAS_OFF:
		break;
	}
	codec->component.dapm.bias_level = level;
	snd_soc_codec_init_bias_level(codec, level);

	return 0;
}

static int adc3101_trigger(struct snd_pcm_substream *substream, int cmd,
			struct snd_soc_dai *dai)
{
	struct snd_soc_codec *codec = dai->codec;
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);

	dev_info(codec->dev, "%s: command=%d\n", __func__, cmd);
	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
	case SNDRV_PCM_TRIGGER_RESUME:
		if (adc3101->slot_number == 3)
			queue_work(adc3101->enable_wq,
				&(adc3101->nadc_enable_work));
		break;

	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_SUSPEND:
		/* Need this to not fall to default */
		break;

	default:
		dev_err(codec->dev, "%s: Invalid command = %d\n",
			__func__, cmd);
		return -EINVAL;
	}

	return 0;
}

static int adc3101_hw_free(struct snd_pcm_substream *substream,
			struct snd_soc_dai *dai)
{
	struct snd_soc_codec *codec = dai->codec;
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);

	dev_info(codec->dev, "%s: wq=%p\n", __func__, adc3101->enable_wq);
	/* Turn off Bclk/Fclk */
	if (adc3101->slot_number == 0) {
		tdmin_c_clk_pad_disconnt();
	}

	if (adc3101->enable_wq && adc3101->slot_number == 3) {
		destroy_workqueue(adc3101->enable_wq);
		adc3101->enable_wq = NULL;
	}
	return 0;
}

#define ADC3101_RATES	SNDRV_PCM_RATE_8000_96000
#define ADC3101_FORMATS	(SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_3LE \
			 | SNDRV_PCM_FMTBIT_S24_LE | SNDRV_PCM_FMTBIT_S32_LE)

static const struct snd_soc_dai_ops adc3101_ops = {
	.hw_params = adc3101_hw_params,
	.hw_free	= adc3101_hw_free,
	.digital_mute = adc3101_mute,
	.set_fmt = adc3101_set_dai_fmt,
	.set_sysclk = adc3101_set_dai_sysclk,
	.set_tdm_slot = adc3101_dai_set_tdm_slot,
	.trigger	= adc3101_trigger,
};

static struct snd_soc_dai_driver adc3101_dai[] = {
	{
		.name = "tlv320adc3101-hifi",
		.capture = {
			.stream_name = "Capture",
			.channels_min = 1,
			.channels_max = 16,
			.rates = ADC3101_RATES,
			.formats = ADC3101_FORMATS,},
		.ops = &adc3101_ops,
		.symmetric_rates = 1,
	},
	{
		.name = "tlv320adc3101-hifi@19",
		.capture = {
			.stream_name = "Capture",
			.channels_min = 1,
			.channels_max = 16,
			.rates = ADC3101_RATES,
			.formats = ADC3101_FORMATS,},
		.ops = &adc3101_ops,
		.symmetric_rates = 1,
	},
	{
		.name = "tlv320adc3101-hifi@1a",
		.capture = {
			.stream_name = "Capture",
			.channels_min = 1,
			.channels_max = 16,
			.rates = ADC3101_RATES,
			.formats = ADC3101_FORMATS,},
		.ops = &adc3101_ops,
		.symmetric_rates = 1,
	},
	{
		.name = "tlv320adc3101-hifi@1b",
		.capture = {
			.stream_name = "Capture",
			.channels_min = 1,
			.channels_max = 16,
			.rates = ADC3101_RATES,
			.formats = ADC3101_FORMATS,},
		.ops = &adc3101_ops,
		.symmetric_rates = 1,
	},
};

static int adc3101_suspend(struct snd_soc_codec *codec)
{
	adc3101_set_bias_level(codec, SND_SOC_BIAS_OFF);

	return 0;
}

static int adc3101_resume(struct snd_soc_codec *codec)
{
	adc3101_set_bias_level(codec, SND_SOC_BIAS_STANDBY);

	return 0;
}

/* # Software Reset */
static void adc3101_sw_reset(struct snd_soc_codec *codec)
{
	int ret = snd_soc_write(codec, ADC3101_RESET, 0x1);

	if (ret)
		pr_err("adc3101 i2c write failed, pls check your i2c!");

	snd_soc_cache_init(codec); /* Need to set cache to initial value */
	msleep(20);
}

static int tlv320adc3101_init(struct snd_soc_codec *codec)
{
	struct adc3101_priv *adc3101 = snd_soc_codec_get_drvdata(codec);

	adc3101_sw_reset(codec);

	/* set mic connect path */
	if (adc3101->differential_pair == 1) {
		pr_info("%s differential pair\n", __func__);
		snd_soc_write(codec, ADC3101_LMICPGANIN, 0x3f);
		snd_soc_write(codec, ADC3101_RMICPGANIN, 0x3f);
		snd_soc_write(codec, ADC3101_LMICPGAPIN, 0x3F);
		snd_soc_write(codec, ADC3101_RMICPGAPIN, 0x3F);
	} else {
		pr_info("%s single end\n", __func__);
		snd_soc_write(codec, ADC3101_LMICPGANIN, 0x3F);
		snd_soc_write(codec, ADC3101_RMICPGANIN, 0x3F);
		snd_soc_write(codec, ADC3101_LMICPGAPIN, 0xCF);
		snd_soc_write(codec, ADC3101_RMICPGAPIN, 0xCF);
	}

	/* Program DSP:Set the signal processing block (PRB) modes */
	snd_soc_write(codec, ADC3101_ADCSPB, 0x2);

	return 0;
}

static int adc3101_codec_probe(struct snd_soc_codec *codec)
{
	struct adc3101_priv *adc3101;

	pr_info("%s ...\n", __func__);

	adc3101 = snd_soc_codec_get_drvdata(codec);
	codec->control_data = adc3101->client[0];

	tlv320adc3101_init(codec);

	adc3101_codec_global[adc3101->slot_number] = codec;

	pr_info("%s done...\n", __func__);

	return 0;
}

static int adc3101_remove(struct snd_soc_codec *codec)
{
	adc3101_set_bias_level(codec, SND_SOC_BIAS_OFF);

	return 0;
}

static struct snd_soc_codec_driver soc_codec_dev_adc3101a = {
	.probe = adc3101_codec_probe,
	.remove = adc3101_remove,
	.suspend = adc3101_suspend,
	.resume = adc3101_resume,
	.set_bias_level = adc3101_set_bias_level,

	.component_driver = {
		.controls = adc3101a_snd_controls,
		.num_controls = ARRAY_SIZE(adc3101a_snd_controls),
		.dapm_widgets = adc3101a_dapm_widgets,
		.num_dapm_widgets = ARRAY_SIZE(adc3101a_dapm_widgets),
		.dapm_routes = adc3101a_dapm_routes,
		.num_dapm_routes = ARRAY_SIZE(adc3101a_dapm_routes),
	}
};

static struct snd_soc_codec_driver soc_codec_dev_adc3101b = {
	.probe = adc3101_codec_probe,
	.remove = adc3101_remove,
	.suspend = adc3101_suspend,
	.resume = adc3101_resume,
	.set_bias_level = adc3101_set_bias_level,

	.component_driver = {
		.controls = adc3101b_snd_controls,
		.num_controls = ARRAY_SIZE(adc3101b_snd_controls),
		.dapm_widgets = adc3101b_dapm_widgets,
		.num_dapm_widgets = ARRAY_SIZE(adc3101b_dapm_widgets),
		.dapm_routes = adc3101b_dapm_routes,
		.num_dapm_routes = ARRAY_SIZE(adc3101b_dapm_routes),
	}
};

static struct snd_soc_codec_driver soc_codec_dev_adc3101c = {
	.probe = adc3101_codec_probe,
	.remove = adc3101_remove,
	.suspend = adc3101_suspend,
	.resume = adc3101_resume,
	.set_bias_level = adc3101_set_bias_level,

	.component_driver = {
		.controls = adc3101c_snd_controls,
		.num_controls = ARRAY_SIZE(adc3101c_snd_controls),
		.dapm_widgets = adc3101c_dapm_widgets,
		.num_dapm_widgets = ARRAY_SIZE(adc3101c_dapm_widgets),
		.dapm_routes = adc3101c_dapm_routes,
		.num_dapm_routes = ARRAY_SIZE(adc3101c_dapm_routes),
	}
};

static struct snd_soc_codec_driver soc_codec_dev_adc3101d = {
	.probe = adc3101_codec_probe,
	.remove = adc3101_remove,
	.suspend = adc3101_suspend,
	.resume = adc3101_resume,
	.set_bias_level = adc3101_set_bias_level,

	.component_driver = {
		.controls = adc3101d_snd_controls,
		.num_controls = ARRAY_SIZE(adc3101d_snd_controls),
		.dapm_widgets = adc3101d_dapm_widgets,
		.num_dapm_widgets = ARRAY_SIZE(adc3101d_dapm_widgets),
		.dapm_routes = adc3101d_dapm_routes,
		.num_dapm_routes = ARRAY_SIZE(adc3101d_dapm_routes),
	}
};

static int adc3101_i2c_probe(struct i2c_client *i2c,
			     const struct i2c_device_id *id)
{
	struct adc3101_priv *adc3101 = NULL;
	int ret = 0;

	pr_info("tlv320 %s ...\n", __func__);

	adc3101 = devm_kzalloc(&i2c->dev, sizeof(struct adc3101_priv),
			GFP_KERNEL);
	if (adc3101 == NULL)
		return -ENOMEM;
	adc3101->codec_cnt = 0;

	adc3101->regmap = devm_regmap_init_i2c(i2c, &adc3101_i2c_regmap);
	if (IS_ERR(adc3101->regmap)) {
		pr_err("%s failed devm_regmap_init_i2c\n", __func__);
		return PTR_ERR(adc3101->regmap);
	}
	i2c_set_clientdata(i2c, adc3101);

	adc3101->power_cfg = 0;
	adc3101->swapdacs = false;
	adc3101->micpga_routing = 0;
	adc3101->rstn_gpio = -1;

	ret = of_get_named_gpio(i2c->dev.of_node, "gpio-reset", 0);
	if (ret > 0)
		adc3101->rstn_gpio = ret;

	if (adc3101->rstn_gpio > 0) {
		ret = devm_gpio_request_one(&i2c->dev,
					    adc3101->rstn_gpio,
					    GPIOF_OUT_INIT_HIGH,
					    "adc3101-reset-pin");
		if (ret < 0) {
			dev_err(&i2c->dev, "not able to acquire gpio\n");
			return ret;
		}

		/* hardware reset for the adc */
		gpio_set_value_cansleep(adc3101->rstn_gpio, 0);
		mdelay(1);
		gpio_set_value_cansleep(adc3101->rstn_gpio, 1);
		mdelay(20);
		pr_info("tlv3101 hw reset!\n");
	}

	ret = of_property_read_u32(i2c->dev.of_node, "differential_pair",
		&adc3101->differential_pair);
	if (ret) {
		pr_err("failed to get differential_pair, set it default\n");
		adc3101->differential_pair = 0;
		ret = 0;
	}

	ret = of_property_read_u32(i2c->dev.of_node, "slot_number",
		&adc3101->slot_number);
	if (ret) {
		pr_err("failed to get slot_number, set it default\n");
		adc3101->slot_number = 0;
		ret = 0;
	}

	if (adc3101->slot_number == 0)
		mutex_init(&adc3101->codecMutex);

	switch (i2c->addr) {
	case 0x18:
		ret = snd_soc_register_codec(&i2c->dev,
			&soc_codec_dev_adc3101a, adc3101_dai, 1);
		break;
	case 0x19:
		ret = snd_soc_register_codec(&i2c->dev,
			&soc_codec_dev_adc3101b, adc3101_dai, 1);
		break;
	case 0x1A:
		ret = snd_soc_register_codec(&i2c->dev,
			&soc_codec_dev_adc3101c, adc3101_dai, 1);
		break;
	case 0x1B:
		ret = snd_soc_register_codec(&i2c->dev,
			&soc_codec_dev_adc3101d, adc3101_dai, 1);
		break;
	case 0x00:
		adc3101_i2c_global = i2c;
		break;
	default:
		pr_err("i2c addr is error!\n");
		return -ENOMEM;
	}

	pr_info("%s %x done\n", __func__, i2c->addr);

	return ret;
}

static int adc3101_i2c_remove(struct i2c_client *client)
{
	snd_soc_unregister_codec(&client->dev);

	return 0;
}

static const struct of_device_id tlv320adc3101_of_match[] = {
	{.compatible = "ti,tlv320adc3101"},
	{},
};
MODULE_DEVICE_TABLE(of, tlv320aic31xx_of_match);

static const struct i2c_device_id adc3101_i2c_id[] = {
	{ "tlv320adc3101", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, adc3101_i2c_id);

static struct i2c_driver adc3101_i2c_driver = {
	.driver = {
		.name = "tlv320adc3101",
		.owner = THIS_MODULE,
		.of_match_table = of_match_ptr(tlv320adc3101_of_match),
	},
	.probe =    adc3101_i2c_probe,
	.remove =   adc3101_i2c_remove,
	.id_table = adc3101_i2c_id,
};

module_i2c_driver(adc3101_i2c_driver);

MODULE_DESCRIPTION("ASoC tlv320adc3101 codec driver");
MODULE_AUTHOR("alex.deng <alex.deng@amlogic.com>");
MODULE_LICENSE("GPL");
