#ifndef __TFT_LCD_H
#define __TFT_LCD_H

#include <gd32e23x.h>


void TFT_LCD_Init(void);
void LCD_Chip_Init(void);
void LCD_Clear(uint16_t Color);
void LCD_Display(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, const uint8_t *pix_data);
void LCD_Display_Color(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t Color);
void LCD_Display_DrawPoint(uint16_t x, uint16_t y, uint16_t color);
void LCD_Draw_Run(uint16_t x, uint16_t y, const uint16_t *colors, uint8_t n);	/* 单独画同行连续n点(1≤n) */
void LCD_Runs_Begin(void);														/* 批量run绘制开始: CS保持低 */
void LCD_Runs_Window(uint16_t x, uint16_t y, uint16_t len);						/* 批内定位run窗口(同行省略RASET)并进入写显存, 自动等待上一段DMA排空 */
void LCD_Runs_Push(const uint16_t *colors, uint16_t n);							/* 批内阻塞推像素, 可多次调用 */
void LCD_Runs_Push_Async(const uint16_t *swapped_colors, uint16_t n);			/* 批内异步DMA推像素(字节序需预翻转), 立即返回 */
void LCD_Runs_Draw(uint16_t x, uint16_t y, const uint16_t *colors, uint8_t n);	/* 批内画一个同行连续run(=Window+Push) */
void LCD_Runs_End(void);														/* 批量run绘制结束(等待DMA排空) */
void Rounded_Rectangle(uint16_t X0, uint16_t Y0, uint16_t X1, uint16_t Y1, uint16_t R, uint16_t Colour);
void LCD_ShowChar(uint16_t x, uint16_t y, uint8_t num, uint16_t fc, uint16_t bc, uint8_t sizey);
void LCD_ShowIntNum(uint16_t x, uint16_t y, uint32_t num, uint8_t len, uint16_t fc, uint16_t bc, uint8_t sizey);
void LCD_ShowString(uint16_t x, uint16_t y, const char *p, uint16_t fc, uint16_t bc, uint8_t sizey);
void LCD_Show_Float(uint16_t x, uint16_t y, float num, uint8_t len, uint8_t decimals, uint16_t fc, uint16_t bc, uint8_t sizey, uint8_t Mode, uint16_t SUM_width);

/* RGB565常用颜色 */
#define BLACK			0x0000
#define WHITE			0xFFFF
#define RED				0xF800
#define GREEN			0x07E0
#define BLUE			0x001F
#define BRED			0xF81F
#define GRED			0xFFE0
#define GBLUE			0x07FF
#define MAGENTA			0xF81F
#define CYAN			0x7FFF
#define YELLOW			0xFFE0
#define BROWN			0xBC40
#define BRRED			0xFC07
#define GRAY			0x8430
#define DARKBLUE		0x01CF
#define LIGHTBLUE		0x7D7C
#define GRAYBLUE		0x5458
#define LIGHTGREEN		0x841F
#define LGRAY			0xC618
#define LGRAYBLUE		0xA651
#define LBBLUE			0x2B12

#endif
