#include "LCD_Font.h"
#include "systick.h"
#include "Hardware_SPI.h"
#include <math.h>
#include "TFT_LCD.h"

/* 控制脚(PB3为SPI0_SCK, 屏的D/CX实际由PB4控制) */
#define TFT_LCD_RST(x)			gpio_bit_write(GPIOA, GPIO_PIN_12, (bit_status)(x))
#define TFT_LCD_IM12(x)			gpio_bit_write(GPIOF, GPIO_PIN_7, (bit_status)(x))
/* CS/DC是每像素级热路径, 直接写BOP/BC寄存器(单条str指令) */
#define TFT_LCD_CS(x)			((x) ? (GPIO_BOP(GPIOA) = GPIO_PIN_15) : (GPIO_BC(GPIOA) = GPIO_PIN_15))
#define TFT_LCD_DC(x)			((x) ? (GPIO_BOP(GPIOB) = GPIO_PIN_4) : (GPIO_BC(GPIOB) = GPIO_PIN_4))

/* 显示区偏移(240x240 ST7789为0) */
#define X_OFFSET				0
#define Y_OFFSET				0

static uint16_t Display_Buff[512];		/* 单字符渲染缓冲(最大16x32) */
static uint16_t LCD_Fill_Color;			/* 异步纯色填充的颜色(DMA期间必须常驻) */
static uint8_t LCD_Push_Active;			/* 异步推像素进行中(CS低电平, 16位帧) */

/*********************************************** 基础传输 ***********************************************/

/* 收尾上一次异步推像素: 等待DMA完成后拉高CS并恢复8位帧 */
static void LCD_Sync(void)
{
	if(LCD_Push_Active)
	{
		SPI0_Wait_Idle();
		TFT_LCD_CS(1);
		SPI0_Frame_8Bit();
		LCD_Push_Active = 0;
	}
}

static void LCD_Write_Cmd(uint8_t cmd)
{
	TFT_LCD_DC(0);
	TFT_LCD_CS(0);
	SPI0_Write(cmd);
	SPI0_Wait_Idle();
	TFT_LCD_CS(1);
	TFT_LCD_DC(1);
}

static void LCD_Write_Data(const uint8_t *data, uint32_t len)
{
	TFT_LCD_CS(0);
	while(len--)
		SPI0_Write(*data++);
	SPI0_Wait_Idle();
	TFT_LCD_CS(1);
}

/* 设置显示窗口并进入写显存状态(自动收尾上一次异步传输) */
static void LCD_Set_Window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
	uint8_t buf[4];
	LCD_Sync();
	x0 += X_OFFSET; x1 += X_OFFSET;
	y0 += Y_OFFSET; y1 += Y_OFFSET;
	buf[0] = x0 >> 8; buf[1] = (uint8_t)x0;
	buf[2] = x1 >> 8; buf[3] = (uint8_t)x1;
	LCD_Write_Cmd(0x2A);
	LCD_Write_Data(buf, 4);
	buf[0] = y0 >> 8; buf[1] = (uint8_t)y0;
	buf[2] = y1 >> 8; buf[3] = (uint8_t)y1;
	LCD_Write_Cmd(0x2B);
	LCD_Write_Data(buf, 4);
	LCD_Write_Cmd(0x2C);
}

/* 启动DMA推像素: mem_inc=1发送缓冲区(阻塞至完成,保证缓冲区可复用), mem_inc=0纯色异步填充(立即返回,CPU可继续干活) */
static void LCD_Push_Pixels(const uint16_t *pixels, uint32_t count, uint8_t mem_inc)
{
	SPI0_Frame_16Bit();
	TFT_LCD_CS(0);
	while(0 == SPI0_DMA_Send16(pixels, count, mem_inc));
	LCD_Push_Active = 1;
	if(mem_inc)
		LCD_Sync();
}

/*********************************************** 初始化 ***********************************************/

/* ST7789初始化序列: [命令, 参数长度, 延时ms, 参数...] */
static const uint8_t ST7789_Init_Seq[] = {
	0x36, 1,  0,   0x00,
	0x3A, 1,  0,   0x05,
	0xB2, 5,  0,   0x0C, 0x0C, 0x00, 0x33, 0x33,
	0xB7, 1,  0,   0x35,
	0xBB, 1,  0,   0x19,
	0xC0, 1,  0,   0x2C,
	0xC2, 1,  0,   0x01,
	0xC3, 1,  0,   0x12,
	0xC4, 1,  0,   0x20,
	0xC6, 1,  0,   0x0F,
	0xD0, 2,  0,   0xA4, 0xA1,
	0xE0, 14, 0,   0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F, 0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23,
	0xE1, 14, 0,   0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F, 0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23,
	0x21, 0,  0,
	0x11, 0,  120,
	0x29, 0,  0,
};

