#pragma once
#include "FreeRTOS.h"
typedef struct { int unused; } crash_record_t;
#define CRASH_LOG_QSPI_BASE 0x00310000u
#define CRASH_LOG_SECTORS 2u
#define CRASH_LOG_SECTOR_SIZE 0x1000u
