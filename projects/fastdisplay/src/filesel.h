#ifndef __FILESEL_H__
#define __FILESEL_H__

#include <stdint.h>

void filesel_read_index(void);
void filesel_update(uint32_t buttons);
void filesel_draw_page(void);
void filesel_open(void);

#endif
