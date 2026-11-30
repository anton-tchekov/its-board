#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#define IMAGE_BYTES   76800
#define PALETTE_BYTES 512
#define VIDEO_BYTES   (PALETTE_BYTES + IMAGE_BYTES)

#define AUDIO_BYTES 6000
#define SUB_BYTES   144
#define RECORD_BYTES (VIDEO_BYTES + AUDIO_BYTES + SUB_BYTES)

static int running = 1;

static void events(void)
{
	SDL_Event e;
	while (SDL_PollEvent(&e)) {
		if (e.type == SDL_QUIT ||
			(e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE))
			running = 0;
	}
}

static int present(SDL_Renderer *renderer, SDL_Texture *video,
				   TTF_Font *font, const uint8_t *pixels,
				   const uint8_t *sub, SDL_Texture **subtex,
				   int *subw, int *subh, char shown[SUB_BYTES + 1])
{
	char text[SUB_BYTES + 1];
	memcpy(text, sub, SUB_BYTES);
	text[SUB_BYTES] = '\0';

	/* The subtitle field is zero-padded; stop at its first zero byte. */
	size_t len = 0;
	while (len < SUB_BYTES && text[len] != '\0')
		len++;
	text[len] = '\0';

	if (strcmp(text, shown) != 0) {
		strcpy(shown, text);
		if (*subtex) {
			SDL_DestroyTexture(*subtex);
			*subtex = NULL;
		}

		if (text[0]) {
			SDL_Color white = {255, 255, 255, 255};
			SDL_Surface *surface =
				TTF_RenderUTF8_Blended_Wrapped(font, text, white, 300);
			if (surface) {
				*subtex = SDL_CreateTextureFromSurface(renderer, surface);
				*subw = surface->w;
				*subh = surface->h;
				SDL_FreeSurface(surface);
				if (*subtex)
					SDL_SetTextureBlendMode(*subtex, SDL_BLENDMODE_BLEND);
			}
		}
	}

	if (SDL_UpdateTexture(video, NULL, pixels, 320 * 2) < 0)
		return -1;

	SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
	SDL_RenderClear(renderer);
	SDL_RenderCopy(renderer, video, NULL, NULL);

	if (*subtex) {
		SDL_Rect bg = {5, 235 - *subh - 8, *subw + 10, *subh + 8};
		SDL_Rect dst = {10, 235 - *subh - 4, *subw, *subh};
		SDL_SetRenderDrawColor(renderer, 0, 0, 0, 170);
		SDL_RenderFillRect(renderer, &bg);
		SDL_RenderCopy(renderer, *subtex, NULL, &dst);
	}

	SDL_RenderPresent(renderer);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc != 3) {
		fprintf(stderr, "Usage: %s file.bin font.ttf\n", argv[0]);
		return 2;
	}

	FILE *file = fopen(argv[1], "rb");
	if (!file) {
		perror(argv[1]);
		return 1;
	}

	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0 ||
		TTF_Init() < 0) {
		fprintf(stderr, "SDL init: %s\n", SDL_GetError());
		fclose(file);
		return 1;
	}

	SDL_Window *window = SDL_CreateWindow(
		"Raw video player", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
		640, 480, SDL_WINDOW_RESIZABLE);
	SDL_Renderer *renderer = window
		? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED)
		: NULL;
	if (!renderer && window)
		renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);

	SDL_Texture *video = renderer
		? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565,
							SDL_TEXTUREACCESS_STREAMING, 320, 240)
		: NULL;
	TTF_Font *font = TTF_OpenFont(argv[2], 18);

	SDL_AudioSpec want;
	SDL_zero(want);
	want.freq = 48000;
	want.format = AUDIO_U8;
	want.channels = 1;
	want.samples = 1024;
	want.callback = NULL;

	SDL_AudioDeviceID audio = SDL_OpenAudioDevice(
		NULL, 0, &want, NULL, 0);

	if (!window || !renderer || !video || !font || !audio) {
		fprintf(stderr, "Initialization failed: %s\n", SDL_GetError());
		if (audio) SDL_CloseAudioDevice(audio);
		if (font) TTF_CloseFont(font);
		if (video) SDL_DestroyTexture(video);
		if (renderer) SDL_DestroyRenderer(renderer);
		if (window) SDL_DestroyWindow(window);
		TTF_Quit();
		SDL_Quit();
		fclose(file);
		return 1;
	}

	SDL_RenderSetLogicalSize(renderer, 320, 240);

	uint8_t record[RECORD_BYTES];
	uint16_t rgb565[IMAGE_BYTES];
	char shown[SUB_BYTES + 1] = "";
	SDL_Texture *subtex = NULL;
	int subw = 0, subh = 0;
	int audio_started = 0;
	Uint64 next_frame = SDL_GetPerformanceCounter();
	const Uint64 ticks_per_frame = SDL_GetPerformanceFrequency() / 8;

	while (running) {
		size_t n = fread(record, 1, sizeof record, file);
		if (n == 0)
			break;
		if (n != sizeof record) {
			fprintf(stderr, "Incomplete final record (%zu bytes)\n", n);
			break;
		}

		const uint8_t *palette = record;
		const uint8_t *indices = record + PALETTE_BYTES;
		const uint8_t *samples = record + VIDEO_BYTES;
		const uint8_t *subtitle = samples + AUDIO_BYTES;

		for (int i = 0; i < IMAGE_BYTES; i++)
		{
			unsigned index = indices[i];
			rgb565[i] = (uint16_t)palette[index * 2] |
				((uint16_t)palette[index * 2 + 1] << 8);
		}

		if (SDL_QueueAudio(audio, samples, AUDIO_BYTES) < 0) {
			fprintf(stderr, "Audio queue: %s\n", SDL_GetError());
			break;
		}

		if (present(renderer, video, font, (const uint8_t *)rgb565, subtitle,
					&subtex, &subw, &subh, shown) < 0) {
			fprintf(stderr, "Video update: %s\n", SDL_GetError());
			break;
		}

		if (!audio_started) {
			SDL_PauseAudioDevice(audio, 0);
			audio_started = 1;
		}

		next_frame += ticks_per_frame;
		while (running && SDL_GetPerformanceCounter() < next_frame) {
			events();
			SDL_Delay(1);
		}
		events();
	}

	/* Let the last queued audio chunk finish playing. */
	while (SDL_GetQueuedAudioSize(audio) > 0) {
		events();
		SDL_Delay(10);
	}

	if (subtex) SDL_DestroyTexture(subtex);
	SDL_CloseAudioDevice(audio);
	TTF_CloseFont(font);
	SDL_DestroyTexture(video);
	SDL_DestroyRenderer(renderer);
	SDL_DestroyWindow(window);
	TTF_Quit();
	SDL_Quit();
	fclose(file);
	return 0;
}
