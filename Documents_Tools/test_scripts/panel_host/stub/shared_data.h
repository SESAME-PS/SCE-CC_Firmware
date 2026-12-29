#pragma once
#include "FreeRTOS.h"
#include <time.h>
/* The clock of the PC in place of SHARED.rtc_unix_s, or 0 = the clock is not set. */
extern bool m_no_clock;
#define SHARED ((struct { uint32_t rtc_unix_s; }){ m_no_clock ? 0u : (uint32_t)time(NULL) })
