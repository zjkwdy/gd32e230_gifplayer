#ifndef HARDWARE_SPI_H
#define HARDWARE_SPI_H


#include <gd32e23x.h>

/* SPI0 -> TFT LCD (PB3=SCK PB5=MOSI, 单线只发) */
void Hardware_SPI0_Init(void);
void SPI0_Wait_Idle(void);												/* 等待DMA状态机空闲且移位完成(拉高CS前调用) */
void SPI0_Frame_16Bit(void);											/* 切换16位数据帧 */
void SPI0_Frame_8Bit(void);												/* 切换8位数据帧 */
uint8_t SPI0_DMA_Send16(const void *buff, uint32_t count, uint8_t mem_inc);/* 异步DMA发送16位数据(16位帧下用), count=半字数, mem_inc=0地址固定(纯色填充); 繁忙返回0 */
uint8_t SPI0_DMA_Send8(const void *buff, uint32_t count, uint8_t mem_inc);	/* 异步DMA发送8位数据(8位帧下用), count=字节数; 繁忙返回0 */
uint8_t SPI0_DMA_Busy(void);											/* SPI0发送状态机是否繁忙 */

/* 阻塞写一字节(8位帧), 热路径强制内联 */
static inline void SPI0_Write(uint8_t data)
{
	while(0U == (SPI_STAT(SPI0) & SPI_STAT_TBE));
	SPI_DATA(SPI0) = data;
}

/* SPI1 -> NorFlash (PB13=SCK PB14=MISO PB15=MOSI, 全双工) */
void Hardware_SPI1_Init(void);
uint8_t SPI1_Transfer_Byte(uint8_t data);								/* 阻塞收发一字节 */
void SPI1_Set_Done_Callback(void (*cb)(void));							/* 注册DMA传输完成回调(中断上下文执行, 用于自动拉高CS) */
uint8_t SPI1_DMA_Receive_Async(uint8_t *rx_data, uint32_t length);		/* 异步DMA只收(发0xFF哑元), length任意大小; 繁忙返回0 */
uint8_t SPI1_DMA_Busy(void);											/* SPI1收发状态机是否繁忙 */
void SPI1_DMA_Send(const uint8_t *tx_data, uint32_t length);			/* DMA只发, 阻塞至完成 */
void SPI1_DMA_Receive(uint8_t *rx_data, uint32_t length);				/* DMA只收, 阻塞至完成 */

#endif
