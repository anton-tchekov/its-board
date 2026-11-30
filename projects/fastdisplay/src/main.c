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
#include "font.h"
#include "sd.h"
#include "fonts/Terminus16.h"
#include "fonts/Terminus16_Bold.h"
#include "panic.h"
#include "spi_ll.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <stdbool.h>

#define TIMER_FREQUENCY  90000000UL
#define ISR_FREQUENCY       48000UL

#define FPS              8

#define LCD_CHAR_WIDTH  60
#define CHAR_W           8

#define FRAME_BLOCKS   163

#define AUDIO_SIZE    6000

#define OFFSET_AUDIO      (512 + 320 * 240)
#define OFFSET_SUBS       (OFFSET_AUDIO + AUDIO_SIZE)

#define SUB_ROWS         2
#define SUB_COLS        58

#define MAX_ENTRIES     64
#define INDEX_BLOCKS      ((MAX_ENTRIES * sizeof(IndexEntry)) / 512)

#define FILES_PER_PAGE  20
#define DEBOUNCE_MS     10
#define NAME_WIDTH      56

#define LIST_X           0
#define LIST_Y           0
#define LINE_HEIGHT     16

#define BUTTON_ENTER_PIN 0
#define BUTTON_DOWN_PIN  1
#define BUTTON_UP_PIN    2

#define BUTTON_PLAY_PIN  0
#define BUTTON_FWD_PIN   2
#define BUTTON_BWD_PIN   4
#define BUTTON_EXIT_PIN  7

#define SKIP_SECONDS    30
#define PLAYER_SKIP       (FRAME_BLOCKS * FPS * SKIP_SECONDS)

enum
{
	MODE_PLAYER,
	MODE_INDEX
};

typedef struct
{
	uint32_t start;
	uint32_t end;
	char name[56];
} IndexEntry;

typedef struct
{
	bool stable_pressed;
	bool candidate_pressed;
	uint32_t candidate_since;
} ButtonState;

static int log_y = 5;
static IndexEntry file_index[64];
static int num_entries;

static uint8_t frame[FRAME_BLOCKS * 512];
static uint8_t subtitle_old[SUB_COLS * SUB_ROWS];

static ButtonState buttons[3];
static int selected_index = 0;

static int mode = MODE_INDEX;
static uint32_t player_end = 0;
static uint32_t player_cur = 0;
static uint32_t player_start = 0;
static int old_px = 0;

#define NO_BUFFER -1

static uint8_t player_buf[2 * AUDIO_SIZE];
static int player_buf_idx = 0;
static volatile int player_swap_flag;
static volatile int player_read_offset, player_write_offset;

static void log(const char *buf)
{
	if(log_y >= 280)
	{
		log_y = 5;
	}

	font_str(5, log_y, buf, COLOR_WHITE, COLOR_BLACK, Terminus16);
	log_y += 20;
}

static void sd_info_print(SD *sd)
{
	char buf[64];

	sprintf(buf, "Card Type        : %s",
		sd->CardType & SD_HC ? "SDHC" : "SD");
	log(buf);

	sprintf(buf, "Manufacturer ID  : %02x",
		sd->Manufacturer);
	log(buf);

	sprintf(buf, "OEM              : %s",
		sd->OEM);
	log(buf);

	sprintf(buf, "Product Name     : %s",
		sd->ProductName);
	log(buf);

	sprintf(buf, "Revision         : %c.%c",
		(sd->Revision >> 4) + '0', (sd->Revision & 0x0F) + '0');
	log(buf);

	sprintf(buf, "Serial Number    : 0x%08x",
		sd->Serial);
	log(buf);

	sprintf(buf, "Manufacture Date : %02d-%d",
		sd->ManufacturingMonth, 2000 + sd->ManufacturingYear);
	log(buf);

	sprintf(buf, "Capacity         : %u blocks",
		sd->Capacity);
	log(buf);
}

static bool check_btn(uint32_t idr, uint32_t last_idr, uint32_t pin)
{
	return (idr & (1 << pin)) == 0 && (last_idr & (1 << pin));
}

static bool button_pressed(uint32_t idr, uint32_t pin)
{
	return (idr & (1 << pin)) == 0;
}

static bool button_pressed_edge(uint32_t button, bool raw_pressed, uint32_t now_ms)
{
	ButtonState *s = &buttons[button];
	if(raw_pressed != s->candidate_pressed)
	{
		s->candidate_pressed = raw_pressed;
		s->candidate_since = now_ms;
	}

	if((s->candidate_pressed != s->stable_pressed) &&
		((uint32_t)(now_ms - s->candidate_since) >= DEBOUNCE_MS))
	{
		s->stable_pressed = s->candidate_pressed;
		return s->stable_pressed;
	}

	return false;
}