void LCD_Chip_Init(void)
{
	const uint8_t *p = ST7789_Init_Seq;
	const uint8_t *end = p + sizeof(ST7789_Init_Seq);
	while(p < end)
	{
		LCD_Write_Cmd(p[0]);
		if(p[1])
			LCD_Write_Data(&p[3], p[1]);
		if(p[2])
			delay_ms(p[2]);
		p += 3 + p[1];
	}
}

void TFT_LCD_Init(void)
{
	rcu_periph_clock_enable(RCU_GPIOA);
	rcu_periph_clock_enable(RCU_GPIOB);
	rcu_periph_clock_enable(RCU_GPIOF);
	/* PA1~PA7: 并口数据脚, SPI模式下固定拉低防浮空 */
	gpio_mode_set(GPIOA, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO_PIN_1|GPIO_PIN_2|GPIO_PIN_3|GPIO_PIN_4|GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7);
	gpio_output_options_set(GPIOA, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_1|GPIO_PIN_2|GPIO_PIN_3|GPIO_PIN_4|GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7);
	gpio_bit_reset(GPIOA, GPIO_PIN_1|GPIO_PIN_2|GPIO_PIN_3|GPIO_PIN_4|GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7);
	/* PA12=复位 PA15=片选 */
	gpio_mode_set(GPIOA, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO_PIN_12|GPIO_PIN_15);
	gpio_output_options_set(GPIOA, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_12|GPIO_PIN_15);
	gpio_bit_reset(GPIOA, GPIO_PIN_12|GPIO_PIN_15);
	/* PB4=数据/命令 */
	gpio_mode_set(GPIOB, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO_PIN_4);
	gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_4);
	/* PF6=RD(不使用) PF7=IM12接口选择 */
	gpio_mode_set(GPIOF, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO_PIN_6|GPIO_PIN_7);
	gpio_output_options_set(GPIOF, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_6|GPIO_PIN_7);

	TFT_LCD_IM12(1);		/* SPI模式 */
	TFT_LCD_CS(1);
	TFT_LCD_DC(1);
	TFT_LCD_RST(0);
	delay_ms(100);
	TFT_LCD_RST(1);
	delay_ms(120);
	LCD_Chip_Init();
}

/*********************************************** 绘图 ***********************************************/

void LCD_Display(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, const uint8_t *pix_data)
{
	if(x0 > x1 || y0 > y1)
		return;
	LCD_Set_Window(x0, y0, x1, y1);
	LCD_Push_Pixels((const uint16_t *)pix_data, (uint32_t)(x1 - x0 + 1) * (y1 - y0 + 1), 1);
}

void LCD_Display_Color(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t Color)
{
	if(x0 > x1 || y0 > y1)
		return;
	LCD_Set_Window(x0, y0, x1, y1);
	LCD_Fill_Color = Color;
	LCD_Push_Pixels(&LCD_Fill_Color, (uint32_t)(x1 - x0 + 1) * (y1 - y0 + 1), 0);
}

void LCD_Display_DrawPoint(uint16_t x, uint16_t y, uint16_t color)
{
	uint8_t buf[2];
	buf[0] = color >> 8;
	buf[1] = (uint8_t)color;
	LCD_Set_Window(x, y, x, y);
	LCD_Write_Data(buf, 2);
}

/* 同一行连续n个点(n≥1), 一次窗口设置+一次CS内画完 */
void LCD_Draw_Run(uint16_t x, uint16_t y, const uint16_t *colors, uint8_t n)
{
	LCD_Runs_Begin();
	LCD_Runs_Draw(x, y, colors, n);
	LCD_Runs_End();
}

/******************************************************************************
批量散点/短run绘制: Begin后CS保持低电平, 每个run只发 CASET(+换行时RASET)+RAMWR,
靠DC脚区分命令数据, 避免每个点反复拉CS和重设整套窗口; End统一收尾
******************************************************************************/
static uint16_t LCD_Runs_Y;				/* 批量模式当前行缓存, 同行跳过RASET */

/* CS保持低电平期间发一条命令(翻DC前必须等上一段像素DMA完全排空) */
static void LCD_Raw_Cmd(uint8_t cmd)
{
	SPI0_Wait_Idle();					/* 等DMA状态机+移位全部完成 */
	TFT_LCD_DC(0);
	SPI0_Write(cmd);
	SPI0_Wait_Idle();
	TFT_LCD_DC(1);
}

void LCD_Runs_Begin(void)
{
	LCD_Sync();
	LCD_Runs_Y = 0xFFFF;
	TFT_LCD_CS(0);
}

