/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file   fatfs.c
  * @brief  Code for fatfs applications
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
#include "fatfs.h"

uint8_t retSD;    /* Return value for SD */
char SDPath[4];   /* SD logical drive path */
FATFS SDFatFS;    /* File system object for SD logical drive */
FIL SDFile;       /* File object for SD */

/* USER CODE BEGIN Variables */
#include "rtc_time.h"

/* USER CODE END Variables */

void MX_FATFS_Init(void)
{
  /*## FatFS: Link the SD driver ###########################*/
  retSD = FATFS_LinkDriver(&SD_Driver, SDPath);

  /* USER CODE BEGIN Init */
  /* additional user code for init */

  if(f_mount(&SDFatFS, (TCHAR const*)SDPath, 1) != FR_OK)
	{
		Error_Handler();
	}
  /* USER CODE END Init */
}

/**
  * @brief  Gets Time from RTC
  * @param  None
  * @retval Time in DWORD
  */
DWORD get_fattime(void)
{
  /* USER CODE BEGIN get_fattime */
  /* The RTC time in FAT format (spec rtc_timestamps): UTC, 2 s steps.
   * 0 when the time is not set (TS7). FatFs calls it from a task. */
  const uint32_t now = rtc_time_now_s();
  if (now == 0u)
  {
    return 0;
  }
  rtc_time_parts_t p;
  rtc_time_split(now, &p);
  return ((DWORD)(p.year - 1980u) << 25) | ((DWORD)p.month << 21) | ((DWORD)p.day << 16) |
         ((DWORD)p.hour << 11) | ((DWORD)p.minute << 5) | ((DWORD)(p.second / 2u));
  /* USER CODE END get_fattime */
}

/* USER CODE BEGIN Application */

/* USER CODE END Application */
