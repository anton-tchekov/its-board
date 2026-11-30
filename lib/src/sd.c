/**
 * @file    sd.c
 * @author  Anton Tchekov
 * @version 0.1
 * @date    2023-09-24
 */

#include "sd.h"
#include "sd_ll.h"
#include "spi_ll.h"
#include "delay.h"
#include <stdio.h>
#include <inttypes.h>

/** SD card block size in bytes */
#define SD_BLOCK_SIZE           512

/** SD card block size as a power of two */
#define SD_BLOCK_SIZE_POT         9

/** SD go to idle state command */
#define CMD_GO_IDLE_STATE      0x00

/** SD send IF cond */
#define CMD_SEND_IF_COND       0x08

/** SD read card-specific data register */
#define CMD_SEND_CSD           0x09

/** SD read card identification number */
#define CMD_SEND_CID           0x0A

/** SD set block length command */
#define CMD_SET_BLOCKLEN       0x10

/** SD read single block command */
#define CMD_READ_SINGLE_BLOCK  0x11

/** SD write single block command */
#define CMD_WRITE_SINGLE_BLOCK 0x18

/** SD read multiple blocks command */
#define CMD_READ_MULTIPLE_BLOCK  0x12

/** SD stop transmission command */
#define CMD_STOP_TRANSMISSION    0x0C

/** SDHC set OP cond */
#define CMD_SEND_OP_COND       0x01

/** SD set OP cond */
#define CMD_SD_SEND_OP_COND    0x29

/** SD send app command */
#define CMD_APP                0x37

/** SD read operation conditions register */
#define CMD_READ_OCR           0x3A

/** SD idle */
#define IDLE_STATE             (1 << 0)

/** SD illegal command */
#define ILLEGAL_CMD            (1 << 2)

static void _sd_command_start(uint8_t cmd, uint32_t arg)
{
	spi_ll_xchg(0xFF);
	spi_ll_xchg(0x40 | cmd);
	spi_ll_xchg((arg >> 24) & 0xFF);
	spi_ll_xchg((arg >> 16) & 0xFF);
	spi_ll_xchg((arg >> 8) & 0xFF);
	spi_ll_xchg((arg >> 0) & 0xFF);
}

static uint8_t _sd_command(uint8_t cmd, uint32_t arg)
{
	uint8_t i, response;
	_sd_command_start(cmd, arg);
	switch(cmd)
	{
	case CMD_GO_IDLE_STATE:
		spi_ll_xchg(0x95);
		break;

	case CMD_SEND_IF_COND:
		spi_ll_xchg(0x87);
		break;

	default:
		spi_ll_xchg(0xFF);
		break;
	}

	for(i = 0; i < 10 && ((response = spi_ll_xchg(0xFF)) == 0xFF); ++i) {}
	return response;
}

static int _sd_command_try(uint8_t cmd, uint32_t arg)
{
	uint8_t i, response;
	_sd_command_start(cmd, arg);
	spi_ll_xchg(0xFF);
	for(i = 0; ; ++i)
	{
		response = spi_ll_xchg(0xFF);
		if(response != 0xFF)
		{
			break;
		}

		if(i >= 10)
		{
			return SD_TIMEOUT;
		}
	}

	if(response)
	{
		sd_ll_deselect();
		return SD_FAILURE;
	}

	return SD_SUCCESS;
}


