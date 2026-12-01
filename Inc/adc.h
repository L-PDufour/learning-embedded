#ifndef ADC_H__
#define ADC_H__
#include "stm32f4xx.h"
#include <stdint.h>
#define CHANNEL_RES 1U
#define CHANNEL_CUT 2U
#define CHANNEL_VOL 3U
#define CHANNEL_TEMPO 13U
void adc_init(void);
uint32_t adc_read(uint8_t channel);
#endif