/* 批内定位一个同行run窗口(x..x+len-1, y)并进入写显存状态, 同行自动省略RASET */
void LCD_Runs_Window(uint16_t x, uint16_t y, uint16_t len)
{
	uint16_t xe;
	x += X_OFFSET;
	y += Y_OFFSET;
	xe = x + len - 1;
	LCD_Raw_Cmd(0x2A);
	SPI0_Write(x >> 8);
	SPI0_Write((uint8_t)x);
	SPI0_Write(xe >> 8);
	SPI0_Write((uint8_t)xe);
	if(y != LCD_Runs_Y)					/* 只有换行才重发行窗口 */
	{
		LCD_Runs_Y = y;
		LCD_Raw_Cmd(0x2B);
		SPI0_Write(y >> 8);
		SPI0_Write((uint8_t)y);
		SPI0_Write(y >> 8);
		SPI0_Write((uint8_t)y);
	}
	LCD_Raw_Cmd(0x2C);
}

/* 批内向当前窗口连续推像素(可分多次调用, 显存指针自动递增) */
void LCD_Runs_Push(const uint16_t *colors, uint16_t n)
{
	do
	{
		SPI0_Write(*colors >> 8);
		SPI0_Write((uint8_t)*colors);
		colors++;
	}while(--n);
}

/******************************************************************************
批内异步推像素: colors必须是字节序已预翻转(高色字节在前)的RGB565缓冲,
启动8位DMA后立即返回, CPU可去准备下一段; 缓冲在传输完成前不可复用,
下一次Runs_Window/Runs_End入口的Wait_Idle会自动等待排空
******************************************************************************/
void LCD_Runs_Push_Async(const uint16_t *swapped_colors, uint16_t n)
{
	while(0 == SPI0_DMA_Send8(swapped_colors, (uint32_t)n << 1, 1));
}

void LCD_Runs_Draw(uint16_t x, uint16_t y, const uint16_t *colors, uint8_t n)
{
	LCD_Runs_Window(x, y, n);
	LCD_Runs_Push(colors, n);
}

void LCD_Runs_End(void)
{
	SPI0_Wait_Idle();
	TFT_LCD_CS(1);
}

void LCD_Clear(uint16_t Color)
{
	LCD_Display_Color(0, 0, 239, 239, Color);
}

void Rounded_Rectangle(uint16_t X0, uint16_t Y0, uint16_t X1, uint16_t Y1, uint16_t R, uint16_t Colour)
{
	int X, Y, D, X_Start, Y_Start, X_End, Y_End, i;
	if(X0 < X1) { X_Start = X0; X_End = X1; } else { X_Start = X1; X_End = X0; }
	if(Y0 < Y1) { Y_Start = Y0; Y_End = Y1; } else { Y_Start = Y1; Y_End = Y0; }
	X = 0;
	Y = R;
	D = 3 - 2 * R;
	while(X <= Y)
	{
		LCD_Display_Color(X_Start + R - X, Y_Start + R - Y, X_End - R + X, Y_Start + R - Y, Colour);
		LCD_Display_Color(X_Start + R - Y, Y_Start + R - X, X_End - R + Y, Y_Start + R - X, Colour);
		LCD_Display_Color(X_Start + R - X, Y_End - R + Y, X_End - R + X, Y_End - R + Y, Colour);
		LCD_Display_Color(X_Start + R - Y, Y_End - R + X, X_End - R + Y, Y_End - R + X, Colour);
		if(D < 0)
			D += 4 * X + 6;
		else
		{
			D += 4 * (X - Y) + 10;
			Y--;
		}
		X++;
	}
	for(i = Y_Start + R + 1; i <= Y_End - R - 1; i++)
		LCD_Display_Color(X_Start, i, X_End, i, Colour);
}

/*********************************************** 字符显示 ***********************************************/

static const uint32_t Pow10[] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000};

void LCD_ShowChar(uint16_t x, uint16_t y, uint8_t num, uint16_t fc, uint16_t bc, uint8_t sizey)
{
	const uint8_t *font;
	uint8_t sizex = sizey / 2;
	uint16_t bytes = (sizex / 8 + ((sizex % 8) ? 1 : 0)) * sizey;	/* 字模字节数 */
	uint16_t i, loc = 0;
	uint8_t t, m = 0;

	num -= ' ';
	switch(sizey)
	{
		case 12: font = ascii_1206[num]; break;
		case 16: font = ascii_1608[num]; break;
		case 24: font = ascii_2412[num]; break;
		case 32: font = ascii_3216[num]; break;
		default: return;
	}
	for(i = 0; i < bytes; i++)
	{
		uint8_t bits = font[i];
		for(t = 0; t < 8; t++)
		{
			Display_Buff[loc++] = (bits & (0x01U << t)) ? fc : bc;
			if(++m == sizex)	/* 一行像素结束, 跳过字节内填充位 */
			{
				m = 0;
				break;
			}
		}
	}
	LCD_Display(x, y, x + sizex - 1, y + sizey - 1, (const uint8_t *)Display_Buff);
}

