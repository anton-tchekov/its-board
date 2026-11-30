#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define IMAGE_BYTES        (320 * 240)
#define PALETTE_BYTES      512
#define PALETTE_RGBA_BYTES (16 * 16 * 4)
#define PAL8_RAW_BYTES     (IMAGE_BYTES + 16 * 16 * 4)
#define VIDEO_BYTES        (PALETTE_BYTES + IMAGE_BYTES)
#define AUDIO_BYTES        6000

#define SUB_BYTES   144

#define MAX_CUES    8192
#define CUE_TEXT    2048

typedef struct
{
	double start, end;
	char text[CUE_TEXT];
} Cue;

static Cue cues[MAX_CUES];
static int cue_count;

static int run(char *const args[])
{
	pid_t pid = fork();
	if(pid == 0)
	{
		execvp(args[0], args);
		perror("execvp");
		_exit(127);
	}

	if(pid < 0)
	{
		perror("fork");
		return -1;
	}

	int status;
	if(waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) ||
		WEXITSTATUS(status) != 0)
	{
		fprintf(stderr, "ffmpeg failed\n");
		return -1;
	}

	return 0;
}

static char *temp_file(void)
{
	char *path = strdup("/tmp/v2rawXXXXXX");
	if(!path)
	{
		return NULL;
	}

	int fd = mkstemp(path);
	if(fd < 0)
	{
		free(path);
		return NULL;
	}

	close(fd);
	return path;
}

static int parse_time(const char *s, double *start, double *end)
{
	int h1, m1, s1, ms1, h2, m2, s2, ms2;
	if(sscanf(s, "%d:%d:%d%*[, .]%d --> %d:%d:%d%*[, .]%d",
		&h1, &m1, &s1, &ms1, &h2, &m2, &s2, &ms2) != 8)
	{
		return 0;
	}

	*start = h1 * 3600 + m1 * 60 + s1 + ms1 / 1000.0;
	*end   = h2 * 3600 + m2 * 60 + s2 + ms2 / 1000.0;
	return 1;
}