static void draw_row(int row, int entry_index)
{
	int i = 0;
	int y = LIST_Y + row * LINE_HEIGHT;
	if(entry_index >= 0 && entry_index < num_entries)
	{
		int fg = COLOR_WHITE;
		const Font *font = Terminus16;
		if(entry_index == selected_index)
		{
			fg = COLOR_RED;
			font = Terminus16_Bold;
		}

		char *s = file_index[entry_index].name;
		for(; s[i]; ++i)
		{
			font_char(i * CHAR_W, y, s[i], fg, COLOR_BLACK, font);
		}
	}

	for(; i < LCD_CHAR_WIDTH; ++i)
	{
		font_char(i * CHAR_W, y, ' ', COLOR_WHITE, COLOR_BLACK, Terminus16);
	}
}

static int page_start(void)
{
	return (selected_index / FILES_PER_PAGE) * FILES_PER_PAGE;
}

static void draw_current_page(void)
{
	int start = page_start();
	for(int row = 0; row < FILES_PER_PAGE; ++row)
	{
		draw_row(row, start + row);
	}
}

static void file_selector_update(uint32_t now_ms)
{
	uint32_t idr = GPIOF->IDR;
	bool enter_pressed = button_pressed_edge(
		BUTTON_ENTER_PIN, button_pressed(idr, BUTTON_ENTER_PIN), now_ms);
	bool down_pressed = button_pressed_edge(
		BUTTON_DOWN_PIN, button_pressed(idr, BUTTON_DOWN_PIN), now_ms);
	bool up_pressed = button_pressed_edge(
		BUTTON_UP_PIN, button_pressed(idr, BUTTON_UP_PIN), now_ms);

	if(num_entries <= 0)
	{
		selected_index = 0;
		return;
	}

	if(selected_index >= num_entries)
	{
		selected_index = num_entries - 1;
	}

	int old_index = selected_index;
	int old_page = page_start();

	if(enter_pressed)
	{
		GPIOE->BSRR = 1;
		lcd_clear(COLOR_BLACK);
		GPIOE->BSRR = 2;
		font_str(16, 16, file_index[selected_index].name, COLOR_WHITE, COLOR_BLACK, Terminus16_Bold);
		GPIOE->BSRR = 3;
		mode = MODE_PLAYER;
		player_start = file_index[selected_index].start;
		player_cur = player_start;
		player_end = file_index[selected_index].end;
		old_px = 0;
		GPIOE->BSRR = 4;
	}

	if(up_pressed && selected_index > 0)
	{
		--selected_index;
	}

	if(down_pressed && selected_index < num_entries - 1)
	{
		++selected_index;
	}

	if(selected_index == old_index)
	{
		return;
	}

	if(page_start() != old_page)
	{
		draw_current_page();
	}
	else
	{
		draw_row(old_index - old_page, old_index);
		draw_row(selected_index - old_page, selected_index);
	}
}

static void progress_update(void)
{
	uint32_t len = player_end - player_start;
	int px = (player_cur - player_start) * LCD_WIDTH / len;

	if(px != old_px)
	{
		if(px > old_px)
		{
			lcd_rect(old_px, 0, px - old_px, 2, COLOR_RED);
		}
		else
		{
			lcd_rect(px, 0, old_px - px, 2, COLOR_BLACK);
		}

		old_px = px;
	}
}

static void subtitle_update(uint8_t *subs)
{
	uint8_t *old = subtitle_old;
	uint8_t *cur = subs;
	int y = 280;
	for(int j = 0; j < SUB_ROWS; ++j)
	{
		for(int i = 0, x = 8; i < SUB_COLS; ++i, x += 8)
		{
			if(*old != *cur)
			{
				int c = *cur;
				font_char(x, y, isprint(c) ? c : ' ', COLOR_WHITE, COLOR_BLACK, Terminus16);
				*old = *cur;
			}

			++old;
			++cur;
		}

		y += 16;
	}
}

static void draw_pause(void)
{
	for(int i = 0; i < 25; ++i)
	{
		int width = 2 * i + 2;

		lcd_rect(215, 135 + i, width, 1, COLOR_WHITE);
		lcd_rect(215, 184 - i, width, 1, COLOR_WHITE);
	}
}

static void read_index(SD *sd)
{
	int ret = sd_read_multiple_blocks(sd, 0, INDEX_BLOCKS, file_index);
	if(ret)
	{
		panic();
	}

	for(int i = 0; i < MAX_ENTRIES; ++i)
	{
		if(file_index[i].start == 0)
		{
			num_entries = i;
			break;
		}
	}
}

static void exit_player(void)
{
	mode = MODE_INDEX;
	lcd_clear(COLOR_BLACK);
	draw_current_page();
}

