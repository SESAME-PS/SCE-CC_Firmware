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
#include <stdbool.h>
#include <string.h>

#include "spi.h"

#include "application_config.h"
#include "ad7606c.h"
#include "biquad.h"
#include "regulator.h"
#include "shared_data.h"
#include "isr_profile.h"
#include "pwm.h"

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

/* ---------------------------------------------------------------------------
 * The feedback anti-alias filter
 *
 * One second-order Butterworth section per channel, stepped once per ADC sample
 * in the DMA-complete handler below. This is what the voltage loop measures; it
 * replaced a 16-sample boxcar that read_ADC() recomputed over the shared ring on
 * every call. See biquad.h for the module and
 * docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md for why.
 *
 * WHY THERE IS NO `volatile` HERE, when the file around it is full of it
 *   Both arrays are written and read entirely inside DMA1_Stream0_IRQHandler.
 *   The filter is stepped by ADC_DMA_RX_Complete_Callback and read by
 *   read_ADC(), which the regulator only ever calls from Regulator_Update(),
 *   which Regulator_OnAdcSample() dispatches from that same handler. There is no
 *   second context, so there is nothing to order and nothing to protect - the
 *   concurrency argument in ADC_data.h is about ADC_buff, which CM4 reads, and
 *   does not apply to these.
 *
 *   The one exception is ADC_PrimeFilters(), which runs in thread context from
 *   Regulator_Enable(). It masks the ADC interrupt for the few hundred
 *   nanoseconds it takes, for the same reason PWM_ResetModulator() masks the
 *   modulator - see the note there.
 *
 * WHEN THE CORNER IS CHOSEN
 *   The regulator picks it - from the fs/(8M) rule by default, or from the
 *   operator's register when that is set - and hands it here. Two entry points
 *   apply it, and BOTH mask the ADC interrupt while they do:
 *
 *     ADC_PrimeFilters()    once per run, from Regulator_Enable()
 *     ADC_SetFilterCorner() at the 100 Hz housekeeping poll, when it changed
 *
 *   The mask is what makes it safe. Selecting a corner rewrites five
 *   coefficients, and doing that underneath a running interrupt is the handoff
 *   problem ADR 0003 avoided by making the corner a ratio in the first place -
 *   the ratio removed the need to compute them, not the need to install them
 *   atomically. Masking for a few hundred nanoseconds is the whole answer, and
 *   it costs the per-sample path nothing: there is no branch in the interrupt.
 *
 *   init_SPI_ADC() loads the default so the filter is sane from boot, before the
 *   regulator has ever been enabled.
 *
 * WHY m_filtered_counts IS NAMED FOR COUNTS
 *   It holds filtered RAW COUNTS. read_ADC() applies the scaling and CM4's
 *   calibration on the way out. That distinction is load-bearing - see the
 *   comment on the step in the interrupt - so it is in the name.
 * ---------------------------------------------------------------------------*/
static biquad_t        m_filter[ADC_CHANNELS];
static float           m_filtered_counts[ADC_CHANNELS];
static biquad_corner_t m_filter_corner = BIQUAD_CORNER_DEFAULT;

/*
 * Per-channel decoding and scaling, from the range each channel is ACTUALLY
 * converting at. Written only by configure_AD7606C(), which runs before the BUSY
 * interrupt is enabled; read by the DMA-complete ISR and read_ADC(). The
 * initial values are the chip's reset state (+/-10 V, two's complement), which
 * is also what is left in force if configuring fails.
 *
 * m_sign_bit is used as counts = (raw ^ m) - m: the 18-bit sign bit for bipolar
 * and differential ranges (sign extension), 0 for unipolar ranges (straight
 * binary passes through). Branch-free, so every channel costs the same in the
 * interrupt whatever its range.
 */
static uint32_t m_sign_bit[ADC_CHANNELS] = {
    1u << 17, 1u << 17, 1u << 17, 1u << 17, 1u << 17, 1u << 17, 1u << 17, 1u << 17 };
static float    m_volts_per_lsb[ADC_CHANNELS] = {
    20.0f / 262144.0f, 20.0f / 262144.0f, 20.0f / 262144.0f, 20.0f / 262144.0f,
    20.0f / 262144.0f, 20.0f / 262144.0f, 20.0f / 262144.0f, 20.0f / 262144.0f };

