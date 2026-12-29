#include "button_ctrl.h"

#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(button_ctrl, CONFIG_LOG_DEFAULT_LEVEL);

#define BUTTON_DEBOUNCE_MS 50

BUILD_ASSERT(DT_NODE_HAS_STATUS(DT_ALIAS(ext_btn0), okay), "ext-btn0 devicetree alias is missing or disabled");

static const struct gpio_dt_spec ext_btn0 = GPIO_DT_SPEC_GET(DT_ALIAS(ext_btn0), gpios);
static struct gpio_callback btn_cb_data;
static button_press_cb_t press_callback;

static void debounce_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(debounce_work, debounce_work_handler);

static void debounce_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	int active = gpio_pin_get_dt(&ext_btn0);
	if (active <= 0) {
		return;
	}

	LOG_INF("External button press confirmed on D1 (P1.%02u)", ext_btn0.pin);
	if (press_callback != NULL) {
		press_callback();
	}
}

static void button_isr(const struct device *port, struct gpio_callback *cb, uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);

	k_work_reschedule(&debounce_work, K_MSEC(BUTTON_DEBOUNCE_MS));
}

int button_ctrl_init(button_press_cb_t on_press)
{
	int err;

	press_callback = on_press;

	if (!gpio_is_ready_dt(&ext_btn0)) {
		LOG_ERR("ext-btn0 (D1) GPIO device is not ready");
		return -ENODEV;
	}

	err = gpio_pin_configure_dt(&ext_btn0, GPIO_INPUT);
	if (err < 0) {
		LOG_ERR("ext-btn0 (D1) gpio_pin_configure_dt failed (err %d)", err);
		return err;
	}

	err = gpio_pin_interrupt_configure_dt(&ext_btn0, GPIO_INT_EDGE_TO_ACTIVE);
	if (err < 0) {
		LOG_ERR("ext-btn0 (D1) interrupt configure failed (err %d)", err);
		return err;
	}

	gpio_init_callback(&btn_cb_data, button_isr, BIT(ext_btn0.pin));
	err = gpio_add_callback(ext_btn0.port, &btn_cb_data);
	if (err < 0) {
		LOG_ERR("ext-btn0 (D1) gpio_add_callback failed (err %d)", err);
		return err;
	}

	LOG_INF("External button initialized on D1 (P1.%02u, active-low pull-up)", ext_btn0.pin);
	return 0;
}
