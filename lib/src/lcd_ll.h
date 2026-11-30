/**
 * @file    lcd_ll.h
 * @author  Anton Tchekov
 * @version 0.1
 * @date    2023-09-25
 * @brief   LCD low-level interface
 */

#ifndef __LCD_LL_H__
#define __LCD_LL_H__

#include "stm32f4xx_hal.h"

#define LCD_RST_PORT      GPIOF
#define LCD_RST         12

#define LCD_DC_PORT       GPIOF
#define LCD_DC          13

#define LCD_CS_PORT       GPIOD
#define LCD_CS          14

static inline void lcd_rst_0(void)
{
	LCD_RST_PORT->BSRR = (1 << (LCD_RST + 16));
}

static inline void lcd_rst_1(void)
{
	LCD_RST_PORT->BSRR = (1 << LCD_RST);
}

static inline void lcd_dc_0(void)
{
	LCD_DC_PORT->BSRR = (1 << (LCD_DC + 16));
	__asm("nop"); __asm("nop");
}

static inline void lcd_dc_1(void)
{
	LCD_DC_PORT->BSRR = (1 << LCD_DC);
	__asm("nop"); __asm("nop");
}

static inline void lcd_cs_0(void)
{
	LCD_CS_PORT->BSRR = (1 << (LCD_CS + 16));
	__asm("nop");
}

static inline void lcd_cs_1(void)
{
	LCD_CS_PORT->BSRR = (1 << LCD_CS);
	__asm("nop");
}

#endif /* __LCD_LL_H__ */
