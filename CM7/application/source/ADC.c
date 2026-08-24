/*
 * ADC.c
 *
 * Handling ADCV AD7656 over SPI2
 * ADC runs using Timer3 and DMA, automatically writing to the ADC buffers
 * 
 * Created: 29/8/2019 3:47:36 PM
 *  Author: Sofian.jafar
 */ 

#include "ADC.h"

#include <math.h>
#include <string.h>

#include "spi.h"

#include "application_config.h"
#include "filter.h"
#include "AD7606.h"
#include "regulator.h"
#include "shared_data.h"
#include "isr_profile.h"

/* shared_data.h keeps its own channel count so it does not have to pull in
 * application_config.h. This is where the two are actually tied together. */
_Static_assert(ADC_CHANNELS == SHARED_ADC_CHANNELS,
               "SHARED_ADC_CHANNELS must match ADC_CHANNELS");

/* Orders the sample stores before the index store that publishes them. Spelled
 * out rather than using CMSIS __DMB() to match Common/Src/shared_data.c and
 * CM7/application/source/waveform.c, and to keep the include set light.
 *
 * This replaced a hardware semaphore around the index update. See ADC_data.h
 * for why no lock is needed and why this barrier is. */
#define ADC_PUBLISH_DMB()  __asm volatile ("dmb 0xF" ::: "memory")

// If the order is changed all filter coeffecients need to be changed
#define IIR_ORDER     2
#define IIR_NUMSTAGES (IIR_ORDER/2)
#define IIR_COEFFS_50HZ   {2.4136e-04,  4.8272e-04, 2.4136e-04, 1.9556e+00, -9.5654e-01}
#define IIR_COEFFS_100HZ  {9.4469e-04,  1.8894e-03, 9.4469e-04, 1.9112e+00, -9.1498e-01}
#define IIR_COEFFS_200HZ  {3.6217e-03,  7.2434e-03, 3.6217e-03, 1.8227e+00, -8.3718e-01}
#define IIR_COEFFS_300HZ  {7.8202e-03,  1.5640e-02, 7.8202e-03, 1.7347e+00, -7.6601e-01}
#define IIR_COEFFS_400HZ  {0.013359,    0.026718,   0.013359,   1.647460,   -0.700897}
#define IIR_COEFFS_500HZ  {0.020083,    0.040167,   0.020083,   1.561018,   -0.641352}
#define IIR_COEFFS_600HZ  {0.027860,    0.055720,   0.027860,   1.475480,   -0.586920}
#define IIR_COEFFS_700HZ  {0.036575,    0.073150,   0.036575,   1.390895,   -0.537195}
#define IIR_COEFFS_800HZ  {0.046132,    0.092264,   0.046132,   1.307285,   -0.491812}
#define IIR_COEFFS_900HZ  {0.056448,    0.112897,   0.056448,   1.224652,   -0.450445}
#define IIR_COEFFS_1000HZ {0.067455,    0.134911,   0.067455,   1.142981,   -0.412802}

static float m_biquad_coeffs[5*IIR_NUMSTAGES] = IIR_COEFFS_1000HZ;

volatile arm_biquad_cascade_df2T_instance_f32 iir_inst[ADC_CHANNELS];

// Memory to store ADC readings, must be polaced in DMA accessible memory
static volatile uint32_t  ADC_reading[ADC_CHANNELS] __attribute__((section(".ram_data")));

// must send all 1s in order for AD7606C to stay in ADC mode, must be polaced in DMA accessible memory
uint32_t dummyData[8] __attribute__((section(".ram_data")));

// buff_index and ADC_buff (the CM7<->CM4 shared ADC buffer) are defined in the
// common header so both cores use one identical definition, see ADC_data.h.
#include "ADC_data.h"

static void DMA_SetConfig(DMA_HandleTypeDef *hdma, uint32_t SrcAddress, uint32_t DstAddress, uint32_t DataLength);

