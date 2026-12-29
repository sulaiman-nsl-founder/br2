#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include "audio_pdm.h"
#include "ble_omi.h"
#include "button_ctrl.h"
#include "led_status.h"
#include "opus_enc.h"

LOG_MODULE_REGISTER(main, CONFIG_LOG_DEFAULT_LEVEL);

/* Auto-sleep (stop BLE advertising) if not connected for 60 s.
 * Pressing the external button on D0 wakes it immediately, restarts advertising,
 * and arms recording. */
#define IDLE_SLEEP_TIMEOUT_S 60

static atomic_t recording_enabled = ATOMIC_INIT(1);
static atomic_t ble_connected_state = ATOMIC_INIT(0);
static atomic_t ble_streaming_state = ATOMIC_INIT(0);
static atomic_t sleep_mode = ATOMIC_INIT(0);

static void idle_sleep_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(idle_sleep_work, idle_sleep_work_handler);

static void refresh_led_status(void)
{
	if (atomic_get(&sleep_mode) != 0 || atomic_get(&recording_enabled) == 0) {
		led_status_set(LED_STATUS_PAUSED);
	} else if (atomic_get(&ble_streaming_state) != 0) {
		led_status_set(LED_STATUS_STREAMING);
	} else if (atomic_get(&ble_connected_state) != 0) {
		led_status_set(LED_STATUS_CONNECTED_IDLE);
	} else {
		led_status_set(LED_STATUS_ADVERTISING);
	}
}

static void idle_sleep_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	if (atomic_get(&ble_connected_state) != 0) {
		return;
	}

	atomic_set(&sleep_mode, 1);
	(void)ble_omi_stop_advertising();
	refresh_led_status();
	LOG_INF("No BLE connection for %ds -> sleeping (press D0 to wake & record)",
		IDLE_SLEEP_TIMEOUT_S);
}

static void arm_idle_sleep_timer(void)
{
	k_work_reschedule(&idle_sleep_work, K_SECONDS(IDLE_SLEEP_TIMEOUT_S));
}

static void on_button_press(void)
{
	if (atomic_get(&ble_connected_state) == 0) {
		/* Disconnected (sleeping or idle advertising): wake up, advertise, and arm recording. */
		bool was_sleeping = (atomic_get(&sleep_mode) != 0);
		atomic_set(&sleep_mode, 0);
		atomic_set(&recording_enabled, 1);
		(void)ble_omi_start_advertising();
		arm_idle_sleep_timer();
		refresh_led_status();
		led_status_flash();
		LOG_INF("D0 button: %s -> BLE advertising + recording ARMED",
			was_sleeping ? "WOKE FROM SLEEP" : "STAY AWAKE");
		return;
	}

	/* Connected: toggle recording/streaming ON <-> PAUSED. */
	bool next_enabled = (atomic_get(&recording_enabled) == 0);
	atomic_set(&recording_enabled, next_enabled ? 1 : 0);
	LOG_INF("Recording %s via external button (D0)", next_enabled ? "RESUMED" : "PAUSED");
	refresh_led_status();
	if (!next_enabled) {
		led_status_flash();
	}
}

static void on_ble_state(bool connected, bool streaming)
{
	atomic_set(&ble_connected_state, connected ? 1 : 0);
	atomic_set(&ble_streaming_state, streaming ? 1 : 0);

	if (connected) {
		atomic_set(&sleep_mode, 0);
		k_work_cancel_delayable(&idle_sleep_work);
	} else {
		arm_idle_sleep_timer();
	}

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
	if (atomic_get(&sleep_mode) != 0 ||
	    atomic_get(&recording_enabled) == 0 ||
	    !ble_omi_is_streaming()) {
		return;
	}

	(void)opus_enc_push_pcm(samples, sample_count, frame_idx);
}

int main(void)
{
	int err;

	LOG_INF("Omi XIAO nRF54L15 Sense Phase 0 starting (LED=D1, Button=D0)");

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

	arm_idle_sleep_timer();
	LOG_INF("Omi XIAO firmware initialized (auto-sleep after %ds idle)", IDLE_SLEEP_TIMEOUT_S);
	return 0;
}
