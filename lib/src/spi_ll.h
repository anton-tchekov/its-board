/**
 * @file    spi_ll.h
 * @author  Anton Tchekov
 * @version 0.1
 * @date    2023-09-25
 * @brief   SPI low-level interface
 */

#ifndef __SPI_LL_H__
#define __SPI_LL_H__

#include "stm32f4xx_hal.h"

void spi_ll_init(void);

static inline int spi_ll_xchg(int val)
{
	while(!(SPI1->SR & SPI_SR_TXE)) {}
	SPI1->DR = val;
	while(!(SPI1->SR & SPI_SR_RXNE)) {}
	while(SPI1->SR & SPI_SR_BSY) {}
	return SPI1->DR;
}

static inline void spi_45mhz(void)
{
	SPI1->CR1 &= ~SPI_CR1_SPE;

	SPI1->CR1 =
		SPI_CR1_MSTR |
		SPI_CR1_SSM |
		SPI_CR1_SSI |
		(SPI_BAUDRATEPRESCALER_2 & SPI_CR1_BR_Msk);

	SPI1->CR1 |= SPI_CR1_SPE;
}

static inline void spi_22mhz(void)
{
	SPI1->CR1 &= ~SPI_CR1_SPE;

	SPI1->CR1 =
		SPI_CR1_MSTR |
		SPI_CR1_SSM |
		SPI_CR1_SSI |
		(SPI_BAUDRATEPRESCALER_4 & SPI_CR1_BR_Msk);

	SPI1->CR1 |= SPI_CR1_SPE;
}

void spi_ll_fast(void);
void spi_ll_slow(void);

#endif /* __SPI_LL_H__ */
