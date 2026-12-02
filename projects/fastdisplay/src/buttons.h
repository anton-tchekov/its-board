#ifndef __BUTTON_H__
#define __BUTTON_H__

#include "stm32f4xx_hal.h"

#define BUTTON_ENTER     (1 << 0)
#define BUTTON_DOWN      (1 << 1)
#define BUTTON_UP        (1 << 2)

#define BUTTON_PLAY      (1 << 0)
#define BUTTON_FWD       (1 << 2)
#define BUTTON_BWD       (1 << 4)
#define BUTTON_EXIT      (1 << 7)

#define DEBOUNCE_MS    30

uint32_t buttons_read(void);

#endif
