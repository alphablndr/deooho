/*
 * THE EAR - Interactive Audio Installation
 * No-repeat playback, long-press delete (3 sec), min 1 sec recording
 * Fixed: proper pipeline flush to prevent corrupted files
 */

#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_random.h"
#include "driver/gpio.h"
#include "board.h"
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

static const char *TAG = "THE_EAR";

// Hardware pins
#define BTN_RECORD      GPIO_NUM_36
#define BTN_PLAY        GPIO_NUM_23
#define BTN_DELETE      GPIO_NUM_19

// Audio settings
// Target recording format. We explicitly configure both the codec (I2S clock)
// and the I2S stream to use these values, so that:
//  - ADC/DAC on the codec
//  - I2S peripheral
//  - WAV encoder/header
// все работают в одном формате.
#define SAMPLE_RATE     16000
#define BITS            16
#define CHANNELS        2

// Minimum recording duration (ms)
#define MIN_RECORDING_MS  1000

// Delete long-press duration (ms)
#define DELETE_HOLD_TIME_MS  3000

static int file_counter = 0;
static char last_played[64] = {0};
static uint32_t recording_start_time = 0;

typedef enum {
    STATE_IDLE,
    STATE_RECORDING,
    STATE_PLAYING
} app_state_t;

static app_state_t current_state = STATE_IDLE;
static audio_pipeline_handle_t pipeline = NULL;
static audio_element_handle_t i2s_stream_el = NULL;
static audio_element_handle_t wav_el = NULL;
static audio_element_handle_t fatfs_stream_el = NULL;
static esp_periph_set_handle_t periph_set = NULL;
static audio_board_handle_t board_handle = NULL;
static char current_filepath[64] = {0};

static void gpio_init(void)
{
    gpio_config_t btn_conf = {
        .pin_bit_mask = (1ULL << BTN_RECORD) | (1ULL << BTN_PLAY) | (1ULL << BTN_DELETE),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&btn_conf);
}

static void delete_all_files(void)
{
    ESP_LOGI(TAG, "Deleting all WAV files...");
    
    DIR *dir = opendir("/sdcard");
    if (!dir) {
        ESP_LOGE(TAG, "Failed to open /sdcard");
        return;
    }
    
    int deleted = 0;
    struct dirent *entry;
    char filepath[280];
    
    while ((entry = readdir(dir)) != NULL) {
        if (strstr(entry->d_name, ".wav") || strstr(entry->d_name, ".WAV")) {
            snprintf(filepath, sizeof(filepath), "/sdcard/%s", entry->d_name);
            if (remove(filepath) == 0) {
                ESP_LOGI(TAG, "Deleted: %s", entry->d_name);
                deleted++;
            }
        }
    }
    closedir(dir);
    
    file_counter = 0;
    last_played[0] = '\0';
    ESP_LOGI(TAG, "Deleted %d files.", deleted);
}

static int scan_wav_files(int *max_num)
{
    DIR *dir = opendir("/sdcard");
    if (!dir) {
        ESP_LOGE(TAG, "Failed to open /sdcard");
        return 0;
    }
    
    int count = 0;
    int max_found = 0;
    struct dirent *entry;
    
    while ((entry = readdir(dir)) != NULL) {
        if (strstr(entry->d_name, ".wav") || strstr(entry->d_name, ".WAV")) {
            count++;
            int num = 0;
            if (sscanf(entry->d_name, "ear_%d.wav", &num) == 1 ||
                sscanf(entry->d_name, "EAR_%d.WAV", &num) == 1) {
                if (num > max_found) {
                    max_found = num;
                }
            }
        }
    }
    closedir(dir);
    
    if (max_num) {
        *max_num = max_found;
    }
    
    ESP_LOGI(TAG, "Found %d WAV files, max num: %d", count, max_found);
    return count;
}

