// Maps the Arduino log macros used throughout src/ onto ESP-IDF's logging.
#pragma once

#include <esp_log.h>

#define log_e(fmt, ...) ESP_LOGE("weather_ink", fmt, ##__VA_ARGS__)
#define log_w(fmt, ...) ESP_LOGW("weather_ink", fmt, ##__VA_ARGS__)
#define log_i(fmt, ...) ESP_LOGI("weather_ink", fmt, ##__VA_ARGS__)
#define log_d(fmt, ...) ESP_LOGD("weather_ink", fmt, ##__VA_ARGS__)
#define log_v(fmt, ...) ESP_LOGV("weather_ink", fmt, ##__VA_ARGS__)