static void draw_frame(SD *sd, bool audio)
{
	char buf[32];
	uint32_t t0 = timer_get();

	spi_45mhz();

	int ret = sd_read_multiple_blocks(sd, player_cur, FRAME_BLOCKS, frame);
	if(ret)
	{
		panic();
	}

	if(audio)
	{
		memcpy(player_buf + player_write_offset, frame + OFFSET_AUDIO, AUDIO_SIZE);
	}

	spi_22mhz();

	uint32_t tm = timer_get();

	lcd_frame(80, 40, 320, 240, frame);
	subtitle_update(frame + OFFSET_SUBS);

	uint32_t t1 = timer_get();

	player_cur += FRAME_BLOCKS;
	if(player_cur >= player_end)
	{
		exit_player();
	}

	timer_delta_str(buf, tm - t0);
	font_str(480 - 80, 5, buf, COLOR_WHITE, COLOR_BLACK, Terminus16);

	timer_delta_str(buf, t1 - tm);
	font_str(480 - 80, 21, buf, COLOR_WHITE, COLOR_BLACK, Terminus16);

	progress_update();
}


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

void TIM3_Init_48kHz(void)
{
	// Enable TIM3 peripheral clock (APB1)
	RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;

	// Ensure peripheral clock is active
	(void)RCC->APB1ENR;

	// Stop timer
	TIM3->CR1 = 0;

	// Prescaler: divide by 1
	TIM3->PSC = 0;

	// Auto-reload: 90 MHz / 48 kHz = 1875
	TIM3->ARR = (TIMER_FREQUENCY / ISR_FREQUENCY) - 1;

	// Counter starts at zero
	TIM3->CNT = 0;

	// Generate update event to load prescaler
	TIM3->EGR = TIM_EGR_UG;

	// Clear pending update flag
	TIM3->SR = 0;

	// Enable update interrupt
	TIM3->DIER |= TIM_DIER_UIE;

	// Enable TIM3 interrupt in NVIC
	NVIC_SetPriority(TIM3_IRQn, 1);
	NVIC_EnableIRQ(TIM3_IRQn);

	// Enable timer
	TIM3->CR1 |= TIM_CR1_CEN;
}

// TIM3 interrupt handler
void TIM3_IRQHandler(void)
{
	static int i = 0;
	if(TIM3->SR & TIM_SR_UIF)
	{
		// Clear interrupt flag
		TIM3->SR = ~TIM_SR_UIF;

		GPIOD->BSRR = 0xFF << 16;
		GPIOD->BSRR = (i >> 15) & 0xFF;
		i++;

		/*PWM_SetDuty(player_buf[player_read_offset + player_buf_idx++]);

		if(player_buf_idx == AUDIO_SIZE)
		{
			player_buf_idx = 0;
			int tmp = player_read_offset;
			player_read_offset = player_write_offset;
			player_write_offset = tmp;

			player_swap_flag = 1;
		}*/
	}
}

int main(void)
{
	char buf[32];
	SD sd;

	its_board_init();

	timer_init();
	lcd_init(COLOR_BLACK);
	int ret = sd_init(&sd);
	snprintf(buf, sizeof(buf), "SD Status = %d", ret);
	log(buf);
	if(ret)
	{
		panic();
	}

	sd_info_print(&sd);
	delay_ms(1500);
	lcd_clear(COLOR_BLACK);

	read_index(&sd);
	draw_current_page();


	PWM_Init();
	TIM3_Init_48kHz();
	__enable_irq();
	NVIC_DisableIRQ(TIM3_IRQn);

	uint32_t last_idr = 0;
	bool play = true;
	uint32_t cnt = 0;
	for(;;)
	{
		switch(mode)
		{
			case MODE_INDEX:
				file_selector_update(cnt);
				++cnt;
				delay_ms(1);
				break;

			case MODE_PLAYER:
			{
				uint32_t idr = GPIOF->IDR;
				if(check_btn(idr, last_idr, BUTTON_EXIT_PIN))
				{
					exit_player();
					break;
				}
				else if(check_btn(idr, last_idr, BUTTON_PLAY_PIN))
				{
					play = !play;
					if(!play)
					{
						draw_pause();
					}
				}
				else if(check_btn(idr, last_idr, BUTTON_BWD_PIN))
				{
					if(player_cur - player_start < PLAYER_SKIP)
					{
						player_cur = player_start;
					}
					else
					{
						player_cur -= PLAYER_SKIP;
					}

					if(!play)
					{
						draw_frame(&sd, false);
						draw_pause();
					}
				}
				else if(check_btn(idr, last_idr, BUTTON_FWD_PIN))
				{
					if(player_end - player_cur < PLAYER_SKIP)
					{
						exit_player();
						break;
					}
					else
					{
						player_cur += PLAYER_SKIP;
					}

					if(!play)
					{
						draw_frame(&sd, false);
						draw_pause();
					}
				}

				last_idr = idr;

				if(play)
				{
					//if(player_swap_flag)
					{
						draw_frame(&sd, true);
						player_swap_flag = 0;
					}

					delay_ms(1);
				}
				else
				{
					delay_ms(50);
				}

			}
			break;
		}
	}

	return 0;
}
