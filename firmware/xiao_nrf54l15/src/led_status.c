#include "led_status.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

LOG_MODULE_REGISTER(led_status, CONFIG_LOG_DEFAULT_LEVEL);

#define LED_ADV_ON_MS 100
#define LED_ADV_OFF_MS 900
#define LED_STREAM_ON_MS 50
#define LED_STREAM_OFF_MS 200
/* Double-blink pattern while paused by external button on D1 */
#define LED_PAUSE_ON1_MS 80
#define LED_PAUSE_OFF1_MS 120
#define LED_PAUSE_ON2_MS 80
#define LED_PAUSE_OFF2_MS 720

BUILD_ASSERT(DT_NODE_HAS_STATUS(DT_ALIAS(led0), okay), "led0 devicetree alias is missing or disabled");
BUILD_ASSERT(DT_NODE_HAS_STATUS(DT_ALIAS(ext_led0), okay), "ext-led0 devicetree alias is missing or disabled");

static const struct gpio_dt_spec led0 = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
static const struct gpio_dt_spec ext_led0 = GPIO_DT_SPEC_GET(DT_ALIAS(ext_led0), gpios);
static bool ext_led_ready;

static struct k_spinlock led_lock;
static enum led_status_mode current_mode = LED_STATUS_ADVERTISING;
static bool led_on;
static uint8_t pause_step;
static atomic_t initialized = ATOMIC_INIT(0);

static void led_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(led_work, led_work_handler);

static void set_all_leds(bool on)
{
	int val = on ? 1 : 0;
	(void)gpio_pin_set_dt(&led0, val);
	if (ext_led_ready) {
		(void)gpio_pin_set_dt(&ext_led0, val);
	}
}

static void led_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	enum led_status_mode mode;
	bool next_on;
	int32_t next_delay_ms = -1;

	k_spinlock_key_t key = k_spin_lock(&led_lock);
	mode = current_mode;
	if (mode == LED_STATUS_CONNECTED_IDLE) {
		led_on = true;
		next_on = true;
	} else if (mode == LED_STATUS_STREAMING) {
		led_on = !led_on;
		next_on = led_on;
		next_delay_ms = next_on ? LED_STREAM_ON_MS : LED_STREAM_OFF_MS;
	} else if (mode == LED_STATUS_PAUSED) {
		switch (pause_step) {
		case 0:
			next_on = true;
			next_delay_ms = LED_PAUSE_ON1_MS;
			break;
		case 1:
			next_on = false;
			next_delay_ms = LED_PAUSE_OFF1_MS;
			break;
		case 2:
			next_on = true;
			next_delay_ms = LED_PAUSE_ON2_MS;
			break;
		default:
			next_on = false;
			next_delay_ms = LED_PAUSE_OFF2_MS;
			break;
		}
		led_on = next_on;
		pause_step = (pause_step + 1U) & 0x03U;
	} else {
		led_on = !led_on;
		next_on = led_on;
		next_delay_ms = next_on ? LED_ADV_ON_MS : LED_ADV_OFF_MS;
	}
	k_spin_unlock(&led_lock, key);

	set_all_leds(next_on);

	if (next_delay_ms > 0) {
		k_work_reschedule(&led_work, K_MSEC(next_delay_ms));
	}
}

int led_status_init(void)
{
	if (!gpio_is_ready_dt(&led0)) {
		LOG_ERR("led0 GPIO device is not ready");
		return -ENODEV;
	}

	int err = gpio_pin_configure_dt(&led0, GPIO_OUTPUT_INACTIVE);
	if (err < 0) {
		LOG_ERR("led0 gpio_pin_configure_dt failed (err %d)", err);
		return err;
	}

	if (!gpio_is_ready_dt(&ext_led0)) {
		LOG_WRN("ext-led0 (D0) GPIO device is not ready; continuing with onboard led0");
		ext_led_ready = false;
	} else {
		err = gpio_pin_configure_dt(&ext_led0, GPIO_OUTPUT_INACTIVE);
		if (err < 0) {
			LOG_ERR("ext-led0 (D0) gpio_pin_configure_dt failed (err %d)", err);
			return err;
		}
		ext_led_ready = true;
		LOG_INF("External LED initialized on D0 (P1.%02u)", ext_led0.pin);
	}

	k_spinlock_key_t key = k_spin_lock(&led_lock);
	current_mode = LED_STATUS_ADVERTISING;
	led_on = false;
	pause_step = 0;
	k_spin_unlock(&led_lock, key);

	atomic_set(&initialized, 1);
	k_work_reschedule(&led_work, K_NO_WAIT);
	return 0;
}

void led_status_set(enum led_status_mode mode)
{
	if (atomic_get(&initialized) == 0) {
		return;
	}

	k_spinlock_key_t key = k_spin_lock(&led_lock);
	bool changed = (current_mode != mode);
	current_mode = mode;
	if (changed) {
		led_on = false;
		pause_step = 0;
	}
	k_spin_unlock(&led_lock, key);

	if (changed || mode == LED_STATUS_CONNECTED_IDLE) {
		k_work_reschedule(&led_work, K_NO_WAIT);
	}
}
