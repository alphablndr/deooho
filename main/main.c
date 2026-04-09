/*
 * THE EAR - Interactive Audio Installation
 * No-repeat playback, long-press delete (3 sec), min 1 sec recording
 * Fixed: proper pipeline flush to prevent corrupted files
 */

#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_task_wdt.h"
#include "driver/gpio.h"
#include "board.h"
#include "es8388.h"
#include "audio_pipeline.h"
#include "audio_element.h"
#include "audio_event_iface.h"
#include "audio_common.h"
#include "i2s_stream.h"
#include "wav_encoder.h"
#include "wav_decoder.h"
#include "fatfs_stream.h"
#include "esp_peripherals.h"
#include "periph_sdcard.h"
#include "app_config.h"
#include "storage.h"

static const char *TAG = "THE_EAR";

typedef enum {
    STATE_IDLE,
    STATE_RECORDING,
    STATE_PLAYING
} app_state_t;

static app_state_t current_state = STATE_IDLE;
static esp_periph_set_handle_t periph_set = NULL;
static audio_board_handle_t board_handle = NULL;
static char current_filepath[APP_MAX_FILEPATH_LEN] = {0};

// Shared pipeline handles for recording and playback
static audio_pipeline_handle_t pipeline = NULL;
static audio_element_handle_t i2s_stream_el = NULL;
static audio_element_handle_t wav_el = NULL;
static audio_element_handle_t fatfs_stream_el = NULL;
static uint32_t recording_start_time = 0;

static bool register_pipeline_element(audio_pipeline_handle_t pipeline_handle,
                                      audio_element_handle_t element,
                                      const char *name)
{
    if (!element) {
        ESP_LOGE(TAG, "Failed to init %s element", name);
        return false;
    }

    esp_err_t err = audio_pipeline_register(pipeline_handle, element, name);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register %s element: %s", name, esp_err_to_name(err));
        return false;
    }

    return true;
}