static bool get_random_wav(char *filepath, size_t max_len)
{
    DIR *dir = opendir("/sdcard");
    if (!dir) return false;
    
    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strstr(entry->d_name, ".wav") || strstr(entry->d_name, ".WAV")) {
            count++;
        }
    }
    
    if (count == 0) {
        closedir(dir);
        return false;
    }
    
    // Try to find a different file than last played (up to 10 attempts)
    for (int attempt = 0; attempt < 10; attempt++) {
        int target = esp_random() % count;
        int current = 0;
        
        rewinddir(dir);
        while ((entry = readdir(dir)) != NULL) {
            if (strstr(entry->d_name, ".wav") || strstr(entry->d_name, ".WAV")) {
                if (current == target) {
                    snprintf(filepath, max_len, "/sdcard/%s", entry->d_name);
                    if (count == 1 || strcmp(filepath, last_played) != 0) {
                        strcpy(last_played, filepath);
                        closedir(dir);
                        ESP_LOGI(TAG, "Selected [%d/%d]: %s", target + 1, count, filepath);
                        return true;
                    }
                    break;
                }
                current++;
            }
        }
    }
    
    rewinddir(dir);
    while ((entry = readdir(dir)) != NULL) {
        if (strstr(entry->d_name, ".wav") || strstr(entry->d_name, ".WAV")) {
            snprintf(filepath, max_len, "/sdcard/%s", entry->d_name);
            strcpy(last_played, filepath);
            closedir(dir);
            return true;
        }
    }
    
    closedir(dir);
    return false;
}

static void get_next_filename(char *filepath, size_t max_len)
{
    file_counter++;
    snprintf(filepath, max_len, "/sdcard/ear_%04d.wav", file_counter);
    ESP_LOGI(TAG, "Next filename: %s", filepath);
}

static void init_file_counter(void)
{
    int max_num = 0;
    scan_wav_files(&max_num);
    file_counter = max_num;
    ESP_LOGI(TAG, "File counter: %d", file_counter);
}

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
    
    get_next_filename(current_filepath, sizeof(current_filepath));
    ESP_LOGI(TAG, "Recording: %s", current_filepath);
    
    audio_hal_ctrl_codec(board_handle->audio_hal, AUDIO_HAL_CODEC_MODE_ENCODE, AUDIO_HAL_CTRL_START);
    
    audio_pipeline_cfg_t pipeline_cfg = DEFAULT_AUDIO_PIPELINE_CONFIG();
    pipeline = audio_pipeline_init(&pipeline_cfg);
    if (!pipeline) {
        ESP_LOGE(TAG, "Pipeline init failed");
        return;
    }

    i2s_stream_cfg_t i2s_cfg = I2S_STREAM_CFG_DEFAULT();
    i2s_cfg.type = AUDIO_STREAM_READER;
    // Use standard stereo layout; codec and I2S are both configured for the same
    // sample rate / bits / channels via SAMPLE_RATE/BITS/CHANNELS.
    i2s_stream_set_channel_type(&i2s_cfg, I2S_CHANNEL_TYPE_RIGHT_LEFT);
    i2s_cfg.std_cfg.clk_cfg.sample_rate_hz = SAMPLE_RATE;
    i2s_stream_el = i2s_stream_init(&i2s_cfg);

    wav_encoder_cfg_t wav_cfg = DEFAULT_WAV_ENCODER_CONFIG();
    wav_el = wav_encoder_init(&wav_cfg);

    fatfs_stream_cfg_t fatfs_cfg = FATFS_STREAM_CFG_DEFAULT();
    fatfs_cfg.type = AUDIO_STREAM_WRITER;
    fatfs_stream_el = fatfs_stream_init(&fatfs_cfg);

    audio_pipeline_register(pipeline, i2s_stream_el, "i2s");
    audio_pipeline_register(pipeline, wav_el, "wav");
    audio_pipeline_register(pipeline, fatfs_stream_el, "file");

    const char *link[] = {"i2s", "wav", "file"};
    audio_pipeline_link(pipeline, link, 3);

    audio_element_info_t info = {0};
    info.sample_rates = SAMPLE_RATE;
    info.bits = BITS;
    info.channels = CHANNELS;
    audio_element_setinfo(wav_el, &info);
    audio_element_setinfo(fatfs_stream_el, &info);

    audio_element_set_uri(fatfs_stream_el, current_filepath);

    audio_pipeline_run(pipeline);
    vTaskDelay(100 / portTICK_PERIOD_MS);  // Increased startup delay
    
    recording_start_time = xTaskGetTickCount() * portTICK_PERIOD_MS;
    current_state = STATE_RECORDING;
    ESP_LOGI(TAG, "Recording started");
}

