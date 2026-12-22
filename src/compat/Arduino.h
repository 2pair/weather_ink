// Minimal Arduino shims for the native ESP-IDF build.
#pragma once

#include <esp_attr.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define F(str) (str)

#ifndef PROGMEM
#define PROGMEM
#endif