static void gpio_init(void)
{
    gpio_config_t btn_conf = {
        .pin_bit_mask = (1ULL << APP_BTN_RECORD_GPIO) | (1ULL << APP_BTN_PLAY_GPIO) | (1ULL << APP_BTN_DELETE_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&btn_conf);
}

// File functions moved to storage.c:
//  - storage_init_file_counter()
//  - storage_get_next_recording_path()
//  - storage_get_random_wav()
//  - storage_delete_all_wav()

static void destroy_pipeline(void)
{
    if (pipeline) {
        audio_pipeline_stop(pipeline);
        audio_pipeline_wait_for_stop(pipeline);
        audio_pipeline_terminate(pipeline);
        if (i2s_stream_el) audio_pipeline_unregister(pipeline, i2s_stream_el);
        if (wav_el) audio_pipeline_unregister(pipeline, wav_el);
        if (fatfs_stream_el) audio_pipeline_unregister(pipeline, fatfs_stream_el);
        audio_pipeline_remove_listener(pipeline);
        audio_pipeline_deinit(pipeline);
        if (i2s_stream_el) audio_element_deinit(i2s_stream_el);
        if (wav_el) audio_element_deinit(wav_el);
        if (fatfs_stream_el) audio_element_deinit(fatfs_stream_el);
        pipeline = NULL;
        i2s_stream_el = NULL;
        wav_el = NULL;
        fatfs_stream_el = NULL;
    }
}

static void start_recording(void)
{
    if (current_state != STATE_IDLE) return;
    
    storage_get_next_recording_path(current_filepath, sizeof(current_filepath));
    ESP_LOGI(TAG, "Recording: %s", current_filepath);
    
    audio_hal_ctrl_codec(board_handle->audio_hal, AUDIO_HAL_CODEC_MODE_ENCODE, AUDIO_HAL_CTRL_START);
    vTaskDelay(APP_RECORD_CODEC_SETTLE_DELAY_MS / portTICK_PERIOD_MS);
    
    audio_pipeline_cfg_t pipeline_cfg = DEFAULT_AUDIO_PIPELINE_CONFIG();
    pipeline = audio_pipeline_init(&pipeline_cfg);
    if (!pipeline) {
        ESP_LOGE(TAG, "Pipeline init failed");
        return;
    }

    i2s_stream_cfg_t i2s_cfg = I2S_STREAM_CFG_DEFAULT();
    i2s_cfg.type = AUDIO_STREAM_READER;
    // Use one shared audio format across codec, I2S and WAV metadata.
    i2s_stream_set_channel_type(&i2s_cfg, I2S_CHANNEL_TYPE_RIGHT_LEFT);
    i2s_cfg.std_cfg.clk_cfg.sample_rate_hz = APP_SAMPLE_RATE;
    i2s_stream_el = i2s_stream_init(&i2s_cfg);

    wav_encoder_cfg_t wav_cfg = DEFAULT_WAV_ENCODER_CONFIG();
    wav_el = wav_encoder_init(&wav_cfg);

    fatfs_stream_cfg_t fatfs_cfg = FATFS_STREAM_CFG_DEFAULT();
    fatfs_cfg.type = AUDIO_STREAM_WRITER;
    fatfs_stream_el = fatfs_stream_init(&fatfs_cfg);

    if (!register_pipeline_element(pipeline, i2s_stream_el, "i2s") ||
        !register_pipeline_element(pipeline, wav_el, "wav") ||
        !register_pipeline_element(pipeline, fatfs_stream_el, "file")) {
        destroy_pipeline();
        return;
    }

    const char *link[] = {"i2s", "wav", "file"};
    esp_err_t err = audio_pipeline_link(pipeline, link, 3);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to link recording pipeline: %s", esp_err_to_name(err));
        destroy_pipeline();
        return;
    }

    audio_element_info_t info = {0};
    info.sample_rates = APP_SAMPLE_RATE;
    info.bits = APP_BITS_PER_SAMPLE;
    info.channels = APP_CHANNEL_COUNT;
    audio_element_setinfo(wav_el, &info);
    audio_element_setinfo(fatfs_stream_el, &info);

    audio_element_set_uri(fatfs_stream_el, current_filepath);

    err = audio_pipeline_run(pipeline);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start recording pipeline: %s", esp_err_to_name(err));
        destroy_pipeline();
        return;
    }
    vTaskDelay(APP_RECORD_STARTUP_DELAY_MS / portTICK_PERIOD_MS);
    
    recording_start_time = xTaskGetTickCount() * portTICK_PERIOD_MS;
    current_state = STATE_RECORDING;
    ESP_LOGI(TAG, "Recording started");
}

static void stop_recording(void)
{
    if (current_state != STATE_RECORDING) return;

    vTaskDelay(APP_RECORD_TAIL_MS / portTICK_PERIOD_MS);
    
    uint32_t recording_duration = (xTaskGetTickCount() * portTICK_PERIOD_MS) - recording_start_time;
    
    // Stop I2S first to stop new data
    if (i2s_stream_el) {
        audio_element_stop(i2s_stream_el);
    }
    
    // Wait for buffers to flush
    vTaskDelay(APP_RECORD_FLUSH_DELAY_MS / portTICK_PERIOD_MS);
    
    // Now destroy pipeline properly
    destroy_pipeline();
    
    // Extra delay for SD card write
    vTaskDelay(APP_RECORD_SD_SYNC_DELAY_MS / portTICK_PERIOD_MS);
    
    current_state = STATE_IDLE;
    
    // Delete file if recording was too short
    if (recording_duration < APP_MIN_RECORDING_MS) {
        ESP_LOGW(TAG, "Recording too short (%lu ms), deleting", recording_duration);
        remove(current_filepath);
        // storage module will see one fewer file on next init;
        // no need to manually adjust internal counters here.
    } else {
        ESP_LOGI(TAG, "Saved (%lu ms): %s", recording_duration, current_filepath);
    }
}

