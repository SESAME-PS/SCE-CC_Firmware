/*
 * application_pins.h
 * 
 * Make sure to move changes from atmel_startr_pins.h here whenever a project is regenerated
 * also make sure to comment or remove that file
 * 
 * Created: 11/1/2018 4:19:30 PM
 *  Author: Sofian.jafar
 */ 


#ifndef APPLICATION_PINS_H_
#define APPLICATION_PINS_H_

#include "main.h"

// SAME70 has 4 pin functions
#define GPIO_PIN_FUNCTION_A 0
#define GPIO_PIN_FUNCTION_B 1
#define GPIO_PIN_FUNCTION_C 2
#define GPIO_PIN_FUNCTION_D 3

// SPI Chip selects
#define DAC1_CS             LED_G_Pin // SPI0_CS0
#define DAC2_CS             LED_G_Pin // SW_CS5
#define DAC3_CS             LED_G_Pin // SPI0_CS1
#define DAC4_CS             LED_G_Pin // SW_CS4
#define ADC_CS              LED_G_Pin // SPI0_CS3

// Power Supply
// The CC board pins of the PS and the external interlock are not assigned
// yet: all of these are LED_G_Pin, which the LED task toggles. While this is
// 0 the Supervisor does not read them and does not check the EXTERNAL and
// PS fault interlocks (spec machine_task, MT4). Set it to 1 only with the
// real pins below.
#define PS_PINS_ASSIGNED   0

#define PS_FLT_MON         LED_G_Pin // CC_IN_01
#define PS_INTERLOCK_MON   LED_G_Pin // CC_IN_02
#define PS_MAINS_MON       LED_G_Pin // CC_IN_03
#define PS_CC_CV_MON       LED_G_Pin // CC_IN_04
#define PS_ON_MON          LED_G_Pin // CC_IN_05
#define PS_OFF_CTRL        LED_G_Pin // CC_OUT_01
#define PS_ON_CTRL         LED_G_Pin // CC_OUT_02
#define PS_INHBT_CTRL      LED_G_Pin // CC_OUT_03
#define PS_REMOTE_CTRL     LED_G_Pin // CC_OUT_04
#define PS_INTERLOCK_CTRL  LED_G_Pin // CC_OUT_05

#define VAC_INTERLOCK       LED_G_Pin //CC_IN_11

#endif /* APPLICATION_PINS_H_ */