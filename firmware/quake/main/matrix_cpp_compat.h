#pragma once
#include <algorithm>
using std::min;
#include "esp_timer.h"
static inline uint32_t micros() { return esp_timer_get_time(); }
