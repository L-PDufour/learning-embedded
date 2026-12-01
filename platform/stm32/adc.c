#include "adc.h"
void adc_init(void) {
  RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOCEN;
  GPIOC->MODER |= (3U << 6);
  GPIOA->MODER |= (3U << 2) | (3U << 4) | (3U << 6);

  RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;

  ADC1->SQR1 = 0;
  ADC1->SMPR2 = (4U << 3) | (4U << 6) | (4U << 9);
  ADC1->CR2 |= ADC_CR2_ADON;
}

uint32_t adc_read(uint8_t channel) {

  ADC1->SQR3 = channel;
  ADC1->CR2 |= ADC_CR2_SWSTART;
  /*Wait for conversion to be complete*/
  while (!(ADC1->SR & ADC_SR_EOC)) {
  }
  /*Read converted value*/
  return (ADC1->DR);
}
