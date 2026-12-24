/*
 * adc_stream.h
 *
 * The ADC sample store (Common/header/adc_store.h) as source 1 of the
 * datastream stream (dsStream.h, UDP port DS_STREAM_PORT).
 * Spec: Documents_Tools/specs/Pending/udp_streaming/udp_streaming.md, section 6.
 */

#ifndef ADC_STREAM_H_
#define ADC_STREAM_H_

#define ADC_STREAM_SOURCE_ID    1u      /* source id of the ADC on the stream port */

/* Register the ADC source and enable the HSEM 2 interrupt (one wake for each
 * block). Call it before dsStreamTaskCreate(). */
void adc_stream_init(void);

#endif /* ADC_STREAM_H_ */