_Static_assert(ADC_CHANNELS == AD7606C_CHANNELS, "ADC_CHANNELS must match the AD7606C");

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

    // The row being filled, read once. It is also the row the filter reads back
    // below, after this row has been published.
    const uint16_t row = buff_index;

    // Decode each channel by its range: sign-extend two's complement for the
    // bipolar/differential ranges, pass straight binary through for unipolar
    // ones. Branch-free - see m_sign_bit.
    for (int16_t i = 0; i < ADC_CHANNELS; i++)
    {
        const uint32_t raw = ADC_reading[i] & AD7606C_CODE_MASK;
        const uint32_t m   = m_sign_bit[i];
        ADC_buff[row][i] = (int32_t)(raw ^ m) - (int32_t)m;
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

    // Anti-alias the feedback, one section per channel, one sample at a time.
    //
    // AFTER the publish above, deliberately. The raw ring's publication has
    // ordering guarantees to CM4 and is profiled as its own site; interleaving
    // new work into it would blur both. Nothing here touches shared memory.
    //
    // On all ADC_CHANNELS rather than only the regulator's two: eight channels
    // cost 148 instructions and two cost about 40, against a 588-cycle handler
    // and a 64,000-cycle deadline, so a per-channel enable would buy a branch in
    // the interrupt and a configuration surface for nothing measurable.
    //
    // Raw counts in, filtered counts out - the gain and offset calibration stays
    // in read_ADC(). Filtering calibrated volts would let a coefficient CM4
    // publishes step the filter's state, which is a transient injected into the
    // feedback by a housekeeping write.
    //
    // The sign-extended row is read back out of ADC_buff rather than carried in
    // locals from the publish loop above. That is eight volatile loads, and they
    // are deliberate: keeping the values live across the barrier would put eight
    // more registers in flight through the publication and blur the boundary
    // between the two profiled sites. The loads are inside the 148 instructions
    // this loop is budgeted at.
    ISR_PROFILE_SCOPE(filter_profile);

    for (int16_t i = 0; i < ADC_CHANNELS; i++)
    {
        m_filtered_counts[i] = biquad_step(&m_filter[i], (float)ADC_buff[row][i]);
    }

    ISR_PROFILE_SCOPE_END(filter_profile, g_prof_adc_filter);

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

    // Load the feedback filters with the corner the DEFAULT regulation divider
    // pairs with - the F_ADC/32 entry at the default M of 4, 234.4 Hz at the
    // default sample rate. The regulator installs the corner actually wanted as
    // soon as it runs; this is only so the filter is sane from boot, before that
    // has ever happened.
    //
    // Zeroed state, not primed: the ADC has not converted anything yet, so there
    // is nothing to prime from.
    m_filter_corner = biquad_corner_for_regulation_divider(REGULATION_DIVIDER_DEFAULT);

    for (uint16_t i = 0; i < ADC_CHANNELS; i++)
    {
        biquad_init(&m_filter[i], m_filter_corner);
        m_filtered_counts[i] = 0.0f;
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


/*
 * Program the AD7606C from the settings CM4 placed in shared memory, and
 * publish what happened.
 *
 * If a parameter is out of range, the compiled defaults are programmed instead
 * and the status says INVALID_SETTINGS with the offending register in detail -
 * the chip always ends up in a known, verified state rather than whatever a bad
 * parameter would have made it.
 *
 * Runs before the BUSY interrupt and CONVST are enabled, which is what makes
 * both the register access and the update of the decode tables above safe -
 * see ad7606c.h. If configuring fails outright the chip is left in its reset
 * state and acquisition still starts; the result is visible to the operator
 * rather than stopping the controller.
 */
static void configure_AD7606C(void)
{
  static const ad7606c_settings_t defaults = AD7606C_SETTINGS_DEFAULT;

  ad7606c_settings_t requested = SHARED.adc_settings;   // one copy, then never re-read
  const ad7606c_settings_t *applied = &requested;
  uint32_t status;
  uint32_t detail;

  ad7606c_result_t r = ad7606c_configure(&hspi2, &requested);

  if (r.status == ad7606c_status_INVALID_SETTINGS)
  {
    // Nothing was written. Program the defaults, but keep reporting why.
    detail  = r.detail;
    applied = &defaults;
    r       = ad7606c_configure(&hspi2, &defaults);
    status  = (r.status == ad7606c_status_OK) ? (uint32_t)ad7606c_status_INVALID_SETTINGS
                                              : (uint32_t)r.status;
    if (r.status != ad7606c_status_OK)
    {
      detail = r.detail;
    }
  }
  else
  {
    status = (uint32_t)r.status;
    detail = r.detail;
  }

  // The chip only runs `applied` if one of the passes verified. Otherwise -
  // ID mismatch, SPI failure, or a register that would not read back - treat it
  // as being in its reset state. After a failure part-way through the writes
  // that is not guaranteed, but the status already says the configuration
  // cannot be relied on.
  const bool verified = (r.status == ad7606c_status_OK);

  for (uint32_t ch = 0; ch < ADC_CHANNELS; ch++)
  {
    uint32_t range = verified ? applied->range[ch] : AD7606C_RANGE_RESET;

    m_sign_bit[ch]              = ad7606c_sign_bit(range);
    m_volts_per_lsb[ch]         = ad7606c_volts_per_lsb(range);
    SHARED.adc_range_applied[ch] = range;
  }

  SHARED.adc_config_detail    = detail;
  SHARED.adc_id               = r.id;
  SHARED.adc_status_reg       = r.status_reg;
  SHARED.adc_digital_diag_err = r.digital_diag_err;
  SHARED.adc_open_detected    = r.open_detected;
  SHARED.adc_ov_err           = r.ov_err;
  SHARED.adc_uv_err           = r.uv_err;
  SHARED.adc_config_status    = status;

  // Announce the pass: everything above must be visible to CM4 before the new
  // count is, since CM4 rebuilds its scale table from adc_range_applied the
  // moment it sees the count change.
  ADC_PUBLISH_DMB();
  SHARED.adc_config_count = SHARED.adc_config_count + 1u;
}

/*
 * Arm SPI2 and its DMA streams for 18-bit conversion reads, and enable the BUSY
 * interrupt that starts each read. Used at boot and after every runtime
 * reconfiguration, because register access (ad7606c_configure) re-initialises
 * SPI2 through HAL and leaves the DMA requests disabled.
 */
static void ADC_StartStreaming(void)
{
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

  // ADC_CONVST is generated by HRTIM Timer B (TB2/PA8), phase-locked to the
  // buck PWM. Enable EXTI interrupt for reading ADC data on the ADC_BUSY signal
  // (PK1 = EXTI1).
  HAL_NVIC_EnableIRQ(EXTI1_IRQn);
}

/* The last adc_config_request value acted on. See ADC_ServiceConfigRequest(). */
static uint32_t m_config_request_handled = 0u;

void init_SPI(void)
{
  // No reset here. The AD7606C's RESET pin is ADC_RST on the ANA board's
  // TCA9555, which CM4 owns; CM4 pulses it in ana_board_init() before it
  // releases this core, so the chip is already fresh from a full reset. PG7
  // (ADC_RESET) is not the chip's reset on this board and is left idle.
  configure_AD7606C();

  // Anything CM4 queued before boot is covered by the pass above.
  m_config_request_handled  = SHARED.adc_config_request;
  SHARED.adc_config_handled = m_config_request_handled;

  // initialize pins and scaling factors for ADC
  init_SPI_ADC();

  HAL_Delay(1);

  ADC_StartStreaming();
}

void ADC_ServiceConfigRequest(void)
{
  const uint32_t request = SHARED.adc_config_request;

  if (request == m_config_request_handled)
  {
    return;
  }

  // The request is published after the settings (CM4 issues a barrier between
  // them); this pairs with it, so the copy configure_AD7606C() takes is the one
  // the request belongs to.
  ADC_PUBLISH_DMB();

  // 1. Pause the loop. Regulator_Disable() turns the buck outputs off first
  //    thing, so nothing is driven while the measurement is unavailable.
  const bool was_regulating = Regulator_IsEnabled();
  if (was_regulating)
  {
    Regulator_Disable();
  }

  // 2. Stop conversions. CONVST stops (Timer B keeps counting, so the phase lock
  //    to the PWM is kept), then wait out any conversion and readout already in
  //    flight - tens of microseconds even at the highest oversampling - before
  //    taking the BUSY interrupt away from it.
  PWM_StopConvst();
  HAL_Delay(1);
  HAL_NVIC_DisableIRQ(EXTI1_IRQn);

  // 3. Program and verify the chip. Publishes the result and bumps
  //    adc_config_count, which is what makes CM4 rebuild its scale table.
  configure_AD7606C();

  // 4. Restart acquisition and let a few samples at the new settings arrive -
  //    two milliseconds is several samples even at the slowest F_ADC - so that
  //    whatever is primed next is primed on a real measurement.
  ADC_StartStreaming();
  PWM_StartConvst();
  HAL_Delay(2);

  // 5. Resume. Regulator_Enable() primes the feedback filters itself; when the
  //    loop was not running, prime them here, since a range change makes the
  //    filtered counts from before it meaningless.
  if (was_regulating)
  {
    Regulator_Enable();
  }
  else
  {
    ADC_PrimeFilters(m_filter_corner);
  }

  m_config_request_handled  = request;
  SHARED.adc_config_handled = request;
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

int32_t read_ADC_raw_count(uint32_t channel)
{
    // The newest COMPLETE row is the one before the write index - see ADC_data.h.
    int32_t buff_end = buff_index - 1;

    if (buff_end < 0)
    {
        buff_end = ADC_BUFFER_LENGTH - 1;
    }

    return ADC_buff[buff_end][channel];
}

biquad_corner_t ADC_FilterCorner(void)
{
    return m_filter_corner;
}

void ADC_SetFilterCorner(biquad_corner_t corner)
{
    // Nothing to do is the overwhelmingly common case - this is called at 100 Hz
    // and the corner changes when an operator types. Bail before the mask, so
    // the steady state costs one comparison and no interrupt latency at all.
    if (corner == m_filter_corner)
    {
        return;
    }

    HAL_NVIC_DisableIRQ(DMA1_Stream0_IRQn);

    // Re-prime each section from its OWN CURRENT OUTPUT rather than from the
    // newest raw sample. That is what makes the change bump-free: the next
    // filtered value is the one the loop just read, and only the rate at which
    // it moves from there changes. Priming from the raw sample instead would
    // step the feedback by whatever the filter was currently attenuating, which
    // on a live loop is a disturbance the operator did not ask for.
    for (uint16_t i = 0; i < ADC_CHANNELS; i++)
    {
        biquad_init(&m_filter[i], corner);
        biquad_prime(&m_filter[i], m_filtered_counts[i]);
    }

    m_filter_corner = corner;

    HAL_NVIC_EnableIRQ(DMA1_Stream0_IRQn);
}

void ADC_PrimeFilters(biquad_corner_t corner)
{
    // The ADC interrupt has been running since PWM_Start() - it does not wait for
    // the regulator - so it owns m_filter and m_filtered_counts while it is enabled.
    // Mask it rather than prime underneath it: priming writes two state words per
    // channel, and a sample landing between them leaves the section holding one
    // primed word and one stepped one. That is neither the old state nor the new
    // one, and for a section starting from rest the resulting first output is off
    // by (b2 + a2)*x - three quarters of the reading. It is exactly the transient
    // priming exists to avoid, arriving by a different route.
    //
    // Same hazard and same remedy as PWM_ResetModulator(), which masks the
    // modulator interrupt for the same reason. This is why it is a critical
    // section and not a comment about m_enabled: what makes the race is the ISR
    // WRITING this state, not the loop reading it.
    //
    // Disabling at the NVIC leaves the pending bit set, so a conversion that
    // completes while this runs is delayed by the few hundred nanoseconds it
    // takes, not lost - which matters, because dropping it would also drop a row
    // from the ring CM4 reads. The next CONVST is 133 us away at the default
    // sample rate. CMSIS's NVIC disable carries its own DSB/ISB, so the mask is
    // in force before the first store below.
    HAL_NVIC_DisableIRQ(DMA1_Stream0_IRQn);

    // Install the corner under the same mask. biquad_init() zeroes the state and
    // the prime below fills it, so this is a clean start rather than the
    // continuity ADC_SetFilterCorner() provides - which is right here, because
    // the loop has not read anything yet.
    m_filter_corner = corner;

    for (uint16_t i = 0; i < ADC_CHANNELS; i++)
    {
        float newest = (float)read_ADC_raw_count(i);

        biquad_init(&m_filter[i], corner);
        biquad_prime(&m_filter[i], newest);
        m_filtered_counts[i] = newest;
    }

    HAL_NVIC_EnableIRQ(DMA1_Stream0_IRQn);
}

float read_ADC(uint32_t channel)
{
    // The anti-alias filtered count for this channel, stepped once per ADC
    // sample in ADC_DMA_RX_Complete_Callback. No averaging here: the filtering
    // is a property of the measurement now, not an argument the caller passes,
    // so two callers cannot disagree about what "the measurement" is.
    // Scaled by the range this channel is actually converting at.
    float validValue = m_filtered_counts[channel] * m_volts_per_lsb[channel];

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