/**
  * @brief EXTI line detection callbacks, used for detecting ADC_BUSY going low (ADC Reading Ready)
  * @param GPIO_Pin: Specifies the pins connected EXTI line
  * @retval None
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  // ADC_BUSY stated that the ADC is ready (ADC_BUSY is on PK1 = EXTI line 1)
  if (GPIO_Pin == ADC_BUSY_Pin)
  {
    // ADC is ready to send new converted measurement, read it over SPI2!

    /* Clear EOT/TXTF/SUSP flag of SPI2*/
    __HAL_SPI_CLEAR_EOTFLAG(&hspi2);
    __HAL_SPI_CLEAR_TXTFFLAG(&hspi2);
    __HAL_SPI_CLEAR_SUSPFLAG(&hspi2);
    
    /* Enable SPI2 DMA Transfer Complete interrupts */
    __HAL_DMA_ENABLE_IT(hspi2.hdmarx, DMA_IT_TC);
    __HAL_DMA_ENABLE_IT(hspi2.hdmatx, DMA_IT_TC);
    /* Enable SPI2 DMA Streams */
    ((DMA_Stream_TypeDef *)(hspi2.hdmarx)->Instance)->CR |=  DMA_SxCR_EN;
    ((DMA_Stream_TypeDef *)(hspi2.hdmatx)->Instance)->CR |=  DMA_SxCR_EN;
    
    // Start SPI2 transfer
    SET_BIT(hspi2.Instance->CR1, SPI_CR1_CSTART);
  }
}

// void HAL_SPI_RxCpltCallback(SPI_HandleTypeDef *hspi)
static void ADC_DMA_RX_Complete_Callback(DMA_HandleTypeDef *hdma)
{
    /* ADC Receive completed 
       increment buffer counter in preparation for next ADC reading */
    
    // Everything that touches the shared buffer, bracketed together: this used
    // to be dominated by a spin on a hardware semaphore that CM4 could hold for
    // tens of microseconds inside this priority-1 interrupt.
    ISR_PROFILE_SCOPE(publish_profile);

    for (int16_t i = 0; i < ADC_CHANNELS; i++)
    {
        ADC_buff[buff_index][i] = (int32_t)(ADC_reading[i] << 14) >> 14;
    }

    // Publish the row by advancing the index.
    //
    // No lock. CM7 is the only writer of buff_index and CM4 only ever reads it,
    // a naturally aligned 16-bit object, so that read is single-copy atomic and
    // cannot tear - a mutex between one writer and one atomic reader excludes
    // nothing. The semaphore that used to be here did not protect the sample
    // data either: CM4 reads ADC_buff outside it. See ADC_data.h.
    //
    // The barrier is NOT optional, and is the one thing the semaphore was
    // genuinely providing - by accident, because its register access sat
    // between these two stores. `volatile` orders the compiler, not the M7's
    // store buffer. Without this, CM4 could see an index pointing at a row that
    // is still being written.
    uint16_t next = buff_index + 1u;
    if (next >= ADC_BUFFER_LENGTH)
    {
        next = 0u;
    }

    ADC_PUBLISH_DMB();

    // Single store, so the index never transiently holds an out-of-range value
    // the way an increment-then-wrap does. The same commit-by-publishing-an-
    // index pattern as the control loop -> modulator handoff in pwm.c.
    buff_index = next;

    ISR_PROFILE_SCOPE_END(publish_profile, g_prof_sample_publish);

    // One ADC sample is now in the buffer. Drive the control loop: this runs
    // Regulator_Update() once every M samples (M = SHARED.regulation_divider,
    // set by CM4). Runs here in the DMA-complete ISR context.
    Regulator_OnAdcSample();
}

static void init_SPI_ADC(void)
{    
    
    // initialize ADC buffer
    memset((void *)ADC_buff, 0x00, sizeof(ADC_buff));
    memset((void *)ADC_reading, 0x00, sizeof(ADC_reading));
    
    // Initialize dummyData with all 0xFFFFFFFF
    for (uint16_t i = 0; i < 8; i++) {
      dummyData[i] = 0xFFFFFFFF;
    }
    
    buff_index = 0;

    // initialize filter coefficients from parameters
    for (uint16_t i = 0; i < ADC_CHANNELS; i++)
    {
        iir_inst[i].coeffs = (arm_biquad_Coeffs)IIR_COEFFS_100HZ;
        // TODO: Find a good way to read these from shared memory
        // iir_inst[i].coeffs.b0   = PARS.byName.FILTER_COEFFS[0];
        // iir_inst[i].coeffs.b1   = PARS.byName.FILTER_COEFFS[1];
        // iir_inst[i].coeffs.b2   = PARS.byName.FILTER_COEFFS[2];
        // iir_inst[i].coeffs.a1   = PARS.byName.FILTER_COEFFS[3];
        // iir_inst[i].coeffs.a2   = PARS.byName.FILTER_COEFFS[4];
    }

    // ADC_CONVST (PA8) is driven by HRTIM Timer B as an alternate-function output
    // (configured in HAL_HRTIM_MspPostInit), so there is no GPIO level to set here.
}

typedef struct
{
  __IO uint32_t ISR;   /*!< DMA interrupt status register */
  __IO uint32_t Reserved0;
  __IO uint32_t IFCR;  /*!< DMA interrupt flag clear register */
} DMA_Base_Registers;