static void append_utf8(char *dst, size_t cap, size_t *used, unsigned cp)
{
	unsigned char b[4];
	size_t n;

	if (cp == 0 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
		cp = 0xfffd;

	if (cp < 0x80) {
		b[0] = cp; n = 1;
	} else if (cp < 0x800) {
		b[0] = 0xc0 | (cp >> 6);
		b[1] = 0x80 | (cp & 0x3f);
		n = 2;
	} else if (cp < 0x10000) {
		b[0] = 0xe0 | (cp >> 12);
		b[1] = 0x80 | ((cp >> 6) & 0x3f);
		b[2] = 0x80 | (cp & 0x3f);
		n = 3;
	} else {
		b[0] = 0xf0 | (cp >> 18);
		b[1] = 0x80 | ((cp >> 12) & 0x3f);
		b[2] = 0x80 | ((cp >> 6) & 0x3f);
		b[3] = 0x80 | (cp & 0x3f);
		n = 4;
	}

	if (*used + n < cap) {
		memcpy(dst + *used, b, n);
		*used += n;
		dst[*used] = '\0';
	}
}

static void clean_subtitle(const char *src, size_t src_len, char dst[SUB_BYTES + 1])
{
	size_t used = 0;
	int in_tag = 0;
	char quote = 0;

	memset(dst, 0, SUB_BYTES + 1);

	for (size_t i = 0; i < src_len && used < SUB_BYTES; ) {
		unsigned char c = (unsigned char)src[i];

		/* Skip XML/HTML-like tags, including quoted attributes. */
		if (in_tag) {
			if (quote) {
				if (c == (unsigned char)quote)
					quote = 0;
			} else if (c == '"' || c == '\'') {
				quote = c;
			} else if (c == '>') {
				in_tag = 0;
			}
			i++;
			continue;
		}

		if (c == '<') {
			in_tag = 1;
			i++;
			continue;
		}

		/*
		 * Skip ASS/SSA override blocks containing a backslash,
		 * e.g. {\an8}, {\b1}, or {\i1}.
		 */
		if (c == '{') {
			size_t end = i + 1;
			int has_backslash = 0;

			while (end < src_len && src[end] != '}') {
				if (src[end] == '\\')
					has_backslash = 1;
				end++;
			}

			if (end < src_len && has_backslash) {
				i = end + 1;
				continue;
			}
		}

		/* Decode common XML entities and numeric character references. */
		if (c == '&') {
			size_t semi = i + 1;
			while (semi < src_len && src[semi] != ';' && semi - i <= 16)
				semi++;

			if (semi < src_len && src[semi] == ';') {
				size_t n = semi - i - 1;
				const char *name = src + i + 1;
				unsigned cp = 0;
				int known = 1;

				if (n == 3 && memcmp(name, "amp", 3) == 0) cp = '&';
				else if (n == 2 && memcmp(name, "lt", 2) == 0) cp = '<';
				else if (n == 2 && memcmp(name, "gt", 2) == 0) cp = '>';
				else if (n == 4 && memcmp(name, "quot", 4) == 0) cp = '"';
				else if (n == 4 && memcmp(name, "apos", 4) == 0) cp = '\'';
				else if (n == 4 && memcmp(name, "nbsp", 4) == 0) cp = ' ';
				else if (n > 1 && name[0] == '#') {
					char number[16];
					if (n - 1 < sizeof number) {
						memcpy(number, name + 1, n - 1);
						number[n - 1] = '\0';

						int base = 10;
						char *digits = number + 1;
						if (number[0] == 'x' || number[0] == 'X') {
							base = 16;
							digits = number + 1;
						} else if (number[0] != '\0' &&
								   number[0] != 'x' && number[0] != 'X') {
							digits = number;
						}

						char *endptr;
						unsigned long value = strtoul(digits, &endptr, base);
						if (*digits && *endptr == '\0' &&
							endptr != digits && value <= 0x10ffff)
							cp = (unsigned)value;
						else
							known = 0;
					} else {
						known = 0;
					}
				} else {
					known = 0;
				}

				if (known) {
					append_utf8(dst, SUB_BYTES + 1, &used, cp);
					i = semi + 1;
					continue;
				}
			}
		}

		dst[used++] = (char)c;
		dst[used] = '\0';
		i++;
	}
}

#define SUB_COLS 58
#define SUB_ROWS  2

static void write_centered(char *dst, const char *line, int len, int row)
{
	int center = (SUB_COLS - len) / 2;
	memcpy(dst + row * SUB_COLS + center, line, len);
}

static void format_subtitle(char *subtitle_new, const char *subs)
{
	memset(subtitle_new, ' ', SUB_COLS * SUB_ROWS);
	char line[SUB_COLS];
	int used = 0;
	int row = 0;
	const char *p = subs;

	while(*p && row < SUB_ROWS)
	{
		while (*p == ' ') ++p;  // skip repeated spaces
		if (!*p) break;

		const char *word = p;
		int word_len = 0;
		while(word[word_len] && word[word_len] != ' ')
		{
			++word_len;
		}

		p += word_len;

		while (word_len > 0 && row < SUB_ROWS)
		{
			if(used == 0)
			{
				int n = word_len < SUB_COLS ? word_len : SUB_COLS;
				memcpy(line, word, n);
				used = n;
				word += n;
				word_len -= n;
				if(word_len > 0)
				{
					write_centered(subtitle_new, line, used, row++);
					used = 0;
				}
			}
			else
			{
				int available = SUB_COLS - used - 1;
				if(word_len <= available)
				{
					line[used++] = ' ';
					memcpy(line + used, word, word_len);
					used += word_len;
					word_len = 0;
				}
				else
				{
					write_centered(subtitle_new, line, used, row++);
					used = 0;
				}
			}
		}
	}

	if(used > 0 && row < SUB_ROWS)
	{
		write_centered(subtitle_new, line, used, row);
	}
}

static void read_srt(const char *path)
{
	FILE *f = fopen(path, "r");
	if(!f)
	{
		return;
	}

	char line[4096];
	int current = -1;

	while(fgets(line, sizeof(line), f))
	{
		double start, end;
		if(parse_time(line, &start, &end))
		{
			if(cue_count < MAX_CUES)
			{
				current = cue_count++;
				cues[current].start = start;
				cues[current].end = end;
				cues[current].text[0] = '\0';
			}
			else
			{
				current = -1;
			}

			continue;
		}

		if(line[0] == '\r' || line[0] == '\n')
		{
			current = -1;
			continue;
		}

		if(current >= 0)
		{
			size_t used = strlen(cues[current].text);
			size_t n = strcspn(line, "\r\n");
			if(used && used + 1 < sizeof(cues[current].text))
			{
				cues[current].text[used++] = ' ';
			}

			if(used + n >= sizeof(cues[current].text))
			{
				n = sizeof(cues[current].text) - used - 1;
			}

			memcpy(cues[current].text + used, line, n);
			cues[current].text[used + n] = '\0';
		}
	}

	fclose(f);

	for(int i = 0; i < cue_count; ++i)
	{
		char subtitle[SUB_BYTES + 1];
		char subtitle_formatted[SUB_BYTES + 1];
		clean_subtitle(cues[i].text, strlen(cues[i].text), subtitle);
		format_subtitle(subtitle_formatted, subtitle);
		strcpy(cues[i].text, subtitle_formatted);
	}
}

int main(int argc, char **argv)
{
	if(argc != 4)
	{
		fprintf(stderr, "Usage: %s input.mp4|input.mkv output.bin subtitle-number\n",
			argv[0]);
		return 2;
	}

	int sub_number = atoi(argv[3]);
	if(sub_number < 0)
	{
		fprintf(stderr, "Subtitle number must be 0 or greater\n");
		return 2;
	}

	char *index_path = temp_file();
	char *palette_path = temp_file();
	char *audio_path = temp_file();
	char *srt_path = sub_number ? temp_file() : NULL;
	if(!index_path || !palette_path || !audio_path || (sub_number && !srt_path))
	{
		perror("temporary file");
		return 1;
	}
/*
	char *filter =
		"[0:v:0]fps=8,"
		"scale=320:240:force_original_aspect_ratio=decrease,"
		"pad=320:240:(ow-iw)/2:(oh-ih)/2:black,"
		"format=rgba,split=2[forpal][forimg];"
		"[forpal]palettegen=stats_mode=single:reserve_transparent=0[pal];"
		"[forimg][pal]paletteuse=new=1:dither=none[idx]";
*/
char *filter =
    "[0:v:0]fps=8,"
    "scale=320:240:force_original_aspect_ratio=decrease,"
    "pad=320:240:(ow-iw)/2:(oh-ih)/2:black,"
    "format=rgba,split=2[forpal][forimg];"
    "[forpal]palettegen=stats_mode=single:reserve_transparent=0,"
    "split=2[paluse][palout];"
    "[forimg][paluse]paletteuse=new=1:dither=none[idx]";

	/*char *video_args[] =
	{
		"ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
		"-i", argv[1], "-map", "0:v:0",
		"-vf",
		"fps=8,scale=320:240:force_original_aspect_ratio=decrease,"
		"pad=320:240:(ow-iw)/2:(oh-ih)/2:black",
		"-an", "-pix_fmt", "rgb565le", "-f", "rawvideo", video_path, NULL
	};*/

	char *video_args[] =
	{
		"ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
		"-i", argv[1],
		"-filter_complex", filter,
		"-map", "[idx]",    "-pix_fmt", "pal8", "-f", "rawvideo", index_path,
		"-map", "[palout]", "-pix_fmt", "rgba", "-f", "rawvideo", palette_path,
		NULL
	};

	/*char *audio_args[] =
	{
		"ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
		"-i", argv[1], "-map", "0:a:0", "-vn", "-ac", "1", "-ar", "48000",
		"-c:a", "pcm_u8", "-f", "u8", audio_path, NULL
	};*/

	char *audio_args[] =
	{
		"ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
		"-i", argv[1], "-map", "0:a:1", "-vn", "-ac", "1", "-ar", "48000",
		"-c:a", "pcm_u8", "-f", "u8", audio_path, NULL
	};

	char map_arg[32];
	snprintf(map_arg, sizeof(map_arg), "0:s:%d", sub_number - 1);
	char *subtitle_args[] =
	{
		"ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
		"-i", argv[1], "-map", map_arg, "-c:s", "srt", "-f", "srt",
		srt_path, NULL
	};

	if(run(video_args) || run(audio_args) || (sub_number && run(subtitle_args)))
	{
		unlink(index_path);
		unlink(palette_path);
		unlink(audio_path);
		if(srt_path)
		{
			unlink(srt_path);
		}

		return 1;
	}

	if(srt_path)
	{
		read_srt(srt_path);
	}

	FILE *index_file = fopen(index_path, "rb");
	FILE *palette_file = fopen(palette_path, "rb");
	FILE *af = fopen(audio_path, "rb");
	FILE *out = fopen(argv[2], "wb");
	if(!index_file || !palette_file || !af || !out)
	{
		perror("open");
		return 1;
	}

	uint8_t pal8[PAL8_RAW_BYTES];
	uint8_t rgba[PALETTE_RGBA_BYTES];
	uint8_t palette565[PALETTE_BYTES];
	uint8_t audio[AUDIO_BYTES];
	uint8_t subtitle[SUB_BYTES];
	uint64_t frame_no = 0;

	while(fread(pal8, 1, sizeof pal8, index_file) == sizeof pal8 &&
		fread(rgba, 1, sizeof rgba, palette_file) == sizeof rgba)
	{
		for(int i = 0; i < 256; i++)
		{
			unsigned r = rgba[i * 4 + 0];
			unsigned g = rgba[i * 4 + 1];
			unsigned b = rgba[i * 4 + 2];
			uint16_t c = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
			palette565[i * 2 + 0] = c & 0xff;
			palette565[i * 2 + 1] = c >> 8;
		}

		memset(audio, 0x80, sizeof(audio)); /* unsigned 8-bit PCM silence */
		size_t got = fread(audio, 1, sizeof(audio), af);
		if(got < sizeof(audio))
		{
			memset(audio + got, 0x80, sizeof(audio) - got);
		}

		memset(subtitle, 0, sizeof(subtitle));
		double t = frame_no / 8.0;
		for(int i = 0; i < cue_count; i++)
		{
			if(t >= cues[i].start && t < cues[i].end)
			{
				size_t n = strlen(cues[i].text);
				if(n > sizeof(subtitle))
				{
					n = sizeof(subtitle);
				}

				memcpy(subtitle, cues[i].text, n);
				break;
			}
		}

		if(fwrite(palette565, 1, sizeof(palette565), out) != sizeof(palette565) ||
			fwrite(pal8, 1, IMAGE_BYTES, out) != IMAGE_BYTES ||
			fwrite(audio, 1, sizeof(audio), out) != sizeof(audio) ||
			fwrite(subtitle, 1, sizeof(subtitle), out) != sizeof(subtitle))
		{
			perror("write");
			return 1;
		}

		frame_no++;
	}

	fclose(palette_file);
	fclose(index_file);
	fclose(af);
	fclose(out);
	unlink(index_path);
	unlink(palette_path);
	unlink(audio_path);
	if(srt_path)
	{
		unlink(srt_path);
	}

	free(index_path);
	free(palette_path);
	free(audio_path);
	free(srt_path);
	return 0;
}