int _sd_init(SD *sd)
{
	uint8_t response;
	uint16_t i;
	uint32_t arg;

	sd_ll_deselect();
	spi_ll_slow();
	sd->CardType = 0;
	for(i = 0; i < 10; ++i)
	{
		spi_ll_xchg(0xFF);
	}

	sd_ll_select();
	for(i = 0; ; ++i)
	{
		if(_sd_command(CMD_GO_IDLE_STATE, 0) == IDLE_STATE)
		{
			break;
		}

		if(i == 0x1FF)
		{
			sd_ll_deselect();
			spi_ll_fast();
			return SD_TIMEOUT;
		}
	}

	if((_sd_command(CMD_SEND_IF_COND, 0x1AA) & ILLEGAL_CMD) == 0)
	{
		spi_ll_xchg(0xFF);
		spi_ll_xchg(0xFF);
		if(((spi_ll_xchg(0xFF) & 0x01) == 0) ||
			(spi_ll_xchg(0xFF) != 0xAA))
		{
			sd_ll_deselect();
			spi_ll_fast();
			return SD_FAILURE;
		}

		sd->CardType |= SD_2;
	}
	else
	{
		_sd_command(CMD_APP, 0);
		if((_sd_command(CMD_SD_SEND_OP_COND, 0) & ILLEGAL_CMD) == 0)
		{
			sd->CardType |= SD_1;
		}
	}

	for(i = 0; ; ++i)
	{
		if(sd->CardType & (SD_1 | SD_2))
		{
			arg = 0;
			if(sd->CardType & SD_2)
			{
				arg = 0x40000000;
			}

			_sd_command(CMD_APP, 0);
			response = _sd_command(CMD_SD_SEND_OP_COND, arg);
		}
		else
		{
			response = _sd_command(CMD_SEND_OP_COND, 0);
		}

		if((response & IDLE_STATE) == 0)
		{
			break;
		}

		if(i == 0x7FFF)
		{
			sd_ll_deselect();
			spi_ll_fast();
			return SD_TIMEOUT;
		}
	}

	if(sd->CardType & SD_2)
	{
		if(_sd_command(CMD_READ_OCR, 0))
		{
			sd_ll_deselect();
			spi_ll_fast();
			return SD_FAILURE;
		}

		if(spi_ll_xchg(0xFF) & 0x40)
		{
			sd->CardType |= SD_HC;
		}

		spi_ll_xchg(0xFF);
		spi_ll_xchg(0xFF);
		spi_ll_xchg(0xFF);
	}

	if(_sd_command(CMD_SET_BLOCKLEN, SD_BLOCK_SIZE))
	{
		sd_ll_deselect();
		spi_ll_fast();
		return SD_FAILURE;
	}

	sd_ll_deselect();
	spi_ll_fast();
	delay_ms(20);
	return SD_SUCCESS;
}

int _sd_info(SD *sd)
{
	uint8_t i, b, csd_read_bl_len, csd_c_size_mult, csd_structure;
	uint16_t j, csd_c_size;

	sd->Serial = 0;
	sd->Manufacturer = 0;
	sd->Revision = 0;
	sd->ManufacturingYear = 0;
	sd->ManufacturingMonth = 0;

	sd_ll_select();

	/* Read CID register */
	_sd_command(CMD_SEND_CID, 0);
	j = 0;
	while(spi_ll_xchg(0xFF) != 0xFE)
	{
		if(++j > 0x7FFF)
		{
			sd_ll_deselect();
			return SD_TIMEOUT;
		}
	}

	for(i = 0; i < 18; ++i)
	{
		b = spi_ll_xchg(0xFF);
		switch(i)
		{
		case 0:
			sd->Manufacturer = b;
			break;

		case 1:
		case 2:
			sd->OEM[i - 1] = b;
			break;

		case 3:
		case 4:
		case 5:
		case 6:
		case 7:
			sd->ProductName[i - 3] = b;
			break;

		case 8:
			sd->ProductName[5] = '\0';
			sd->Revision = b;
			break;

		case 9:
		case 10:
		case 11:
		case 12:
			sd->Serial |= (uint32_t)b << ((12 - i) * 8);
			break;

		case 13:
			sd->ManufacturingYear = b << 4;
			break;

		case 14:
			sd->ManufacturingYear |= b >> 4;
			sd->ManufacturingMonth = b & 0x0f;
			break;
		}
	}

	/* Read CSD register */
	csd_read_bl_len = 0;
	csd_c_size_mult = 0;
	csd_structure = 0;
	csd_c_size = 0;

	_sd_command(CMD_SEND_CSD, 0);
	j = 0;
	while(spi_ll_xchg(0xFF) != 0xFE)
	{
		if(++j > 0x7FFF)
		{
			sd_ll_deselect();
			return SD_TIMEOUT;
		}
	}

	for(i = 0; i < 18; ++i)
	{
		b = spi_ll_xchg(0xFF);
		if(i == 0)
		{
			csd_structure = b >> 6;
		}
		else
		{
			if(csd_structure == 0x01)
			{
				switch(i)
				{
				case 7:
					b &= 0x3f;
					/* fall through */

				case 8:
				case 9:
					csd_c_size <<= 8;
					csd_c_size |= b;
					++csd_c_size;
					sd->Capacity = (uint32_t)csd_c_size << 10;
				}
			}
			else if(csd_structure == 0x00)
			{
				switch(i)
				{
				case 5:
					csd_read_bl_len = b & 0x0F;
					break;

				case 6:
					csd_c_size = b & 0x03;
					csd_c_size <<= 8;
					break;

				case 7:
					csd_c_size |= b;
					csd_c_size <<= 2;
					break;

				case 8:
					csd_c_size |= b >> 6;
					++csd_c_size;
					break;

				case 9:
					csd_c_size_mult = b & 0x03;
					csd_c_size_mult <<= 1;
					break;

				case 10:
					csd_c_size_mult |= b >> 7;
					sd->Capacity = ((uint32_t)csd_c_size <<
						(csd_c_size_mult + csd_read_bl_len + 2)) >> 9;
					break;
				}
			}
		}
	}

	sd_ll_deselect();
	return SD_SUCCESS;
}