static void stop_recording(void)
{
    if (current_state != STATE_RECORDING) return;
    
    uint32_t recording_duration = (xTaskGetTickCount() * portTICK_PERIOD_MS) - recording_start_time;
    
    // Stop I2S first to stop new data
    if (i2s_stream_el) {
        audio_element_stop(i2s_stream_el);
    }
    
    // Wait for buffers to flush
    vTaskDelay(200 / portTICK_PERIOD_MS);
    
    // Now destroy pipeline properly
    destroy_pipeline();
    
    // Extra delay for SD card write
    vTaskDelay(100 / portTICK_PERIOD_MS);
    
    current_state = STATE_IDLE;
    
    // Delete file if recording was too short
    if (recording_duration < MIN_RECORDING_MS) {
        ESP_LOGW(TAG, "Recording too short (%lu ms), deleting", recording_duration);
        remove(current_filepath);
        file_counter--;
    } else {
        ESP_LOGI(TAG, "Saved (%lu ms): %s", recording_duration, current_filepath);
    }
}

static void start_playback(void)
{
    if (current_state != STATE_IDLE) return;
    
    if (!get_random_wav(current_filepath, sizeof(current_filepath))) {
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
    i2s_cfg.std_cfg.clk_cfg.sample_rate_hz = SAMPLE_RATE;
    i2s_stream_set_channel_type(&i2s_cfg, I2S_CHANNEL_TYPE_RIGHT_LEFT);
    i2s_stream_el = i2s_stream_init(&i2s_cfg);

    audio_pipeline_register(pipeline, fatfs_stream_el, "file");
    audio_pipeline_register(pipeline, wav_el, "wav");
    audio_pipeline_register(pipeline, i2s_stream_el, "i2s");

    const char *link[] = {"file", "wav", "i2s"};
    audio_pipeline_link(pipeline, link, 3);

    audio_element_set_uri(fatfs_stream_el, current_filepath);

    audio_pipeline_run(pipeline);
    vTaskDelay(50 / portTICK_PERIOD_MS);
    
    current_state = STATE_PLAYING;
}

static void stop_playback(void)
{
    if (current_state != STATE_PLAYING) return;
    
    destroy_pipeline();
    current_state = STATE_IDLE;
    ESP_LOGI(TAG, "Playback stopped");
}

void app_main(void)
{
    esp_log_level_set("*", ESP_LOG_WARN);
    esp_log_level_set(TAG, ESP_LOG_INFO);

    ESP_LOGI(TAG, "=== THE EAR ===");
    
    gpio_init();

    esp_periph_config_t periph_cfg = DEFAULT_ESP_PERIPH_SET_CONFIG();
    periph_set = esp_periph_set_init(&periph_cfg);
    audio_board_sdcard_init(periph_set, SD_MODE_1_LINE);

    board_handle = audio_board_init();
    audio_hal_ctrl_codec(board_handle->audio_hal, AUDIO_HAL_CODEC_MODE_BOTH, AUDIO_HAL_CTRL_START);
    audio_hal_set_volume(board_handle->audio_hal, 100);

    init_file_counter();

    ESP_LOGI(TAG, "Ready! REC=36, PLAY=23, DEL=19 (hold 3s)");

    bool prev_record = true;
    bool prev_play = true;
    bool prev_delete = true;
    uint32_t delete_press_start = 0;
    bool delete_triggered = false;
    
    while (1) {
        bool btn_record = gpio_get_level(BTN_RECORD);
        bool btn_play = gpio_get_level(BTN_PLAY);
        bool btn_delete = gpio_get_level(BTN_DELETE);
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
            if (now - delete_press_start >= DELETE_HOLD_TIME_MS) {
                delete_triggered = true;
                delete_all_files();
            }
        } else if (btn_delete == 1 && prev_delete == 0) {
            if (!delete_triggered) {
                ESP_LOGI(TAG, "Delete cancelled");
            }
        }
        
        // Check if playback finished
        if (current_state == STATE_PLAYING && pipeline) {
            audio_element_state_t state = audio_element_get_state(i2s_stream_el);
            if (state == AEL_STATE_FINISHED || state == AEL_STATE_STOPPED) {
                stop_playback();
            }
        }
        
        prev_record = btn_record;
        prev_play = btn_play;
        prev_delete = btn_delete;
        
        vTaskDelay(50 / portTICK_PERIOD_MS);
    }
}
