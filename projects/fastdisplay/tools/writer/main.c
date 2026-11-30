#define _FILE_OFFSET_BITS 64

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define DEVICE "/dev/mmcblk0"
#define SECTOR_SIZE 512
#define BUFFER_SIZE (1024 * 1024)

static int parse_sector(const char *s, uint64_t *value)
{
	char *end;
	errno = 0;
	unsigned long long n = strtoull(s, &end, 10);

	if (errno || s[0] == '\0' || *end != '\0')
		return -1;

	*value = (uint64_t)n;
	return 0;
}

int main(int argc, char **argv)
{
	if (argc != 3) {
		fprintf(stderr, "Usage: %s RAW_FILE START_SECTOR\n", argv[0]);
		return 2;
	}

	uint64_t start_sector;
	if (parse_sector(argv[2], &start_sector) != 0) {
		fprintf(stderr, "START_SECTOR must be a nonnegative integer.\n");
		return 2;
	}

	int in_fd = open(argv[1], O_RDONLY);
	if (in_fd < 0) {
		perror("open input");
		return 1;
	}

	struct stat input_stat;
	if (fstat(in_fd, &input_stat) < 0 || !S_ISREG(input_stat.st_mode)) {
		fprintf(stderr, "Input must be a regular file.\n");
		close(in_fd);
		return 1;
	}

	uint64_t input_bytes = (uint64_t)input_stat.st_size;
	if (start_sector > UINT64_MAX / SECTOR_SIZE) {
		fprintf(stderr, "Sector offset is too large.\n");
		close(in_fd);
		return 1;
	}
	uint64_t start_byte = start_sector * SECTOR_SIZE;

	int out_fd = open(DEVICE, O_RDWR | O_SYNC);
	if (out_fd < 0) {
		perror("open device (try running with sudo)");
		close(in_fd);
		return 1;
	}

	uint64_t device_bytes;
	if (ioctl(out_fd, BLKGETSIZE64, &device_bytes) < 0) {
		perror("BLKGETSIZE64");
		close(out_fd);
		close(in_fd);
		return 1;
	}

	if (start_byte > device_bytes || input_bytes > device_bytes - start_byte) {
		fprintf(stderr, "The file would extend past the end of %s.\n", DEVICE);
		close(out_fd);
		close(in_fd);
		return 1;
	}

	printf("About to write %" PRIu64 " bytes from %s to %s at sector %" PRIu64 ".\n",
		   input_bytes, argv[1], DEVICE, start_sector);
	printf("This overwrites data in that range. Type WRITE to proceed: ");
	fflush(stdout);

	char confirmation[32];
	if (!fgets(confirmation, sizeof confirmation, stdin) ||
		strcmp(confirmation, "WRITE\n") != 0) {
		fprintf(stderr, "Cancelled.\n");
		close(out_fd);
		close(in_fd);
		return 1;
	}

	if (lseek(out_fd, (off_t)start_byte, SEEK_SET) < 0) {
		perror("lseek");
		close(out_fd);
		close(in_fd);
		return 1;
	}

	unsigned char buffer[BUFFER_SIZE];
	uint64_t remaining = input_bytes;

	while (remaining > 0) {
		size_t wanted = remaining < sizeof buffer ? (size_t)remaining : sizeof buffer;
		ssize_t n = read(in_fd, buffer, wanted);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			perror("read input");
			close(out_fd);
			close(in_fd);
			return 1;
		}
		if (n == 0) {
			fprintf(stderr, "Input file ended unexpectedly.\n");
			close(out_fd);
			close(in_fd);
			return 1;
		}

		size_t written = 0;
		while (written < (size_t)n) {
			ssize_t m = write(out_fd, buffer + written, (size_t)n - written);
			if (m < 0) {
				if (errno == EINTR)
					continue;
				perror("write device");
				close(out_fd);
				close(in_fd);
				return 1;
			}
			written += (size_t)m;
		}

		remaining -= (uint64_t)n;
	}

	if (fsync(out_fd) < 0) {
		perror("fsync");
		close(out_fd);
		close(in_fd);
		return 1;
	}

	close(out_fd);
	close(in_fd);
	puts("Write complete.");
	return 0;
}