static void DMA_SetConfig(DMA_HandleTypeDef *hdma, uint32_t SrcAddress, uint32_t DstAddress, uint32_t DataLength)
{
  /* calculate DMA base and stream number */
  DMA_Base_Registers  *regs_dma  = (DMA_Base_Registers *)hdma->StreamBaseAddress;

  if(IS_DMA_STREAM_INSTANCE(hdma->Instance) != 0U) /* DMA1 or DMA2 instance */
  {
    /* Clear all interrupt flags at correct offset within the register */
    regs_dma->IFCR = 0x3FUL << (hdma->StreamIndex & 0x1FU);

    /* Clear DBM bit */
    ((DMA_Stream_TypeDef *)hdma->Instance)->CR &= (uint32_t)(~DMA_SxCR_DBM);

    /* Configure DMA Stream data length */
    ((DMA_Stream_TypeDef *)hdma->Instance)->NDTR = DataLength;

    /* Peripheral to Memory */
    if((hdma->Init.Direction) == DMA_MEMORY_TO_PERIPH)
    {
      /* Configure DMA Stream destination address */
      ((DMA_Stream_TypeDef *)hdma->Instance)->PAR = DstAddress;

      /* Configure DMA Stream source address */
      ((DMA_Stream_TypeDef *)hdma->Instance)->M0AR = SrcAddress;
    }
    /* Memory to Peripheral */
    else
    {
      /* Configure DMA Stream source address */
      ((DMA_Stream_TypeDef *)hdma->Instance)->PAR = SrcAddress;

      /* Configure DMA Stream destination address */
      ((DMA_Stream_TypeDef *)hdma->Instance)->M0AR = DstAddress;
    }
  }
  else
  {
    /* Nothing To Do */
  }
}


struct ad7606_dev AD7606C;
struct ad7606_init_param AD7606C_param;
void init_SPI(void)
{
  // reset ADC using pin
  HAL_GPIO_WritePin(ADC_RESET_GPIO_Port, ADC_RESET_Pin, 0);
  HAL_GPIO_WritePin(ADC_RESET_GPIO_Port, ADC_RESET_Pin, 1);
  HAL_Delay(1);
  HAL_GPIO_WritePin(ADC_RESET_GPIO_Port, ADC_RESET_Pin, 0);
  
  // setup ADC pparameters
	/** Device ID */
  AD7606C_param.device_id = ID_AD7606C_18;
	/** SPI Handle */
	AD7606C_param.spi_desc = &hspi2;
	/** Oversampling settings */
  AD7606C_param.oversampling.os_pad = 0;
	AD7606C_param.oversampling.os_ratio = AD7606_OSR_4;
	/** Whether the device is running in hardware or software mode */
	AD7606C_param.sw_mode = true;
	/** Configuration register settings */
	AD7606C_param.config.op_mode     = AD7606_NORMAL;
  AD7606C_param.config.dout_format = AD7606_1_DOUT;
  AD7606C_param.config.ext_os_clock = false;
  AD7606C_param.config.status_header = false;
	/** Digital diagnostics register settings */
	AD7606C_param.digital_diag_enable.rom_crc_err_en         = true;
  AD7606C_param.digital_diag_enable.mm_crc_err_en          = false;
  AD7606C_param.digital_diag_enable.int_crc_err_en         = false;
  AD7606C_param.digital_diag_enable.spi_write_err_en       = false;
  AD7606C_param.digital_diag_enable.spi_read_err_en        = false;
  AD7606C_param.digital_diag_enable.busy_stuck_high_err_en = false;
  AD7606C_param.digital_diag_enable.clk_fs_os_counter_en   = false;
  AD7606C_param.digital_diag_enable.interface_check_en     = false;
	/** Channel offset calibration */
	// AD7606C_param.offset_ch[AD7606_MAX_CHANNELS] = ;
	/** Channel phase calibration */
	// AD7606C_param.phase_ch[AD7606_MAX_CHANNELS] = ;
	/** Channel gain calibration */
	// AD7606C_param.gain_ch[AD7606_MAX_CHANNELS] = ;
	/** Channel operating range */
	for (uint16_t i = 0; i < AD7606_MAX_CHANNELS; i++)
  {
    AD7606C_param.range_ch[i].min = -10000;
    AD7606C_param.range_ch[i].max = 10000;
    AD7606C_param.range_ch[i].differential = false;
  }

  // not working yet
  // ad7606_init(&AD7606C, &AD7606C_param);

  // initialize pins and scaling factors for ADC
  init_SPI_ADC();

  HAL_Delay(1);

  /* Configure communication direction : 2Lines */
  SPI_2LINES(&hspi2);

  /* Clear RXDMAEN and TXDMAEN bit */
  CLEAR_BIT(hspi2.Instance->CFG1, SPI_CFG1_RXDMAEN);
  CLEAR_BIT(hspi2.Instance->CFG1, SPI_CFG1_TXDMAEN);

  // Disable all dma streams for configuring
  __HAL_DMA_DISABLE(hspi2.hdmarx);
  __HAL_DMA_DISABLE(hspi2.hdmatx);
  // Make sure SPI2 is disabled before reconfiguring
  CLEAR_BIT(hspi2.Instance->CR1, SPI_CR1_SPE);
  // Set the frame size of SPI transfer
  MODIFY_REG(hspi2.Instance->CR2, SPI_CR2_TSIZE, 8);

  // Configure SPI Tx and Rx DMA streams
  DMA_SetConfig(hspi2.hdmarx, (uint32_t)&hspi2.Instance->RXDR, (uint32_t)ADC_reading, 8);
  DMA_SetConfig(hspi2.hdmatx, (uint32_t)dummyData, (uint32_t)&hspi2.Instance->TXDR, 8);

  hspi2.hdmarx->XferCpltCallback = ADC_DMA_RX_Complete_Callback;
  // Disable all dma interrupts for SPI
  __HAL_DMA_DISABLE_IT(hspi2.hdmarx, ( DMA_IT_TC | DMA_IT_HT | DMA_IT_TE | DMA_IT_FE | DMA_IT_DME ));
  __HAL_DMA_DISABLE_IT(hspi2.hdmatx, ( DMA_IT_TC | DMA_IT_HT | DMA_IT_TE | DMA_IT_FE | DMA_IT_DME ));
  
  // Enable DMA interrupts from SPI
  SET_BIT(hspi2.Instance->CFG1, SPI_CFG1_RXDMAEN);
  SET_BIT(hspi2.Instance->CFG1, SPI_CFG1_TXDMAEN);

  // Enable DMA streams
  __HAL_DMA_ENABLE(hspi2.hdmarx);
  __HAL_DMA_ENABLE(hspi2.hdmatx);

  // Enable SPI2
  SET_BIT(hspi2.Instance->CR1, SPI_CR1_SPE);

  // ADC_CONVST is now generated by HRTIM Timer B (TB2/PA8), phase-locked to the
  // buck PWM and started in PWM_Start() - no TIM1 involved anymore.
  // Enable EXTI interrupt for reading ADC data on the ADC_BUSY signal (PK1 = EXTI1).
  HAL_NVIC_EnableIRQ(EXTI1_IRQn);
}