void LCD_ShowIntNum(uint16_t x, uint16_t y, uint32_t num, uint8_t len, uint16_t fc, uint16_t bc, uint8_t sizey)
{
	uint8_t t, temp;
	uint8_t enshow = 0;
	uint8_t sizex = sizey / 2;
	for(t = 0; t < len; t++)
	{
		temp = (num / Pow10[len - t - 1]) % 10;
		if(enshow == 0 && t < (len - 1))
		{
			if(temp == 0)
			{
				LCD_ShowChar(x + t * sizex, y, '0', fc, bc, sizey);
				continue;
			}
			enshow = 1;
		}
		LCD_ShowChar(x + t * sizex, y, temp + '0', fc, bc, sizey);
	}
}

void LCD_ShowString(uint16_t x, uint16_t y, const char *p, uint16_t fc, uint16_t bc, uint8_t sizey)
{
	while(*p != '\0')
	{
		LCD_ShowChar(x, y, *p, fc, bc, sizey);
		x += sizey / 2;
		p++;
	}
}

static const float Digit_Magnify[] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000};
static const long long Display_Max_Value[] = {0, 9, 99, 999, 9999, 99999, 999999, 9999999, 999999};

/******************************************************************************
x,y       = 显示的起始地址
num       = 显示的变量
len       = 显示长度
decimals  = 小数位数
fc        = 字的颜色
bc        = 背景的颜色
sizey     = 字号
Mode      = 显示模式(2=强制显示正负号和小数点)
SUM_width = 显示的总宽度(用于自动居中)
******************************************************************************/
void LCD_Show_Float(uint16_t x, uint16_t y, float num, uint8_t len, uint8_t decimals, uint16_t fc, uint16_t bc, uint8_t sizey, uint8_t Mode, uint16_t SUM_width)
{
	long long Integer_Value;										/* 整数值 */
	uint8_t Site_Value;												/* 刷新位置的值 */
	uint8_t Offset;													/* 居中偏置 */
	uint8_t Display_Length = len;									/* 显示长度 */
	uint8_t Site = 0;												/* 刷新位置 */
	uint8_t Font_width = sizey / 2;									/* 字体宽度 */

	if((num < 0) || (Mode == 2))									/* 负数或强制符号, 长度+1 */
		Display_Length++;
	if((decimals) || (Mode == 2))									/* 有小数点, 长度+1 */
		Display_Length++;
	Offset = (SUM_width - (Display_Length * Font_width)) / 2;		/* 居中起始偏置 */
	LCD_Display_Color(x, y, x + Offset, y + sizey, bc);				/* 擦除头部 */
	LCD_Display_Color((x + SUM_width) - Offset, y, x + SUM_width, y + sizey, bc);	/* 擦除尾部 */
	x += Offset;
	if(num < 0)
	{
		LCD_ShowChar(x, y, '-', fc, bc, sizey);
		x += Font_width;
		Display_Length--;
		Integer_Value = -num * Digit_Magnify[decimals];
	}
	else
	{
		if(Mode == 2)
		{
			LCD_ShowChar(x, y, '+', fc, bc, sizey);
			x += Font_width;
			Display_Length--;
		}
		Integer_Value = round(num * Digit_Magnify[decimals] * 10) / 10;
	}
	if((decimals) || (Mode == 2))
		Display_Length--;
	if(Integer_Value > Display_Max_Value[Display_Length])			/* 超出位数上限则饱和 */
		Integer_Value = Display_Max_Value[Display_Length];
	for(; Site < Display_Length; Site++)
	{
		Site_Value = (Integer_Value / Pow10[Display_Length - Site - 1]) % 10;
		if(Site == (Display_Length - decimals))						/* 小数点位置 */
		{
			LCD_ShowChar(x + (Site * Font_width), y, '.', fc, bc, sizey);
			Site++;
			Display_Length++;										/* 循环长度未包括小数点 */
		}
		LCD_ShowChar(x + (Site * Font_width), y, Site_Value + '0', fc, bc, sizey);
	}
	if((!decimals) && (Mode == 2))
		LCD_ShowChar(x + (Site * Font_width), y, '.', fc, bc, sizey);
}
