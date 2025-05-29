/*
 * ADC.h
 *
 * Handling ADCV AD7656 over SPI2
 * ADC runs using Timer3 and DMA, automatically writing to the ADC buffers
 * 
 * Created: 29/8/2019 3:47:36 PM
 *  Author: Sofian.jafar
 */ 

#ifndef ADC_H_
#define ADC_H_

// enable callbacks for SPI
//#ifdef USE_HAL_SPI_REGISTER_CALLBACKS
//	#undef USE_HAL_SPI_REGISTER_CALLBACKS
//#endif
//#define USE_HAL_SPI_REGISTER_CALLBACKS 1;

#include "main.h"
#include "tim.h"

void  init_SPI(void);

void  copy_ADC_sample(uint16_t * address);

float read_ADC(uint32_t channel, int32_t average_samples);

void  calibrate_ADC(void);

void  copy_calibration(void);

#endif /* ADC_H_ */
