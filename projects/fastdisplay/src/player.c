#include "player.h"
#include "spi_ll.h"
#include "sd.h"
#include "lcd.h"
#include "font.h"
#include "fonts/Terminus16.h"
#include "fonts/Terminus16_Bold.h"
#include "buttons.h"
#include "timer.h"
#include "audio.h"
#include "filesel.h"
#include "panic.h"
#include "mode.h"

#include <stdbool.h>
#include <string.h>
#include <ctype.h>

#define TITLE_X         16
#define TITLE_Y         16

#define PAUSE_SIZE      25

#define FRAME_W        320
#define FRAME_H        240

#define FPS              8
#define FRAME_BLOCKS   163
#define OFFSET_AUDIO      (512 + FRAME_W * FRAME_H)
#define OFFSET_SUBS       (OFFSET_AUDIO + AUDIO_SIZE)

#define SUBS_Y         280
#define SUB_ROWS         2
#define SUB_COLS        58

#define SKIP_SECONDS    30
#define PLAYER_SKIP       (FRAME_BLOCKS * FPS * SKIP_SECONDS)

#define AUDIO_INTERVAL    (125 * TICKS_PER_MS)

static int old_px;
static bool play = true;
static uint32_t end_block;
static uint32_t cur_block;
static uint32_t start_block;
static uint32_t start_ticks;
static bool first_start;
static uint8_t frame[FRAME_BLOCKS * SD_BLOCK_SIZE];
static uint8_t subtitle_old[SUB_COLS * SUB_ROWS];

static void draw_pause(void)
{
	for(int i = 0; i < PAUSE_SIZE; ++i)
	{
		int width = 2 * i + 2;
		lcd_rect(LCD_WIDTH / 2 - PAUSE_SIZE, 135 + i, width, 1, COLOR_WHITE);
		lcd_rect(LCD_WIDTH / 2 - PAUSE_SIZE, 184 - i, width, 1, COLOR_WHITE);
	}
}

static void progress_update(void)
{
	uint32_t len = end_block - start_block;
	int px = (cur_block - start_block) * LCD_WIDTH / len;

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
	int y = SUBS_Y;
	for(int j = 0; j < SUB_ROWS; ++j)
	{
		for(int i = 0, x = 8; i < SUB_COLS; ++i, x += Terminus16->Width)
		{
			if(*old != *cur)
			{
				int c = *cur;
				font_char(x, y, isprint(c) ? c : ' ',
					COLOR_WHITE, COLOR_BLACK, Terminus16);
				*old = *cur;
			}

			++old;
			++cur;
		}

		y += Terminus16->Height;
	}
}

static void exit_player(void)
{
	dac_play_silence();
	filesel_open();
}

static void draw_frame(bool audio)
{
	spi_45mhz();

	int ret = sd_read_multiple_blocks(cur_block, FRAME_BLOCKS, frame);
	if(ret)
	{
		panic();
	}

	if(audio)
	{
		audio_load(frame + OFFSET_AUDIO);
		if(first_start)
		{
			start_ticks = timer_get();
			first_start = false;
		}
		else
		{
			while((uint32_t)(timer_get() - start_ticks) < AUDIO_INTERVAL) {}
			start_ticks += AUDIO_INTERVAL;
		}

		audio_swap();
	}

	spi_22mhz();
	lcd_frame(LCD_WIDTH / 2 - FRAME_W / 2, LCD_HEIGHT / 2 - FRAME_H / 2,
		FRAME_W, FRAME_H, frame);
	subtitle_update(frame + OFFSET_SUBS);

	cur_block += FRAME_BLOCKS;
	if(cur_block >= end_block)
	{
		exit_player();
	}

	progress_update();
}

void player_start(const char *name, uint32_t start, uint32_t end)
{
	lcd_clear(COLOR_BLACK);
	font_str(TITLE_X, TITLE_Y, name, COLOR_WHITE, COLOR_BLACK, Terminus16_Bold);
	mode = MODE_PLAYER;
	start_block = start;
	cur_block = start;
	end_block = end;
	old_px = 0;
	first_start = true;
	play = true;
}

void player_update(uint32_t buttons)
{
	if(buttons & BUTTON_EXIT)
	{
		exit_player();
		return;
	}
	else if(buttons & BUTTON_PLAY)
	{
		play = !play;
		if(!play)
		{
			dac_play_silence();
			draw_pause();
		}
	}
	else if(buttons & BUTTON_BWD)
	{
		if(cur_block - start_block < PLAYER_SKIP)
		{
			cur_block = start_block;
		}
		else
		{
			cur_block -= PLAYER_SKIP;
		}

		if(!play)
		{
			draw_frame(false);
			draw_pause();
		}
	}
	else if(buttons & BUTTON_FWD)
	{
		if(end_block - cur_block < PLAYER_SKIP)
		{
			exit_player();
			return;
		}
		else
		{
			cur_block += PLAYER_SKIP;
		}

		if(!play)
		{
			draw_frame(false);
			draw_pause();
		}
	}

	if(play)
	{
		draw_frame(true);
	}
}
