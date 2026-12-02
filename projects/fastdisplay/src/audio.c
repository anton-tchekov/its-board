#include "audio.h"
#include "stm32f4xx_hal.h"
#include <string.h>

static uint8_t audio_buf[2][AUDIO_SIZE];
static int cur_buf = 0;

void dac_dma_init(void)
{
	// Enable GPIOA, DAC, DMA1 and TIM6 clocks
	RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_DMA1EN;
	RCC->APB1ENR |= RCC_APB1ENR_DACEN | RCC_APB1ENR_TIM6EN;

	// PA4 analog mode
	GPIOA->MODER |= (3 << 8);

	// DAC channel 1: TIM6 trigger, DMA enabled
	DAC->CR = (1 << 2) | (1 << 12) | 1;

	// TIM6: 48 kHz (90 MHz / 1875)
	TIM6->PSC = 0;
	TIM6->ARR = 1874;
	TIM6->CR2 = (2 << 4); // TRGO = update event
	TIM6->EGR = TIM_EGR_UG;
	TIM6->SR = 0;

	// DMA1 Stream 5, Channel 7
	DMA1_Stream5->CR = 0;
	while(DMA1_Stream5->CR & DMA_SxCR_EN) {}

	DMA1->HIFCR = 0x0F400000;

	DMA1_Stream5->PAR = (uint32_t)&DAC->DHR8R1;
	DMA1_Stream5->M0AR = (uint32_t)audio_buf[1];
	DMA1_Stream5->NDTR = AUDIO_SIZE;

	DMA1_Stream5->CR =
		(7 << DMA_SxCR_CHSEL_Pos) |
		(2 << DMA_SxCR_PL_Pos) |
		DMA_SxCR_MINC |
		DMA_SxCR_CIRC |
		(1 << DMA_SxCR_DIR_Pos);

	// Enable DMA and DAC
	DMA1_Stream5->CR |= DMA_SxCR_EN;
	DAC->CR |= (1 << 0);

	// Start sampling timer
	TIM6->CR1 |= TIM_CR1_CEN;
}

void dac_play_buffer(uint8_t *buffer, uint16_t length)
{
	DMA1_Stream5->CR &= ~DMA_SxCR_EN;
	while(DMA1_Stream5->CR & DMA_SxCR_EN) {}
	DMA1->HIFCR = 0x0F400000;
	DMA1_Stream5->M0AR = (uint32_t)buffer;
	DMA1_Stream5->NDTR = length;
	DMA1_Stream5->CR |= DMA_SxCR_EN;
}

void dac_play_silence(void)
{
	memset(audio_buf[cur_buf], 127, AUDIO_SIZE);
	dac_play_buffer(audio_buf[cur_buf], AUDIO_SIZE);
	cur_buf = !cur_buf;
}

void audio_load(uint8_t *buf)
{
	memcpy(audio_buf[cur_buf], buf, AUDIO_SIZE);
}

void audio_swap(void)
{
	dac_play_buffer(audio_buf[cur_buf], AUDIO_SIZE);
	cur_buf = !cur_buf;
}
