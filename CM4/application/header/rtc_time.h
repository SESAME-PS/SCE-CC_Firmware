/*
 * rtc_time.h
 *
 * Real-time clock of the CM4 (spec rtc_enable). The RTC runs from the LSE in
 * bypass mode (external 32.768 kHz oscillator on PC14) and keeps UTC time.
 * CM7 does not use it.
 *
 * Boot: rtc_time_start() turns on the LSE early, rtc_time_init() sets up the
 * RTC before the scheduler. If the LSE does not start, the board runs without
 * the RTC and RTC_STATUS shows the failure: no Error_Handler (open item OI1).
 *
 * rtc_time_get() is the one time function for all users (spec rtc_timestamps).
 */

#ifndef RTC_TIME_H_
#define RTC_TIME_H_

#include <stdbool.h>
#include <stdint.h>

/* RTC_STATUS register bits */
#define RTC_STATUS_RUNNING      (1u << 0)   /* the RTC counts from its clock */
#define RTC_STATUS_LSE          (1u << 1)   /* the RTC clock is the LSE */
#define RTC_STATUS_VALID        (1u << 2)   /* the time was set and was not lost since */
#define RTC_STATUS_LSE_FAILURE  (1u << 3)   /* the LSE did not start, or its clock security system found a stop */

/* Range that the RTC calendar (years 2000-2099) can hold, in UNIX seconds */
#define RTC_TIME_UNIX_MIN       946684800u  /* 2000-01-01 00:00:00 UTC */
#define RTC_TIME_UNIX_MAX       4102444799u /* 2099-12-31 23:59:59 UTC */

/* Boot, after the CM7 release: turn on the LSE (no wait). */
void rtc_time_start(void);

/* Boot, before the scheduler: wait for the LSE (at most LSE_STARTUP_TIMEOUT
 * after rtc_time_start), then set up the RTC. A running RTC keeps its time. */
void rtc_time_init(void);

/* The time now (UTC). Returns true only when the time is valid
 * (RTC_STATUS_VALID). unix_s and ms are written in all cases (0 when the RTC
 * does not run). Either pointer can be NULL. Task context only. */
bool rtc_time_get(uint32_t *unix_s, uint16_t *ms);

/* Set the time (UTC, UNIX seconds, RTC_TIME_UNIX_MIN..RTC_TIME_UNIX_MAX).
 * Returns false when the RTC does not run or the value is out of range. */
bool rtc_time_set(uint32_t unix_s);

/* RTC_STATUS bits now. */
uint32_t rtc_time_status(void);

/* 100 Hz timer: update the registers RTC_TIME and RTC_STATUS. */
void rtc_time_update_registers(void);

/* Console commands RTC:GET and RTC:SET. */
void rtc_time_register_cli(void);

#endif /* RTC_TIME_H_ */
