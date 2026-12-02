#ifndef __PLAYER_H__
#define __PLAYER_H__

#include <stdint.h>

void player_start(const char *name, uint32_t start, uint32_t end);
void player_update(uint32_t buttons);

#endif