static void start_playback(void)
{
    if (current_state != STATE_IDLE) return;
    
    if (!storage_get_random_wav(current_filepath, sizeof(current_filepath))) {
        ESP_LOGW(TAG, "No files to play");
        return;
    }
    
    ESP_LOGI(TAG, "Playing: %s", current_filepath);
    
    audio_hal_ctrl_codec(board_handle->audio_hal, AUDIO_HAL_CODEC_MODE_DECODE, AUDIO_HAL_CTRL_START);
    
    audio_pipeline_cfg_t pipeline_cfg = DEFAULT_AUDIO_PIPELINE_CONFIG();
    pipeline = audio_pipeline_init(&pipeline_cfg);
    if (!pipeline) {
        ESP_LOGE(TAG, "Pipeline init failed");
        return;
    }

    fatfs_stream_cfg_t fatfs_cfg = FATFS_STREAM_CFG_DEFAULT();
    fatfs_cfg.type = AUDIO_STREAM_READER;
    fatfs_stream_el = fatfs_stream_init(&fatfs_cfg);

    wav_decoder_cfg_t wav_cfg = DEFAULT_WAV_DECODER_CONFIG();
    wav_el = wav_decoder_init(&wav_cfg);

    i2s_stream_cfg_t i2s_cfg = I2S_STREAM_CFG_DEFAULT();
    i2s_cfg.type = AUDIO_STREAM_WRITER;
    i2s_cfg.std_cfg.clk_cfg.sample_rate_hz = APP_SAMPLE_RATE;
    i2s_stream_set_channel_type(&i2s_cfg, I2S_CHANNEL_TYPE_RIGHT_LEFT);
    i2s_stream_el = i2s_stream_init(&i2s_cfg);

    if (!register_pipeline_element(pipeline, fatfs_stream_el, "file") ||
        !register_pipeline_element(pipeline, wav_el, "wav") ||
        !register_pipeline_element(pipeline, i2s_stream_el, "i2s")) {
        destroy_pipeline();
        return;
    }

    const char *link[] = {"file", "wav", "i2s"};
    esp_err_t err = audio_pipeline_link(pipeline, link, 3);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to link playback pipeline: %s", esp_err_to_name(err));
        destroy_pipeline();
        return;
    }

    audio_element_set_uri(fatfs_stream_el, current_filepath);

    err = audio_pipeline_run(pipeline);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start playback pipeline: %s", esp_err_to_name(err));
        destroy_pipeline();
        return;
    }
    vTaskDelay(APP_PLAYBACK_START_DELAY_MS / portTICK_PERIOD_MS);
    
    current_state = STATE_PLAYING;
}

static void warm_up_recording_path(void)
{
    ESP_LOGI(TAG, "Priming recording path...");
    start_recording();
    if (current_state != STATE_RECORDING) {
        ESP_LOGW(TAG, "Recording path warm-up skipped");
        return;
    }

    vTaskDelay(APP_STARTUP_RECORD_WARMUP_MS / portTICK_PERIOD_MS);
    stop_recording();
    remove(current_filepath);
    current_filepath[0] = '\0';
    ESP_LOGI(TAG, "Recording path primed");
}

