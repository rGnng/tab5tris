// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
void vTaskDelay(int);
int xTaskCreatePinnedToCore(void (*)(void*), const char*, int, void*, int, void*, int);
using TaskHandle_t = void*;