void  copy_ADC_sample(uint16_t * address)
{
    int32_t buff_end = buff_index - 1;
	if (buff_end < 0 )
    {
        buff_end = ADC_BUFFER_LENGTH - 1;
    }
    
    memcpy(address, (void *)ADC_buff[buff_end], ADC_TOTAL_SAMPLE_LENGTH);
}

float read_ADC(uint32_t channel, int32_t average_samples)
{
    float       validValue      = 0;
    float       sum             = 0;
    float       average         = 0;
    int32_t     buff_end        = buff_index - 1;
    
    
    if (buff_end < 0 )
    {
        buff_end = ADC_BUFFER_LENGTH - 1;
    }

    for(int i = 0; i < average_samples; i++)
    {
        if ((buff_end - i) < 0)
        {
            buff_end = ADC_BUFFER_LENGTH - 1 + i;
        }
        sum += (float) ADC_buff[buff_end - i][channel];
    }
    
    average = sum / average_samples;

    validValue = (average * ADC_BIT_RESOLUTION) ;

    // Compensate offset and gain from the coefficients CM4 publishes in shared
    // memory (CM7 cannot see REGS, which is why they travel through SHARED). The
    // AD7606C's own gain error is around 0.5%, so this is the dominant accuracy
    // term for any ppm-class target - well ahead of ADC resolution or PWM duty
    // quantization.
    //
    // A non-positive gain means "not calibrated yet" - most importantly during the
    // boot window, when the shared block has been zeroed but CM4 has not seeded it.
    // Falling back to unity there matters: a gain of 0 would report every channel
    // as 0 V, and a Vout of 0 winds the regulator's integrator to the duty limit.
    if (channel < SHARED_ADC_CHANNELS)
    {
        float gain = SHARED.adc_gain[channel];
        if (gain > 0.0f)
        {
            validValue = (validValue - SHARED.adc_offset[channel]) * gain;
        }
    }

    return validValue;
}
