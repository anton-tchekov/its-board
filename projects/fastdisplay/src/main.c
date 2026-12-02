#include "init.h"

#include "timer.h"
#include "delay.h"
#include "lcd.h"
#include "font.h"
#include "sd.h"
#include "fonts/Terminus16.h"
#include "panic.h"
#include "filesel.h"
#include "mode.h"
#include "audio.h"
#include "buttons.h"
#include "player.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

static int log_y = 5;

static void log(const char *buf)
{
	if(log_y >= 280)
	{
		log_y = 5;
	}

	font_str(5, log_y, buf, COLOR_WHITE, COLOR_BLACK, Terminus16);
	log_y += 20;
}

static void sd_init_log(void)
{
	char buf[64];
	int ret = sd_init();
	snprintf(buf, sizeof(buf), "SD Status = %d", ret);
	log(buf);
	if(ret)
	{
		panic();
	}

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

int main(void)
{
	its_board_init();
	timer_init();
	lcd_init(COLOR_BLACK);
	dac_dma_init();
	sd_init_log();
	delay_ms(1500);
	filesel_read_index();
	filesel_draw_page();

	for(;;)
	{
		uint32_t buttons = buttons_read();
		switch(mode)
		{
		case MODE_INDEX:
			filesel_update(buttons);
			break;

		case MODE_PLAYER:
			player_update(buttons);
			break;
		}
	}

	return 0;
}
