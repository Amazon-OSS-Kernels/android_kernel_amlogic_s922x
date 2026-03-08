
/*
 * arch/arm/cpu/armv8/txl/usb.c
 *
 * Copyright (C) 2015 Amlogic, Inc. All rights reserved.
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
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/

#include <asm/arch/usb-v2.h>
#include <asm/arch/romboot.h>
#include <asm/cpu_id.h>

static struct amlogic_usb_config * g_usb_cfg[BOARD_USB_MODE_MAX][USB_PHY_PORT_MAX];
static int Rev_flag = 0;

/*Rev_flag == 1, g12b and revB, tl1 */
static void board_usb_check_g12b_revb (void)
{
	cpu_id_t cpu_id = get_cpu_id();

	if (cpu_id.family_id == MESON_CPU_MAJOR_ID_G12B) {
		if (cpu_id.chip_rev == 0xb)
			Rev_flag = 1;
		else
			Rev_flag = 0;
	} else {
		Rev_flag = 0;
	}
	return;
}
static int board_usb_get_revb_type (void)
{
	return Rev_flag;
}


void set_usb_phy_config_device(struct amlogic_usb_config * cfg){
	const int time_dly = 500;
	struct u2p_aml_regs  * u2p_aml_regs = (struct u2p_aml_regs * )((ulong)cfg->usb_phy2_base_addr+PHY_REGISTER_SIZE);
	u2p_r0_t u2p_r0;

	u2p_r0.d32 = u2p_aml_regs->u2p_r0;
	u2p_r0.b.IDPULLUP0 = 1;
	u2p_r0.b.DRVVBUS0 = 1;

	u2p_aml_regs->u2p_r0 = u2p_r0.d32;

	udelay(time_dly);
	return;
}

const char * idpin_name[]={
	"Host mode",
	"Device mode",
};
static void usb_bc_detect(struct amlogic_usb_config * usb_cfg)
{
	struct u2p_aml_regs *u2p_aml_reg;
	struct usb_aml_regs *usb_aml_reg;
	u2p_r1_t reg1;
	usb_r5_t r5;
	int devicemode;
	int bc_mode = BC_MODE_UNKNOWN;
	u2p_aml_reg = (struct u2p_aml_regs *)((ulong)usb_cfg->usb_phy2_base_addr+PHY_REGISTER_SIZE);
	reg1.d32 = u2p_aml_reg->u2p_r1;
	//printf("OTGSESSVLD0 =%d\n,L(%u)", reg1.b.OTGSESSVLD0, __LINE__);
	if ( reg1.b.OTGSESSVLD0 ) {
	    bc_mode = 1;
	}
	usb_aml_reg = (struct usb_aml_regs *)((ulong)usb_cfg->usb_phy3_base_addr);
	/*detect ID pin*/

	r5.d32 = usb_aml_reg->usb_r5;

	r5.b.iddig_en0 = 1;
	r5.b.iddig_en1 = 1;
	r5.b.iddig_th = 255;

	usb_aml_reg->usb_r5 = r5.d32;
	mdelay(300);
	r5.d32 = usb_aml_reg->usb_r5;
	devicemode = r5.b.iddig_curr;

	if ((devicemode == 1) && (bc_mode == BC_MODE_UNKNOWN))
	    devicemode = 0;

	//printf("r5=0x%04x, tmpcnt=%d\n", r5.d32, tmpcnt);
	printf("detect ID pin : %s  , r5.b.iddig_curr=%dn",idpin_name[devicemode],
	    r5.b.iddig_curr);
	bc_mode |= (devicemode<<7);
	usb_cfg->battery_charging_det_cb(bc_mode);
}

struct amlogic_usb_config * board_usb_start(int mode,int index)
{
	printf("USB3.0 XHCI init start\n");
	board_usb_check_g12b_revb();

	if (mode < 0 || mode >= BOARD_USB_MODE_MAX||!g_usb_cfg[mode][index])
		return 0;

	writel((1 << 2), P_RESET1_REGISTER);

