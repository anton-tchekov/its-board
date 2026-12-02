#include "buttons.h"
#include "timer.h"

uint32_t buttons_read(void)
{
	static uint32_t last_idr;
	static uint32_t last_ts;

	uint32_t ts = timer_get();
	uint32_t result = 0;

	if((ts - last_ts) >= DEBOUNCE_MS * TICKS_PER_MS)
	{
		last_ts = ts;

		uint32_t idr = GPIOF->IDR;
		result = ~idr & last_idr;
		last_idr = idr;
	}

	return result;
}
