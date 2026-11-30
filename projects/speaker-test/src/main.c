/**
 * @file    main.c
 * @author  Anton Tchekov
 * @version 0.1
 * @date    2023-07-21
 * @brief   Template Project
 */

#include "init.h"
#include "timer.h"
#include "delay.h"
#include "lcd.h"

#define TIMER_FREQUENCY  90000000UL
#define ISR_FREQUENCY       48000UL

void PWM_Init(void)
{
	// Enable GPIOE clock
	RCC->AHB1ENR |= RCC_AHB1ENR_GPIOEEN;

	// Enable TIM9 clock (APB2)
	RCC->APB2ENR |= RCC_APB2ENR_TIM9EN;

	// PE5 alternate function mode
	GPIOE->MODER &= ~(3U << (5 * 2));
	GPIOE->MODER |=  (2U << (5 * 2));

	// PE5 = AF3 (TIM9_CH1)
	GPIOE->AFR[0] &= ~(0xFU << (5 * 4));
	GPIOE->AFR[0] |=  (3U << (5 * 4));

	// Configure TIM9
	TIM9->CR1 = 0;

	// 90 MHz / 9 = 10 MHz
	TIM9->PSC = 8;

	// 8-bit resolution
	TIM9->ARR = 255;

	// PWM mode 1, channel 1
	TIM9->CCMR1 &= ~(7U << 4);
	TIM9->CCMR1 |=  (6U << 4);

	// Enable preload
	TIM9->CCMR1 |= (1U << 3);

	// Enable channel 1 output
	TIM9->CCER |= (1U << 0);

	// Initial duty cycle: 50%
	TIM9->CCR1 = 128;

	// Auto-reload preload
	TIM9->CR1 |= (1U << 7);

	// Generate update event
	TIM9->EGR = 1U;

	// Start timer
	TIM9->CR1 |= (1U << 0);
}

static void PWM_SetDuty(uint8_t duty)
{
	TIM9->CCR1 = duty;
}

void TIM2_Init_48kHz(void)
{
	// Enable TIM2 peripheral clock (APB1)
	RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;

	// Ensure peripheral clock is active
	(void)RCC->APB1ENR;

	// Stop timer
	TIM2->CR1 = 0;

	// Prescaler: divide by 1
	TIM2->PSC = 0;

	// Auto-reload: 90 MHz / 48 kHz = 1875
	TIM2->ARR = (TIMER_FREQUENCY / ISR_FREQUENCY) - 1;

	// Counter starts at zero
	TIM2->CNT = 0;

	// Generate update event to load prescaler
	TIM2->EGR = TIM_EGR_UG;

	// Clear pending update flag
	TIM2->SR = 0;

	// Enable update interrupt
	TIM2->DIER |= TIM_DIER_UIE;

	// Enable TIM2 interrupt in NVIC
	NVIC_SetPriority(TIM2_IRQn, 1);
	NVIC_EnableIRQ(TIM2_IRQn);

	// Enable timer
	TIM2->CR1 |= TIM_CR1_CEN;
}

// TIM2 interrupt handler
void TIM2_IRQHandler(void)
{
	if(TIM2->SR & TIM_SR_UIF)
	{
		// Clear interrupt flag
		TIM2->SR &= ~TIM_SR_UIF;


	}
}

/**
 * @brief Main function
 * @return Unreachable
 */
int main(void)
{
	its_board_init();
	timer_init();
	lcd_init(COLOR_BLACK);

	PWM_Init();
	TIM2_Init_48kHz();
	for(;;)
	{
		for(int i = 0; i < 255; ++i)
		{
			PWM_SetDuty(i);
			delay_us(22);
		}

		for(int i = 255; i >= 0; --i)
		{
			PWM_SetDuty(i);
			delay_us(22);
		}
	}

	return 0;
}
