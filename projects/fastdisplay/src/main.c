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

#define AUDIO_INTERVAL    (125 * 1000 * TICKS_PER_US)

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
static uint32_t start_ticks = 0;
static bool first_start;

#define NO_BUFFER -1

static uint8_t audio_buf[2][AUDIO_SIZE];
static int cur_buf = 0;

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
		lcd_clear(COLOR_BLACK);
		font_str(16, 16, file_index[selected_index].name, COLOR_WHITE, COLOR_BLACK, Terminus16_Bold);
		mode = MODE_PLAYER;
		player_start = file_index[selected_index].start;
		player_cur = player_start;
		player_end = file_index[selected_index].end;
		old_px = 0;
		first_start = true;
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

static void DAC_PlayBuffer(uint8_t *buffer, uint16_t length)
{
	// Stop DMA stream
	DMA1_Stream5->CR &= ~DMA_SxCR_EN;
	while (DMA1_Stream5->CR & DMA_SxCR_EN)
	{
	}

	// Clear DMA flags
	DMA1->HIFCR = 0x0F400000;

	// Set new buffer
	DMA1_Stream5->M0AR = (uint32_t)buffer;

	// Set number of samples
	DMA1_Stream5->NDTR = length;

	// Restart DMA
	DMA1_Stream5->CR |= DMA_SxCR_EN;
}

static void silentium(void)
{
	memset(audio_buf[cur_buf], 127, AUDIO_SIZE);
	DAC_PlayBuffer(audio_buf[cur_buf], AUDIO_SIZE);
	cur_buf = !cur_buf;
}

static void exit_player(void)
{
	silentium();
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
		memcpy(audio_buf[cur_buf], frame + OFFSET_AUDIO, AUDIO_SIZE);

		if(first_start)
		{
			start_ticks = timer_get();
			first_start = false;
		}
		else
		{
			while ((uint32_t)(timer_get() - start_ticks) < AUDIO_INTERVAL)
			{
				// Wait
			}

			start_ticks += AUDIO_INTERVAL;
		}

		DAC_PlayBuffer(audio_buf[cur_buf], AUDIO_SIZE);
		cur_buf = !cur_buf;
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

#if PRINT_DEBUG_TIMES
	timer_delta_str(buf, tm - t0);
	font_str(480 - 80, 5, buf, COLOR_WHITE, COLOR_BLACK, Terminus16);

	timer_delta_str(buf, t1 - tm);
	font_str(480 - 80, 21, buf, COLOR_WHITE, COLOR_BLACK, Terminus16);
#endif

	progress_update();
}

static void DAC_DMA_Init(void)
{
	// Enable GPIOA, DAC, DMA1 and TIM6 clocks
	RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_DMA1EN;
	RCC->APB1ENR |= RCC_APB1ENR_DACEN | RCC_APB1ENR_TIM6EN;

	// PA4 analog mode
	GPIOA->MODER |= (3U << 8);

	// DAC channel 1: TIM6 trigger, DMA enabled
	DAC->CR = (1U << 2) | (1U << 12) | 1U;

	// TIM6: 48 kHz (90 MHz / 1875)
	TIM6->PSC = 0;
	TIM6->ARR = 1874;
	TIM6->CR2 = (2U << 4); // TRGO = update event
	TIM6->EGR = TIM_EGR_UG;
	TIM6->SR = 0;

	// DMA1 Stream 5, Channel 7
	DMA1_Stream5->CR = 0;
	while (DMA1_Stream5->CR & DMA_SxCR_EN) {}

	DMA1->HIFCR = 0x0F400000;

	DMA1_Stream5->PAR = (uint32_t)&DAC->DHR8R1;
	DMA1_Stream5->M0AR = (uint32_t)audio_buf[1];
	DMA1_Stream5->NDTR = AUDIO_SIZE;

	DMA1_Stream5->CR =
		(7U << DMA_SxCR_CHSEL_Pos) |
		(2U << DMA_SxCR_PL_Pos) |
		DMA_SxCR_MINC |
		DMA_SxCR_CIRC |
		(1U << DMA_SxCR_DIR_Pos);

	// Enable DMA and DAC
	DMA1_Stream5->CR |= DMA_SxCR_EN;
	DAC->CR |= (1U << 0);

	// Start sampling timer
	TIM6->CR1 |= TIM_CR1_CEN;
}

int main(void)
{
	char buf[32];
	SD sd;

	its_board_init();
	timer_init();
	lcd_init(COLOR_BLACK);

	DAC_DMA_Init();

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
						silentium();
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
					draw_frame(&sd, true);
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
