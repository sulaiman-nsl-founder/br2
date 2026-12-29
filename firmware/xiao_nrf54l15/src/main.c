#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include "audio_pdm.h"
#include "ble_omi.h"
#include "button_ctrl.h"
#include "led_status.h"
#include "opus_enc.h"

LOG_MODULE_REGISTER(main, CONFIG_LOG_DEFAULT_LEVEL);

static atomic_t recording_enabled = ATOMIC_INIT(1);
static atomic_t ble_connected_state = ATOMIC_INIT(0);
static atomic_t ble_streaming_state = ATOMIC_INIT(0);

static void refresh_led_status(void)
{
	if (atomic_get(&recording_enabled) == 0) {
		led_status_set(LED_STATUS_PAUSED);
	} else if (atomic_get(&ble_streaming_state) != 0) {
		led_status_set(LED_STATUS_STREAMING);
	} else if (atomic_get(&ble_connected_state) != 0) {
		led_status_set(LED_STATUS_CONNECTED_IDLE);
	} else {
		led_status_set(LED_STATUS_ADVERTISING);
	}
}

static void on_button_press(void)
{
	bool next_enabled = (atomic_get(&recording_enabled) == 0);
	atomic_set(&recording_enabled, next_enabled ? 1 : 0);
	LOG_INF("Recording %s via external button (D1)", next_enabled ? "RESUMED" : "PAUSED");
	refresh_led_status();
}

static void on_ble_state(bool connected, bool streaming)
{
	atomic_set(&ble_connected_state, connected ? 1 : 0);
	atomic_set(&ble_streaming_state, streaming ? 1 : 0);
	refresh_led_status();
}

static void on_opus_packet(const uint8_t *opus_data, size_t len, uint32_t frame_idx)
{
	ARG_UNUSED(frame_idx);

	int err = ble_omi_send_opus(opus_data, len);
	if (err < 0) {
		LOG_DBG("ble_omi_send_opus returned %d", err);
	}
}

static void on_pcm_frame(const int16_t *samples, size_t sample_count, uint32_t frame_idx)
{
	if (atomic_get(&recording_enabled) == 0 || !ble_omi_is_streaming()) {
		return;
	}

	(void)opus_enc_push_pcm(samples, sample_count, frame_idx);
}

int main(void)
{
	int err;

	LOG_INF("Omi XIAO nRF54L15 Sense Phase 0 starting (LED=D0, Button=D1)");

	err = led_status_init();
	if (err < 0) {
		LOG_ERR("led_status_init failed (err %d)", err);
		return err;
	}
	refresh_led_status();

	err = button_ctrl_init(on_button_press);
	if (err < 0) {
		LOG_ERR("button_ctrl_init failed (err %d)", err);
		return err;
	}

	err = ble_omi_init(on_ble_state);
	if (err < 0) {
		LOG_ERR("ble_omi_init failed (err %d)", err);
		return err;
	}

	err = opus_enc_init(on_opus_packet);
	if (err < 0) {
		LOG_ERR("opus_enc_init failed (err %d)", err);
		return err;
	}

	err = audio_pdm_init(on_pcm_frame);
	if (err < 0) {
		LOG_ERR("audio_pdm_init failed (err %d)", err);
		return err;
	}

	LOG_INF("Omi XIAO firmware initialized");
	return 0;
}
