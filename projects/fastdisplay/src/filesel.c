#include "filesel.h"
#include "panic.h"
#include "lcd.h"
#include "sd.h"
#include "buttons.h"
#include "mode.h"
#include "player.h"
#include "font.h"
#include "fonts/Terminus16.h"
#include "fonts/Terminus16_Bold.h"

#define LCD_CHAR_WIDTH  60
#define FILES_PER_PAGE  20
#define MAX_ENTRIES     64
#define INDEX_BLOCKS      ((MAX_ENTRIES * sizeof(IndexEntry)) / 512)

typedef struct
{
	uint32_t start;
	uint32_t end;
	char name[56];
} IndexEntry;

static IndexEntry file_index[64];
static int num_entries, selected_index;

void filesel_read_index(void)
{
	int ret = sd_read_multiple_blocks(0, INDEX_BLOCKS, file_index);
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

static void filesel_draw_row(int row, int entry_index)
{
	int i = 0;
	int y = row * Terminus16->Height;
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
			font_char(i * Terminus16->Width, y, s[i],
				fg, COLOR_BLACK, font);
		}
	}

	for(; i < LCD_CHAR_WIDTH; ++i)
	{
		font_char(i * Terminus16->Width, y, ' ',
			COLOR_WHITE, COLOR_BLACK, Terminus16);
	}
}

static int page_start(void)
{
	return (selected_index / FILES_PER_PAGE) * FILES_PER_PAGE;
}

void filesel_draw_page(void)
{
	int start = page_start();
	for(int row = 0; row < FILES_PER_PAGE; ++row)
	{
		filesel_draw_row(row, start + row);
	}
}

void filesel_update(uint32_t buttons)
{
	int old_index = selected_index;
	int old_page = page_start();

	if(buttons & BUTTON_ENTER)
	{
		IndexEntry *entry = file_index + selected_index;
		player_start(entry->name, entry->start, entry->end);
	}
	else if(buttons & BUTTON_UP)
	{
		if(selected_index > 0)
		{
			--selected_index;
		}
	}
	else if(buttons & BUTTON_DOWN)
	{
		if(selected_index < num_entries - 1)
		{
			++selected_index;
		}
	}

	if(selected_index != old_index)
	{
		if(page_start() != old_page)
		{
			filesel_draw_page();
		}
		else
		{
			filesel_draw_row(old_index - old_page, old_index);
			filesel_draw_row(selected_index - old_page, selected_index);
		}
	}
}

void filesel_open(void)
{
	mode = MODE_INDEX;
	filesel_draw_page();
}