	if (mode == BOARD_USB_MODE_CHARGER) {
		if (g_usb_cfg[mode][index]->set_vbus_power) {
			g_usb_cfg[mode][index]->set_vbus_power(0);
			mdelay(10);
		}
		if (g_usb_cfg[mode][index]->battery_charging_det_cb) {
		    set_usb_phy_config_device(g_usb_cfg[mode][index]);
			usb_bc_detect(g_usb_cfg[mode][index]);
		} else {
			printf("There is no charge usb port seting,Please check HW and SW!\n");
		}
	} else if (mode == BOARD_USB_MODE_HOST ){
		if (g_usb_cfg[mode][index]->set_vbus_power)
			g_usb_cfg[mode][index]->set_vbus_power(1);
	}

	return g_usb_cfg[mode][index];
}

int board_usb_stop(int mode,int index)
{
	printf("board_usb_stop cfg: %d\n",mode);

	return 0;
}

int usb_index = 0;
void board_usb_init(struct amlogic_usb_config * usb_cfg,int mode)
{
	if (mode < 0 || mode >= BOARD_USB_MODE_MAX || !usb_cfg)
		return ;

	if (mode == BOARD_USB_MODE_HOST) {
		if (usb_index >= USB_PHY_PORT_MAX)
			return;
		g_usb_cfg[mode][usb_index] = usb_cfg;
		usb_index++;
	} else
		g_usb_cfg[mode][0] = usb_cfg;
	printf("register usb cfg[%d][%d] = %p\n",mode,(mode==BOARD_USB_MODE_HOST)?usb_index:0,usb_cfg);
}

int get_usb_count(void)
{
    return  usb_index;
}

void set_usb_pll(uint32_t volatile *phy2_pll_base)
{
    (*(volatile uint32_t *)((unsigned long)phy2_pll_base + 0x40))
        = (USB_PHY2_PLL_PARAMETER_1 | USB_PHY2_RESET | USB_PHY2_ENABLE);
    (*(volatile uint32_t *)((unsigned long)phy2_pll_base + 0x44)) =
        USB_PHY2_PLL_PARAMETER_2;
    (*(volatile uint32_t *)((unsigned long)phy2_pll_base + 0x48)) =
        USB_PHY2_PLL_PARAMETER_3;
    udelay(100);
    (*(volatile uint32_t *)(unsigned long)((unsigned long)phy2_pll_base + 0x40))
        = (((USB_PHY2_PLL_PARAMETER_1) | (USB_PHY2_ENABLE))
        & (~(USB_PHY2_RESET)));
}

void board_usb_pll_disable(struct amlogic_usb_config *cfg)
{
    int i = 0;

    *(volatile uint32_t *)P_RESET1_LEVEL |= (3 << 16);
    for (i = 0; i < cfg->u2_port_num; i++) {
        (*(volatile uint32_t *)(unsigned long)
            (cfg->usb_phy2_pll_base_addr[i] + 0x40))
            = ((USB_PHY2_PLL_PARAMETER_1 | USB_PHY2_RESET)
            & (~(USB_PHY2_ENABLE)));
    }
}

#ifdef CONFIG_USB_DEVICE_V2
#define USB_REG_A 0xFF636000
#define USB_REG_B 0xFF63A000

void set_usb_phy_tuning_1(int port)
{
	unsigned long phy_reg_base;

	if (port > 2)
		return;

	if (port == 0 )
		phy_reg_base = USB_REG_A;
	else
		phy_reg_base = USB_REG_B;

	if (board_usb_get_revb_type() == 1) {
		(*(volatile uint32_t *)(phy_reg_base + 0x54)) = 0x2a;
		(*(volatile uint32_t *)(phy_reg_base + 0x50)) = USB_G12x_PHY_PLL_SETTING_1;
		(*(volatile uint32_t *)(phy_reg_base + 0x54)) = 0x2a;
		(*(volatile uint32_t *)(phy_reg_base + 0x34)) = USB_G12x_PHY_PLL_SETTING_3 & (0x1f << 16);
		return;
	}

	(*(volatile uint32_t *)(phy_reg_base + 0x10)) = USB_G12x_PHY_PLL_SETTING_2;
	(*(volatile uint32_t *)(phy_reg_base + 0x50)) = USB_G12x_PHY_PLL_SETTING_1;
	(*(volatile uint32_t *)(phy_reg_base + 0x38)) = USB_G12x_PHY_PLL_SETTING_4;
	(*(volatile uint32_t *)(phy_reg_base + 0x34)) = USB_G12x_PHY_PLL_SETTING_3;
}
#endif

