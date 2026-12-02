#ifndef __AUDIO_H__
#define __AUDIO_H__

#include <stdint.h>

#define AUDIO_SIZE    6000

void dac_dma_init(void);
void dac_play_buffer(uint8_t *buffer, uint16_t length);
void dac_play_silence(void);

void audio_load(uint8_t *buf);
void audio_swap(void);

#endif
