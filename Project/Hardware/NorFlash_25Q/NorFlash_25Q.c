#include "NorFlash_25Q.h"
#include "Hardware_SPI.h"

uint16_t NorFlash_ID;
uint32_t NorFlash_JID;
uint8_t NorFlash_UID[16];

/* 拉低片选并发送 命令+24位地址(公共时序, 调用方负责拉高CS) */
static void NorFlash_Cmd_Addr(uint8_t cmd, uint32_t addr)
{
	NorFlash_25Q_Read_Wait();							/* 有异步DMA未完成则先等待 */
	NORFLASH_CS(0);
	SPI1_Transfer_Byte(cmd);
	SPI1_Transfer_Byte((uint8_t)(addr >> 16));
	SPI1_Transfer_Byte((uint8_t)(addr >> 8));
	SPI1_Transfer_Byte((uint8_t)addr);
}

/* 只发单命令的短时序 */
static void NorFlash_Cmd(uint8_t cmd)
{
	NorFlash_25Q_Read_Wait();
	NORFLASH_CS(0);
	SPI1_Transfer_Byte(cmd);
	NORFLASH_CS(1);
}

/* DMA传输完成回调(中断上下文): 自动拉高片选 */
static void NorFlash_DMA_Done(void)
{
	NORFLASH_CS(1);
}

void NorFlash_25Q_Init(void)
{
	rcu_periph_clock_enable(RCU_GPIOB);
	gpio_mode_set(GPIOB, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO_PIN_10|GPIO_PIN_11|GPIO_PIN_12);
	gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_10|GPIO_PIN_11|GPIO_PIN_12);
	gpio_bit_set(GPIOB, GPIO_PIN_10|GPIO_PIN_11|GPIO_PIN_12);		/* WP/HOLD/CS全部置高 */
	SPI1_Set_Done_Callback(NorFlash_DMA_Done);
	NorFlash_ID = NorFlash_25Q_Read_ID();
	NorFlash_JID = NorFlash_25Q_Read_JEDEC_ID();
	NorFlash_25Q_Unique_ID(NorFlash_UID);
}

void NorFlash_25Q_ReleaseBus(void)
{
	/* CS+SCK+MOSI → 浮空输入, WP+HOLD → 拉高(外接上拉也可, 这里主动输出高) */
	gpio_mode_set(GPIOB, GPIO_MODE_INPUT, GPIO_PUPD_NONE, GPIO_PIN_12|GPIO_PIN_13|GPIO_PIN_14|GPIO_PIN_15);
	gpio_bit_set(GPIOB, GPIO_PIN_10|GPIO_PIN_11);					/* WP/HOLD保持高 */
}

uint16_t NorFlash_25Q_Read_ID(void)
{
	uint16_t id;
	NorFlash_Cmd_Addr(SPIFlash_Read_Device_ID, 0);
	id  = (uint16_t)SPI1_Transfer_Byte(0xFF) << 8;
	id |= SPI1_Transfer_Byte(0xFF);
	NORFLASH_CS(1);
	return id;
}

uint32_t NorFlash_25Q_Read_JEDEC_ID(void)
{
	uint32_t id;
	NorFlash_25Q_Read_Wait();
	NORFLASH_CS(0);
	SPI1_Transfer_Byte(SPIFlash_Read_JEDEC_ID);
	id  = (uint32_t)SPI1_Transfer_Byte(0xFF) << 16;
	id |= (uint32_t)SPI1_Transfer_Byte(0xFF) << 8;
	id |= SPI1_Transfer_Byte(0xFF);
	NORFLASH_CS(1);
	return id;
}

void NorFlash_25Q_Unique_ID(uint8_t *Buffer)
{
	NorFlash_Cmd_Addr(SPIFlash_Read_Unique_ID, 0);		/* 命令+3哑元 */
	SPI1_DMA_Receive(Buffer, 16);						/* 完成中断自动拉高CS */
}