int sd_init(SD *sd)
{
	int ret;

	ret = _sd_init(sd);
	if(ret) { return ret; }

	ret = _sd_info(sd);
	if(ret) { return ret; }

	return 0;
}


/**
 * @brief Convert block number to internal SD address
 *        since SD uses byte address but SDHC uses block number
 *
 * @param block Block number
 * @return Internal Address
 */
static uint32_t _sd_block_addr(SD *sd, uint32_t block)
{
	return sd->CardType & SD_HC ? block : (block << SD_BLOCK_SIZE_POT);
}

static uint32_t _sd_wait_ready(int target)
{
	uint16_t i;
	for(i = 0; spi_ll_xchg(0xFF) != target; ++i)
	{
		if(i == 0xFFFF)
		{
			sd_ll_deselect();
			return SD_TIMEOUT;
		}
	}

	return SD_SUCCESS;
}

int sd_read_block(SD *sd, uint32_t block, uint8_t *data)
{
	int ret;
	uint16_t i;
	sd_ll_select();
	ret = _sd_command_try(CMD_READ_SINGLE_BLOCK, _sd_block_addr(sd, block));
	if(ret) { return ret; }
	ret = _sd_wait_ready(0xFE);
	if(ret) { return ret; }
	for(i = 0; i < SD_BLOCK_SIZE; ++i)
	{
		data[i] = spi_ll_xchg(0xFF);
	}

	spi_ll_xchg(0xFF);
	spi_ll_xchg(0xFF);
	spi_ll_xchg(0xFF);
	sd_ll_deselect();
	return SD_SUCCESS;
}

int sd_write_block(SD *sd, uint32_t block, const uint8_t *data)
{
	int ret;
	uint16_t i;
	sd_ll_select();
	ret = _sd_command_try(CMD_WRITE_SINGLE_BLOCK, _sd_block_addr(sd, block));
	if(ret) { return ret; }
	spi_ll_xchg(0xFE);
	for(i = 0; i < SD_BLOCK_SIZE; ++i)
	{
		spi_ll_xchg(data[i]);
	}

	spi_ll_xchg(0xFF);
	spi_ll_xchg(0xFF);
	ret = _sd_wait_ready(0xFF);
	if(ret) { return ret; }
	spi_ll_xchg(0xFF);
	sd_ll_deselect();
	return SD_SUCCESS;
}

