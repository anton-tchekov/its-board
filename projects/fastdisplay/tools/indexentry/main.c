#define _FILE_OFFSET_BITS 64

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ENTRY_SIZE 64
#define ENTRY_COUNT 64
#define INDEX_SIZE (ENTRY_SIZE * ENTRY_COUNT)

static void put_le32(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)v;
	p[1] = (unsigned char)(v >> 8);
	p[2] = (unsigned char)(v >> 16);
	p[3] = (unsigned char)(v >> 24);
}

static uint32_t get_le32(const unsigned char *p)
{
	return (uint32_t)p[0]
		 | ((uint32_t)p[1] << 8)
		 | ((uint32_t)p[2] << 16)
		 | ((uint32_t)p[3] << 24);
}

static int parse_u32(const char *s, uint32_t *out, int base)
{
	char *end;
	unsigned long long v;

	errno = 0;
	v = strtoull(s, &end, base);
	if (errno || end == s || *end != '\0' || v > UINT32_MAX)
		return -1;

	*out = (uint32_t)v;
	return 0;
}

static int read_exact(int fd, unsigned char *buf, size_t len, off_t offset)
{
	size_t done = 0;

	while (done < len) {
		ssize_t n = pread(fd, buf + done, len - done, offset + (off_t)done);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0) {
			fprintf(stderr, "unexpected EOF at byte %jd "
					"(read %zu of %zu bytes)\n",
				(intmax_t)(offset + (off_t)done), done, len);
			return -2;
		}
		done += (size_t)n;
	}
	return 0;
}

static int write_exact(int fd, const unsigned char *buf, size_t len,
					   off_t offset)
{
	size_t done = 0;

	while (done < len) {
		ssize_t n = pwrite(fd, buf + done, len - done,
						   offset + (off_t)done);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0) {
			errno = EIO;
			return -1;
		}
		done += (size_t)n;
	}
	return 0;
}

static int list_entries(const char *device)
{
	unsigned char index[INDEX_SIZE];
	int fd = open(device, O_RDONLY);
	if (fd < 0) {
		perror("open");
		return 1;
	}

	int rc = read_exact(fd, index, sizeof index, 0);
	if (rc < 0) {
		if (rc == -1)
			perror("read index");
		close(fd);
		return 1;
	}

	close(fd);

	for (unsigned i = 0; i < ENTRY_COUNT; i++) {
		const unsigned char *e = index + i * ENTRY_SIZE;
		printf("%2u: start=%" PRIu32 " end=%" PRIu32 " name=\"%.*s\"\n",
			   i, get_le32(e), get_le32(e + 4), 56, (const char *)(e + 8));
	}
	return 0;
}

static int write_entry(const char *device, const char *entry_arg,
					   const char *start_arg, const char *end_arg,
					   const char *name)
{
	uint32_t entry, start, end;
	unsigned char data[ENTRY_SIZE] = {0};
	size_t name_len = strlen(name);

	if (parse_u32(entry_arg, &entry, 10) < 0 || entry >= ENTRY_COUNT) {
		fprintf(stderr, "entry must be a decimal number from 0 to 63\n");
		return 2;
	}
	if (parse_u32(start_arg, &start, 0) < 0 ||
		parse_u32(end_arg, &end, 0) < 0) {
		fprintf(stderr, "start and end must be 32-bit integers "
						"(decimal or 0x-prefixed hex)\n");
		return 2;
	}
	if (name_len > 56) {
		fprintf(stderr, "name must be at most 56 bytes\n");
		return 2;
	}

	put_le32(data, start);
	put_le32(data + 4, end);
	memcpy(data + 8, name, name_len);

	int fd = open(device, O_WRONLY);
	if (fd < 0) {
		perror("open");
		return 1;
	}

	off_t offset = (off_t)entry * ENTRY_SIZE;
	if (write_exact(fd, data, sizeof data, offset) < 0) {
		perror("write entry");
		close(fd);
		return 1;
	}
	if (fdatasync(fd) < 0) {
		perror("fdatasync");
		close(fd);
		return 1;
	}

	close(fd);
	return 0;
}

int main(int argc, char **argv)
{
	const char *device = "/dev/mmcblk0";

	if (argc == 2 && strcmp(argv[1], "list") == 0)
		return list_entries(device);

	if (argc == 6 && strcmp(argv[1], "write") == 0)
		return write_entry(device, argv[2], argv[3], argv[4], argv[5]);

	fprintf(stderr,
			"Usage:\n"
			"  %s list\n"
			"  %s write num-entry start end name\n",
			argv[0], argv[0]);
	return 2;
}