uint16_t NorFlash_25Q_Read_Status(void)
{
	uint16_t status;
	NorFlash_25Q_Read_Wait();
	NORFLASH_CS(0);
	SPI1_Transfer_Byte(SPIFlash_Read_Status1);
	status = SPI1_Transfer_Byte(0xFF);
	NORFLASH_CS(1);
	NORFLASH_CS(0);
	SPI1_Transfer_Byte(SPIFlash_Read_Status2);
	status |= (uint16_t)SPI1_Transfer_Byte(0xFF) << 8;
	NORFLASH_CS(1);
	return status;
}

void NorFlash_25Q_Set_Write(void)
{
	NorFlash_Cmd(SPIFlash_Write_Enable);
}

void NorFlash_25Q_Wait_Busy(void)
{
	NorFlash_25Q_Read_Wait();
	NORFLASH_CS(0);
	SPI1_Transfer_Byte(SPIFlash_Read_Status1);
	while(SPI1_Transfer_Byte(0xFF) & SPIFlash_Status_BUSY);
	NORFLASH_CS(1);
}

void NorFlash_25Q_Write_Status(uint16_t Status)
{
	NorFlash_Cmd(SPIFlash_Status_Write_Enable);
	NORFLASH_CS(0);
	SPI1_Transfer_Byte(SPIFlash_Write_Status1);
	SPI1_Transfer_Byte((uint8_t)Status);
	SPI1_Transfer_Byte((uint8_t)(Status >> 8));
	NORFLASH_CS(1);
}

void NorFlash_25Q_Check_QE(void)
{
	uint16_t status = NorFlash_25Q_Read_Status();
	if(0 == (status & SPIFlash_Status_QE))
	{
		NorFlash_25Q_Write_Status(status | SPIFlash_Status_QE);
		NorFlash_25Q_Wait_Busy();
	}
}

void NorFlash_25Q_Chip_Erase(void)
{
	NorFlash_Cmd(SPIFlash_Chip_Erase);
	NorFlash_25Q_Wait_Busy();
}

void NorFlash_25Q_4K_Section_Erase(uint32_t addr)
{
	NorFlash_Cmd_Addr(SPIFlash_Sector_Erase_4K, addr);
	NORFLASH_CS(1);
}

void NorFlash_25Q_32K_Block_Erase(uint32_t addr)
{
	NorFlash_Cmd_Addr(SPIFlash_Block_Erase_32K, addr);
	NORFLASH_CS(1);
}

void NorFlash_25Q_64K_Block_Erase(uint32_t addr)
{
	NorFlash_Cmd_Addr(SPIFlash_Block_Erase_64K, addr);
	NORFLASH_CS(1);
}

/* 异步读: 发完命令头启动DMA后立即返回, 传输完成中断自动拉高CS */
void NorFlash_25Q_Read_Async(uint32_t addr, uint8_t *Buffer, uint32_t Length)
{
	if(0 == Length)
		return;
	NorFlash_Cmd_Addr(SPIFlash_Fast_Read, addr);		/* Fast Read支持36MHz时钟 */
	SPI1_Transfer_Byte(0xFF);							/* Fast Read哑元周期 */
	SPI1_DMA_Receive_Async(Buffer, Length);
}

uint8_t NorFlash_25Q_Read_Busy(void)
{
	return SPI1_DMA_Busy();
}

void NorFlash_25Q_Read_Wait(void)
{
	while(SPI1_DMA_Busy());
}

void NorFlash_25Q_Read_Buffer(uint32_t addr, uint8_t *Buffer, uint32_t Length)
{
	NorFlash_25Q_Read_Async(addr, Buffer, Length);
	NorFlash_25Q_Read_Wait();
}

void NorFlash_25Q_Page_Write_Buffer(uint32_t addr, uint8_t *Buffer, uint32_t Length)
{
	NorFlash_Cmd_Addr(SPIFlash_Page_Program, addr);
	SPI1_DMA_Send(Buffer, Length);						/* 完成中断自动拉高CS */
}
