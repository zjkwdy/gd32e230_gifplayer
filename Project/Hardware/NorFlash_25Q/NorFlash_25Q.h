#ifndef _NORFLASH_25Q_H
#define _NORFLASH_25Q_H

#include <gd32e23x.h>


/* CS是热路径(含DMA完成中断), 直接写BOP/BC寄存器 */
#define NORFLASH_CS(x)			((x) ? (GPIO_BOP(GPIOB) = GPIO_PIN_12) : (GPIO_BC(GPIOB) = GPIO_PIN_12))
#define NORFLASH_WP(x)			gpio_bit_write(GPIOB, GPIO_PIN_10, (bit_status)(x))
#define NORFLASH_HOLD(x)		gpio_bit_write(GPIOB, GPIO_PIN_11, (bit_status)(x))

/* 命令字 */
#define SPIFlash_Read_Device_ID				(0x90)
#define SPIFlash_Read_JEDEC_ID				(0x9F)
#define SPIFlash_Read_Unique_ID				(0x4B)
#define SPIFlash_Write_Enable				(0x06)
#define SPIFlash_Status_Write_Enable		(0x50)
#define SPIFlash_Write_Disable				(0x04)
#define SPIFlash_Read_Status1				(0x05)
#define SPIFlash_Read_Status2				(0x35)
#define SPIFlash_Write_Status1				(0x01)
#define SPIFlash_Read						(0x03)
#define SPIFlash_Fast_Read					(0x0B)
#define SPIFlash_Page_Program				(0x02)
#define SPIFlash_Sector_Erase_4K			(0x20)
#define SPIFlash_Block_Erase_32K			(0x52)
#define SPIFlash_Block_Erase_64K			(0xD8)
#define SPIFlash_Chip_Erase					(0xC7)

/* 状态寄存器位(S2<<8|S1) */
#define SPIFlash_Status_BUSY				(0x01U << 0)
#define SPIFlash_Status_WEL					(0x01U << 1)
#define SPIFlash_Status_QE					(0x01U << 9)

extern uint16_t NorFlash_ID;
extern uint32_t NorFlash_JID;
extern uint8_t NorFlash_UID[16];

void NorFlash_25Q_Init(void);														/* IO初始化并读取ID */
void NorFlash_25Q_ReleaseBus(void);													/* 释放SPI总线: CS+SCK+MISO+MOSI→浮空, WP+HOLD→高 */
uint16_t NorFlash_25Q_Read_ID(void);												/* 读设备ID */
uint32_t NorFlash_25Q_Read_JEDEC_ID(void);											/* 读JEDEC ID */
void NorFlash_25Q_Unique_ID(uint8_t *Buffer);										/* 读唯一ID(16字节) */
uint16_t NorFlash_25Q_Read_Status(void);											/* 读状态(S2<<8|S1) */
void NorFlash_25Q_Set_Write(void);													/* 写使能 */
void NorFlash_25Q_Wait_Busy(void);													/* 等待空闲 */
void NorFlash_25Q_Write_Status(uint16_t Status);									/* 写状态 */
void NorFlash_25Q_Check_QE(void);													/* 检查并使能QE */
void NorFlash_25Q_Chip_Erase(void);													/* 全片擦除 */
void NorFlash_25Q_4K_Section_Erase(uint32_t addr);									/* 4KB扇区擦除 */
void NorFlash_25Q_32K_Block_Erase(uint32_t addr);									/* 32KB块擦除 */
void NorFlash_25Q_64K_Block_Erase(uint32_t addr);									/* 64KB块擦除 */
void NorFlash_25Q_Read_Buffer(uint32_t addr, uint8_t *Buffer, uint32_t Length);		/* 读数据(阻塞) */
void NorFlash_25Q_Read_Async(uint32_t addr, uint8_t *Buffer, uint32_t Length);		/* 异步读数据: 发完命令头立即返回, DMA后台传输, 完成中断自动拉高CS */
uint8_t NorFlash_25Q_Read_Busy(void);												/* 异步读是否进行中 */
void NorFlash_25Q_Read_Wait(void);													/* 等待异步读完成 */
void NorFlash_25Q_Page_Write_Buffer(uint32_t addr, uint8_t *Buffer, uint32_t Length);/* 页内写数据(≤256字节) */

#endif
