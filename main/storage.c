#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"

#include "app_config.h"
#include "storage.h"

static const char *TAG = "STORAGE";

// Internal state
static int s_file_counter = 0;
static char s_last_played[APP_MAX_FILEPATH_LEN] = {0};

static bool is_wav_file(const char *name)
{
    if (!name) {
        return false;
    }

    size_t len = strlen(name);
    if (len < 4) {
        return false;
    }

    const char *ext = name + len - 4;
    return (ext[0] == '.') &&
           (ext[1] == 'w' || ext[1] == 'W') &&
           (ext[2] == 'a' || ext[2] == 'A') &&
           (ext[3] == 'v' || ext[3] == 'V');
}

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
        if (is_wav_file(entry->d_name)) {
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
        if (is_wav_file(entry->d_name)) {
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
            if (is_wav_file(entry->d_name)) {
                if (current == target) {
                    snprintf(filepath, max_len, "/sdcard/%s", entry->d_name);
                    if (count == 1 || strcmp(filepath, s_last_played) != 0) {
                        snprintf(s_last_played, sizeof(s_last_played), "%s", filepath);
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
        if (is_wav_file(entry->d_name)) {
            snprintf(filepath, max_len, "/sdcard/%s", entry->d_name);
            snprintf(s_last_played, sizeof(s_last_played), "%s", filepath);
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

    int deleted = 0;
    char filepath[280];
    bool found = false;

    // Delete outside the readdir() loop to avoid directory-iteration corruption.
    do {
        DIR *dir = opendir("/sdcard");
        struct dirent *entry = NULL;

        if (!dir) {
            ESP_LOGE(TAG, "Failed to open /sdcard");
            return;
        }

        found = false;
        while ((entry = readdir(dir)) != NULL) {
            if (is_wav_file(entry->d_name)) {
                snprintf(filepath, sizeof(filepath), "/sdcard/%s", entry->d_name);
                found = true;
                break;
            }
        }
        closedir(dir);

        if (found) {
            if (remove(filepath) == 0) {
                ESP_LOGI(TAG, "Deleted: %s", filepath);
                deleted++;
            } else {
                ESP_LOGW(TAG, "Failed to delete: %s", filepath);
            }
        }
    } while (found);

    s_file_counter = 0;
    s_last_played[0] = '\0';
    ESP_LOGI(TAG, "Deleted %d files.", deleted);
}
