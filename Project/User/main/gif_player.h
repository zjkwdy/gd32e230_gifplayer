#ifndef __GIF_PLAYER_H
#define __GIF_PLAYER_H

#include <gd32e23x.h>

/******************************************************************************
NorFlash中的动图数据格式(小端, 由上位机gif2bin生成):
偏移0    : 头部16字节 {u32 magic="GDIF", u16 宽, u16 高, u16 总帧数, u16 帧间隔ms, u32 保留}
偏移16   : u16 调色板[256] RGB565 (固定512字节)
偏移528  : 首帧 240*240字节调色板下标
之后     : 每帧差分 {u32 diff[1800]位图(7200字节) + u8 diff_colors[变化像素数]}

动图包格式(由上位机makepack把多个bin合并, 每个动图4KB对齐):
偏移0    : {u32 magic="GPAK", u16 数量, u16 保留}
偏移8    : {u32 offset, u32 size}[数量]  offset相对包起始
******************************************************************************/

/* GIF_Pack_Tick 返回值 */
#define GIF_TICK_OK			0			/* 播放一帧, 同张图还有帧 */
#define GIF_TICK_GIF_DONE	1			/* 当前GIF播完, 已切换到下一张 */
#define GIF_TICK_PACK_DONE	2			/* 包内全部播完, 已循环回首 */

/* 播放器模式 */
#define GIF_MODE_SINGLE		0			/* 单张GIF循环 */
#define GIF_MODE_PACK		1			/* 包内全部轮播 */

/* I2C命令值(写寄存器0x1) */
#define GIF_CMD_SINGLE		0			/* 切换到单张循环 */
#define GIF_CMD_PACK		1			/* 切换到包轮播 */
#define GIF_CMD_NEXT		2			/* 下一张(执行, 不改变模式) */
#define GIF_CMD_PREV		3			/* 上一张(执行, 不改变模式) */

/* --- API --- */
void GIF_Pack_Begin(uint32_t pack_addr, uint16_t loops_each);	/* 起播: 读包头, 开第一张GIF */
uint8_t GIF_Pack_Tick(void);									/* 每帧调一次: 0=继续, 1=切图, 2=包循环 */
void GIF_Pack_Done(void);										/* 跳到下一张GIF(状态切换出PAUSED后调用) */
uint8_t GIF_Pack_Busy(void);									/* 异步Flash读取进行中时返回1 */
void GIF_Pack_SetMode(uint8_t mode);							/* 设置播放模式: GIF_MODE_SINGLE/PACK */
uint8_t GIF_Pack_GetMode(void);									/* 获取当前模式 */
void GIF_Pack_Next(void);										/* 跳到下一张(执行, 不改变模式) */
void GIF_Pack_Prev(void);										/* 跳到上一张 */

#endif