int sd_read(SD *sd, uint32_t start, uint32_t count, void *data)
{
	uint32_t end = start + count;
	uint8_t *data8 = data;
	for(; start < end; ++start)
	{
		int ret = sd_read_block(sd, start, data8);
		if(ret) { return ret; }
		data8 += SD_BLOCK_SIZE;
	}

	return SD_SUCCESS;
}

int sd_read_multiple_blocks(SD *sd, uint32_t start, uint32_t count, void *data)
{
	uint32_t block;
	uint32_t i;
	uint8_t *data8 = (uint8_t *)data;
	uint8_t response;
	uint8_t stop_response;

	if(count == 0)
	{
		return SD_SUCCESS;
	}

	sd_ll_select();
	_sd_command_start(CMD_READ_MULTIPLE_BLOCK, _sd_block_addr(sd, start));
	spi_ll_xchg(0xFF);

	for(i = 0; i < 10; ++i)
	{
		response = spi_ll_xchg(0xFF);
		if(response != 0xFF)
		{
			break;
		}
	}

	if(response != 0x00)
	{
		sd_ll_deselect();
		return (i >= 10) ? SD_TIMEOUT : SD_FAILURE;
	}

	for(block = 0; block < count; ++block)
	{
		for(i = 0; ; ++i)
		{
			response = spi_ll_xchg(0xFF);
			if(response == 0xFE)
			{
				break;
			}

			if(response != 0xFF)
			{
				goto read_error;
			}

			if(i >= 1000000UL)
			{
				goto read_timeout;
			}
		}

		for(i = 0; i < SD_BLOCK_SIZE; ++i)
		{
			data8[i] = spi_ll_xchg(0xFF);
		}

		spi_ll_xchg(0xFF);
		spi_ll_xchg(0xFF);
		data8 += SD_BLOCK_SIZE;
	}

	_sd_command_start(CMD_STOP_TRANSMISSION, 0);
	spi_ll_xchg(0xFF);
	spi_ll_xchg(0xFF);
	for(i = 0; i < 10; ++i)
	{
		stop_response = spi_ll_xchg(0xFF);
		if(stop_response != 0xFF)
		{
			break;
		}
	}

	if(stop_response != 0x00)
	{
		sd_ll_deselect();
		return (i >= 10) ? SD_TIMEOUT : SD_FAILURE;
	}

	for(i = 0; i < 1000000UL; ++i)
	{
		if(spi_ll_xchg(0xFF) == 0xFF)
		{
			sd_ll_deselect();
			return SD_SUCCESS;
		}
	}

	sd_ll_deselect();
	return SD_TIMEOUT;

read_error:
	_sd_command_start(CMD_STOP_TRANSMISSION, 0);
	spi_ll_xchg(0xFF);
	spi_ll_xchg(0xFF);
	for(i = 0; i < 10; ++i)
	{
		stop_response = spi_ll_xchg(0xFF);
		if(stop_response != 0xFF)
		{
			break;
		}
	}

	for(i = 0; i < 1000000UL; ++i)
	{
		if(spi_ll_xchg(0xFF) == 0xFF)
		{
			break;
		}
	}

	sd_ll_deselect();
	return SD_FAILURE;

read_timeout:
	_sd_command_start(CMD_STOP_TRANSMISSION, 0);
	spi_ll_xchg(0xFF);
	spi_ll_xchg(0xFF);
	for(i = 0; i < 10; ++i)
	{
		stop_response = spi_ll_xchg(0xFF);
		if(stop_response != 0xFF)
		{
			break;
		}
	}

	for(i = 0; i < 1000000UL; ++i)
	{
		if(spi_ll_xchg(0xFF) == 0xFF)
		{
			break;
		}
	}

	sd_ll_deselect();
	return SD_TIMEOUT;
}

int sd_write(SD *sd, uint32_t start, uint32_t count, const void *data)
{
	uint32_t end = start + count;
	const uint8_t *data8 = data;
	for(; start < end; ++start)
	{
		int ret = sd_write_block(sd, start, data8);
		if(ret) { return ret; }
		data8 += SD_BLOCK_SIZE;
	}

	return SD_SUCCESS;
}
