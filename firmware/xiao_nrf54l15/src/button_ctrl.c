#include "button_ctrl.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(button_ctrl, CONFIG_LOG_DEFAULT_LEVEL);

/* Lightweight 20 ms polling with 2-sample debounce (40 ms).
 * Avoids missed short taps and GPIOTE/sense edge quirks on nRF54L15 Port 1. */
#define BUTTON_POLL_MS 20
#define BUTTON_DEBOUNCE_COUNT 2

BUILD_ASSERT(DT_NODE_HAS_STATUS(DT_ALIAS(ext_btn0), okay), "ext-btn0 devicetree alias is missing or disabled");

static const struct gpio_dt_spec ext_btn0 = GPIO_DT_SPEC_GET(DT_ALIAS(ext_btn0), gpios);
static button_press_cb_t press_callback;
static bool stable_pressed;
static uint8_t candidate_count;
static bool candidate_state;

static void poll_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(poll_work, poll_work_handler);

static void poll_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	int val = gpio_pin_get_dt(&ext_btn0);
	if (val >= 0) {
		bool pressed = (val > 0);
		if (pressed != stable_pressed) {
			if (pressed == candidate_state) {
				candidate_count++;
			} else {
				candidate_state = pressed;
				candidate_count = 1;
			}

			if (candidate_count >= BUTTON_DEBOUNCE_COUNT) {
				stable_pressed = pressed;
				candidate_count = 0;
				if (stable_pressed) {
					LOG_INF("External button PRESSED on D0 (P1.%02u)", ext_btn0.pin);
					if (press_callback != NULL) {
						press_callback();
					}
				} else {
					LOG_DBG("External button RELEASED on D0 (P1.%02u)", ext_btn0.pin);
				}
			}
		} else {
			candidate_count = 0;
			candidate_state = stable_pressed;
		}
	}

	k_work_reschedule(&poll_work, K_MSEC(BUTTON_POLL_MS));
}

int button_ctrl_init(button_press_cb_t on_press)
{
	int err;

	press_callback = on_press;

	if (!gpio_is_ready_dt(&ext_btn0)) {
		LOG_ERR("ext-btn0 (D0) GPIO device is not ready");
		return -ENODEV;
	}

	err = gpio_pin_configure_dt(&ext_btn0, GPIO_INPUT | GPIO_PULL_UP);
	if (err < 0) {
		LOG_ERR("ext-btn0 (D0) gpio_pin_configure_dt failed (err %d)", err);
		return err;
	}

	int initial = gpio_pin_get_dt(&ext_btn0);
	stable_pressed = (initial > 0);
	candidate_state = stable_pressed;
	candidate_count = 0;

	LOG_INF("External button initialized on D0 (P1.%02u, active-low pull-up, polled 20ms, initial=%d)",
		ext_btn0.pin, initial);

	k_work_reschedule(&poll_work, K_MSEC(BUTTON_POLL_MS));
	return 0;
}
