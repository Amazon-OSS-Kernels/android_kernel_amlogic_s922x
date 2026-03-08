/*
 * drivers/amlogic/media/vout/hdmitx/hdmi_tx_20/hdmi_tx_cod.c
 * Current overdraw detection logic
 */

#include <linux/gpio/consumer.h>
#include <linux/amlogic/aml_gpio_consumer.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/extcon.h>
#include <linux/amlogic/media/vout/hdmi_tx/hdmi_tx_module.h>

extern struct extcon_dev *hdmitx_extcon_hdmiocp;

#define WORK_TO_HDMI_DEV(work, name) \
	container_of((struct delayed_work *)work, struct hdmitx_dev, name)

#define COD_RATE (2*HZ)

static int cnt, det, state;

static void work_cod_handler(struct work_struct *work)
{
	struct hdmitx_dev *hdev = WORK_TO_HDMI_DEV(work, work_cod);
	int ma = gpiod_get_value(hdev->hdmiocp);

	// Spec allows up to 50mA to be drawn by the sink
	if (!ma) {
		det++;
	}

	if (++cnt < 10) {
		if (det >= 5) {
			state = !state;
			pr_warn("current overdraw detection: %d\n", state);
			extcon_set_state_sync(hdmitx_extcon_hdmiocp, EXTCON_DISP_HDMI, state);
			cnt = det = 0;
		}
	} else {
		cnt = det = 0;
	}

	queue_delayed_work(hdev->hdmi_wq, &hdev->work_cod, COD_RATE);
}

void cod_init(struct hdmitx_dev *hdev)
{
	INIT_DELAYED_WORK(&hdev->work_cod, work_cod_handler);
}

void cod_test(struct hdmitx_dev *hdev)
{
	cancel_delayed_work_sync(&hdev->work_cod);
	extcon_set_state_sync(hdmitx_extcon_hdmiocp, EXTCON_DISP_HDMI, 0);
	cnt = det = state = 0;
	queue_delayed_work(hdev->hdmi_wq, &hdev->work_cod, COD_RATE);
}

void cod_fini(struct hdmitx_dev *hdev)
{
	cancel_delayed_work_sync(&hdev->work_cod);
}


