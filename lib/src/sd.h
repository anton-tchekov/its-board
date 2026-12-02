/**
 * @file    sd.h
 * @author  Anton Tchekov
 * @version 0.1
 * @date    2023-09-24
 * @brief   SD-card driver
 */

#ifndef __SD_H__
#define __SD_H__

#include <stdint.h>

/** SD card type 1 */
#define SD_1                   (1 << 0)

/** SD card type 2 */
#define SD_2                   (1 << 1)

/** SDHC card type */
#define SD_HC                  (1 << 2)

/** SD card block size in bytes */
#define SD_BLOCK_SIZE           512

/** SD card block size as a power of two */
#define SD_BLOCK_SIZE_POT         9

/** SD card data */
typedef struct
{
	/** SD card serial number */
	uint32_t Serial;

	/** SD card capacity in blocks */
	uint32_t Capacity;

	/** SD card OEM name: 2 characters + null-terminator */
	uint8_t OEM[3];

	/** SD card product name: 5 characters + null-terminator */
	uint8_t ProductName[6];

	/** SD manufacturer ID */
	uint8_t Manufacturer;

	/** SD card revision number as packed BCD */
	uint8_t Revision;

	/** SD card manufacturing year after 2000 */
	uint8_t ManufacturingYear;

	/** SD card manufacturing month number */
	uint8_t ManufacturingMonth;

	/** SD card type: SD1 / SD2 / SDHC */
	uint8_t CardType;
} SD;

extern SD *sd;

enum
{
	SD_SUCCESS,
	SD_FAILURE,
	SD_TIMEOUT
};

/**
 * @brief Get SD card capacity
 *
 * @return Capacity in 512-byte blocks
 */
static inline uint32_t sd_size(void)
{
	return sd->Capacity;
}

/**
 * @brief Initialize SD card
 *
 * @return Status code
 */
int sd_init(void);

/**
 * @brief Read multiple 512-byte blocks from SD-card
 *
 * @param start Block number to start at
 * @param count Number of blocks to read
 * @param buf Pointer to buffer for read data
 * @return Status code
 */
int sd_read(uint32_t start, uint32_t count, void *data);

/**
 * @brief Write multiple 512-byte blocks to SD-card
 *
 * @param start Block number to start at
 * @param count Number of blocks to write
 * @param buf Pointer to buffer with data to write
 * @return Status code
 */
int sd_write(uint32_t start, uint32_t count, const void *data);

int sd_read_multiple_blocks(uint32_t start, uint32_t count, void *data);

#endif /* __SD_H__ */