void app_main(void)
{
    esp_log_level_set("*", ESP_LOG_WARN);
    esp_log_level_set(TAG, ESP_LOG_INFO);

    ESP_LOGI(TAG, "=== THE EAR ===");
    
    // Initialize Task Watchdog Timer for stability during long operation
    // Timeout: 10 seconds (if main loop doesn't reset watchdog, device will reboot)
    esp_task_wdt_config_t wdt_config = {
        .timeout_ms = 10000,
        .idle_core_mask = 0,
        .trigger_panic = true
    };
    esp_task_wdt_init(&wdt_config);
    esp_task_wdt_add(NULL);  // Add current task to watchdog
    ESP_LOGI(TAG, "Watchdog timer initialized (10s timeout)");
    
    gpio_init();

    esp_periph_config_t periph_cfg = DEFAULT_ESP_PERIPH_SET_CONFIG();
    periph_set = esp_periph_set_init(&periph_cfg);
    if (!periph_set) {
        ESP_LOGE(TAG, "Failed to initialize peripheral set");
        return;
    }
    audio_board_sdcard_init(periph_set, SD_MODE_1_LINE);

    board_handle = audio_board_init();
    if (!board_handle) {
        ESP_LOGE(TAG, "Failed to initialize audio board");
        return;
    }
    audio_hal_ctrl_codec(board_handle->audio_hal, AUDIO_HAL_CODEC_MODE_BOTH, AUDIO_HAL_CTRL_START);
    audio_hal_set_volume(board_handle->audio_hal, 100);
    // Microphone gain: 0dB = default, 6dB = slightly louder, 12dB = safe maximum (good balance)
    // Higher values (15dB+) may cause noise/clipping
    es8388_set_mic_gain(MIC_GAIN_12DB);
    // Boost output volume beyond standard API max (100): DACCONTROL24/25 control L1/R1/L2/R2 output levels.
    // 0x1E = 0dB (default), 0x21 = +3dB, 0x24 = +6dB. We raise playback a bit for exhibition use.
    es8388_write_reg(ES8388_DACCONTROL24, 0x24);  // +6dB on L1/R1 outputs
    es8388_write_reg(ES8388_DACCONTROL25, 0x24);  // +6dB on L2/R2 outputs

    warm_up_recording_path();

    storage_init_file_counter();

    ESP_LOGI(TAG, "Ready! REC=%d, PLAY=%d, DEL=%d (hold %d ms)",
             APP_BTN_RECORD_GPIO, APP_BTN_PLAY_GPIO, APP_BTN_DELETE_GPIO, APP_DELETE_HOLD_TIME_MS);

    bool prev_record = true;
    bool prev_play = true;
    bool prev_delete = true;
    uint32_t delete_press_start = 0;
    bool delete_triggered = false;
    
    while (1) {
        bool btn_record = gpio_get_level(APP_BTN_RECORD_GPIO);
        bool btn_play = gpio_get_level(APP_BTN_PLAY_GPIO);
        bool btn_delete = gpio_get_level(APP_BTN_DELETE_GPIO);
        uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
        
        // Record: hold to record
        if (btn_record == 0 && prev_record == 1) {
            start_recording();
        } else if (btn_record == 1 && prev_record == 0) {
            stop_recording();
        }
        
        // Play: press to play random file
        if (btn_play == 0 && prev_play == 1 && current_state == STATE_IDLE) {
            start_playback();
        }
        
        // Delete: long press (3 seconds)
        if (btn_delete == 0 && prev_delete == 1) {
            delete_press_start = now;
            delete_triggered = false;
            ESP_LOGI(TAG, "Hold DELETE for 3 seconds...");
        } else if (btn_delete == 0 && !delete_triggered && current_state == STATE_IDLE) {
            if (now - delete_press_start >= APP_DELETE_HOLD_TIME_MS) {
                delete_triggered = true;
                storage_delete_all_wav();
            }
        } else if (btn_delete == 1 && prev_delete == 0) {
            if (!delete_triggered) {
                ESP_LOGI(TAG, "Delete cancelled");
            }
        }
        
        // Check if playback finished
        if (current_state == STATE_PLAYING && pipeline && i2s_stream_el) {
            audio_element_state_t state = audio_element_get_state(i2s_stream_el);
            if (state == AEL_STATE_FINISHED || state == AEL_STATE_STOPPED) {
                destroy_pipeline();
                current_state = STATE_IDLE;
                ESP_LOGI(TAG, "Playback stopped");
            }
        }
        
        prev_record = btn_record;
        prev_play = btn_play;
        prev_delete = btn_delete;
        
        // Reset watchdog timer - main loop is alive and working
        esp_task_wdt_reset();
        
        vTaskDelay(APP_MAIN_LOOP_DELAY_MS / portTICK_PERIOD_MS);
    }
}
