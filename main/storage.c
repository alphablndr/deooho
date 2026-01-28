#include <string.h>
#include <dirent.h>
#include <stdio.h>

#include "esp_log.h"
#include "esp_random.h"

#include "storage.h"

static const char *TAG = "STORAGE";

// Internal state
static int s_file_counter = 0;
static char s_last_played[64] = {0};

static int scan_wav_files_internal(int *max_num)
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

void storage_init_file_counter(void)
{
    int max_num = 0;
    scan_wav_files_internal(&max_num);
    s_file_counter = max_num;
    ESP_LOGI(TAG, "File counter initialized: %d", s_file_counter);
}

void storage_get_next_recording_path(char *filepath, size_t max_len)
{
    s_file_counter++;
    snprintf(filepath, max_len, "/sdcard/ear_%04d.wav", s_file_counter);
    ESP_LOGI(TAG, "Next filename: %s", filepath);
}

bool storage_get_random_wav(char *filepath, size_t max_len)
{
    DIR *dir = opendir("/sdcard");
    if (!dir) {
        ESP_LOGE(TAG, "Failed to open /sdcard");
        return false;
    }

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
                    if (count == 1 || strcmp(filepath, s_last_played) != 0) {
                        strcpy(s_last_played, filepath);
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

    // Fallback: just pick the first WAV file
    rewinddir(dir);
    while ((entry = readdir(dir)) != NULL) {
        if (strstr(entry->d_name, ".wav") || strstr(entry->d_name, ".WAV")) {
            snprintf(filepath, max_len, "/sdcard/%s", entry->d_name);
            strcpy(s_last_played, filepath);
            closedir(dir);
            ESP_LOGI(TAG, "Selected fallback: %s", filepath);
            return true;
        }
    }

    closedir(dir);
    return false;
}

void storage_delete_all_wav(void)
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

    s_file_counter = 0;
    s_last_played[0] = '\0';
    ESP_LOGI(TAG, "Deleted %d files.", deleted);
}

