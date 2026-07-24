#include "TFT_LCD.h"
#include "NorFlash_25Q.h"
#include "gif_player.h"

#define GIF_MAGIC			0x46494447U				/* "GDIF" */
#define GPAK_MAGIC			0x4B415047U				/* "GPAK" 动图包 */
#define GIF_W				240
#define GIF_H				240
#define GIF_ROWS			10						/* 每批处理行数 */
#define GIF_BATCHES			(GIF_H / GIF_ROWS)		/* 24批 */
#define GIF_IDX_CHUNK		(GIF_W * GIF_ROWS)		/* 每批下标字节数 2400 */
#define GIF_BITS_WORDS		(GIF_IDX_CHUNK / 32)	/* 每批位图字数 75 */
#define GIF_BITS_BYTES		(GIF_BITS_WORDS * 4)	/* 每批位图字节数 300 */
#define GIF_BITS_TOTAL		(GIF_W * GIF_H / 8)		/* 整帧位图字节数 7200 */
#define GIF_COLOR_HALF		1620					/* 颜色乒乓半区大小 1620，之所以取这个数是因为这样能把union的内存利用满 */
#define GIF_COLOR_FULL		(GIF_COLOR_HALF * 2)	/* 颜色乒乓全区大小 3240，最坏情况下也用不满的 */
#define GIF_DATA_OFFSET		(16 + 512)				/* 首帧数据起始偏移 */

/******************************************************************************
全局工作区(RAM只有8KB, 两种用途复用同一块4.8KB):
首帧: pixels[2400] 10行RGB565, 前2400字节先装下标再原地向后扩展成像素
差分: bits[2][75] 位图双缓冲(绘制本块时后台异步预取下一块) + colors[2400] 颜色下标
******************************************************************************/
static union
{
	uint16_t pixels[GIF_IDX_CHUNK];							/* 首帧用的10行缓冲区 4800字节 */
	struct
	{
		uint32_t bits[2][GIF_BITS_WORDS];					/* 600字节 位图双缓冲 */
		uint8_t colors[GIF_COLOR_FULL];						/* 3240字节 颜色区(两个1620字节半区乒乓)，批次变化不大于67.5%就能用异步加速*/
		uint16_t stage[2][GIF_W];							/* 960字节 转色乒乓面(DMA推屏用) */
	} d;
} GB;

static uint8_t GIF_Stage;			/* 当前转色乒乓面 */

static uint16_t GIF_Palette[256];
static uint16_t GIF_Frames;			/* 总帧数 */
static uint16_t GIF_Delay;			/* 帧间隔ms，没用上，因为渲染一帧基本就吃完了用不上手动等待 */
static uint16_t GIF_Frame_Idx;		/* 当前帧号 */
static uint32_t GIF_Base;			/* 动图在Flash中的基地址 */
static uint32_t GIF_Cursor;			/* 当前帧数据的Flash地址 */

uint8_t GIF_Open(uint32_t flash_addr)
{
	struct
	{
		uint32_t magic;
		uint16_t width, height, frames, delay;
		uint32_t reserved;
	} h;
	NorFlash_25Q_Read_Buffer(flash_addr, (uint8_t *)&h, sizeof(h));
	if((GIF_MAGIC != h.magic) || (GIF_W != h.width) || (GIF_H != h.height) || (0 == h.frames))
		return 1;
	NorFlash_25Q_Read_Buffer(flash_addr + 16, (uint8_t *)GIF_Palette, sizeof(GIF_Palette));
	GIF_Frames = h.frames;
	GIF_Delay = h.delay;
	GIF_Base = flash_addr;
	GIF_Cursor = flash_addr + GIF_DATA_OFFSET;
	GIF_Frame_Idx = 0;
	return 0;
}

/* 首帧: 每批读10行下标, 原地向后扩展为RGB565后整批DMA推屏 */
static void GIF_Play_First(void)
{
	uint8_t *idx = (uint8_t *)GB.pixels;
	uint16_t b;
	int16_t i;
	for(b = 0; b < GIF_BATCHES; b++)
	{
		NorFlash_25Q_Read_Buffer(GIF_Cursor, idx, GIF_IDX_CHUNK);
		GIF_Cursor += GIF_IDX_CHUNK;
		for(i = GIF_IDX_CHUNK - 1; i >= 0; i--)			/* 倒序扩展, 写不会追上未读的下标 */
			GB.pixels[i] = GIF_Palette[idx[i]];
		LCD_Display(0, b * GIF_ROWS, GIF_W - 1, b * GIF_ROWS + GIF_ROWS - 1, (const uint8_t *)GB.pixels);
	}
}

/* 统计一批位图的置位数=本批变化像素数 */
static uint32_t GIF_Chunk_Popcount(const uint32_t *w)
{
	uint32_t n = 0;
	uint32_t i;
	for(i = 0; i < GIF_BITS_WORDS; i++)
		n += (uint32_t)__builtin_popcount(w[i]);
	return n;
}

/******************************************************************************
把一段连续脏run(块内像素号p起, 长len)按行拆分绘制:
≥4像素的段: 查表转色(顺带预翻字节序)写入乒乓面 → 8位DMA异步推送立即返回,
下一段的转色与本段DMA传输并行, Runs_Window入口自动等待排空;
<4像素的短段: 直接阻塞推完, 省掉DMA装载和完成中断开销
******************************************************************************/
static const uint8_t *GIF_Flush_Run(uint32_t p, uint32_t len, uint16_t y0, const uint8_t *cp)
{
	while(len)
	{
		uint32_t x = p % GIF_W;
		uint32_t y = y0 + p / GIF_W;
		uint32_t seg = GIF_W - x;						/* 行内剩余 */
		uint32_t i;
		if(seg > len)
			seg = len;
		if(seg >= 4)
		{
			uint16_t *st = GB.d.stage[GIF_Stage];
			for(i = 0; i < seg; i++)					/* 转色与上一段DMA并行 */
			{
				uint16_t v = GIF_Palette[*cp++];
				st[i] = (uint16_t)((v >> 8) | (v << 8));/* 预翻字节序(REV16), 8位DMA按内存序直发 */
			}
			LCD_Runs_Window((uint16_t)x, (uint16_t)y, (uint16_t)seg);
			LCD_Runs_Push_Async(st, (uint16_t)seg);
			GIF_Stage ^= 1;								/* 换乒乓面 */
		}
		else
		{
			uint16_t c[3];
			for(i = 0; i < seg; i++)
				c[i] = GIF_Palette[*cp++];
			LCD_Runs_Window((uint16_t)x, (uint16_t)y, (uint16_t)seg);
			LCD_Runs_Push(c, (uint16_t)seg);
		}
		p += seg;
		len -= seg;
	}
	return cp;
}

/******************************************************************************
绘制10行差分位图: 每次取4bit经跳转表分发16种图案(M23无CLZ, 查表分发最快),
各case维护一个"挂起run": 图案顶到bit3的段先不画, 与后续nibble/字的低位段
自动接续合并, 遇到断点才flush真正绘制 —— 长脏段整段只发一次窗口命令
返回消费后的颜色下标指针
******************************************************************************/
static const uint8_t *GIF_Draw_Bits(const uint32_t *pw, uint16_t y0, const uint8_t *cp)
{
	static const void *const JT[16] =
	{
		&&N0, &&N1, &&N2, &&N3, &&N4, &&N5, &&N6, &&N7,
		&&N8, &&N9, &&NA, &&NB, &&NC, &&ND, &&NE, &&NF
	};
	uint32_t rp = 0, rl = 0;							/* 挂起run: 块内起始像素号/长度 */
	uint32_t b = 0;										/* 当前nibble首像素的块内像素号 */
	uint32_t wi;

/* 挂起run被断点隔断: 真正绘制 */
#define FLUSHP()		do{ if(rl){ cp = GIF_Flush_Run(rp, rl, y0, cp); rl = 0; } }while(0)
/* 图案内部封闭段: 直接绘制 */
#define DRAWSEG(off, n)	(cp = GIF_Flush_Run(b + (off), (n), y0, cp))
/* 图案顶到bit3的开放段: 挂起等接续 */
#define OPENP(off, n)	do{ rp = b + (off); rl = (n); }while(0)
/* 图案从bit0起的段: 接续挂起run或新建 */
#define EXTP(n)			do{ if(rl) rl += (n); else { rp = b; rl = (n); } }while(0)

	for(wi = 0; wi < GIF_BITS_WORDS; wi++)
	{
		uint32_t d = pw[wi];
		if(d)
		{
			uint32_t left = 8;
			do
			{
				goto *JT[d & 0xF];
N0:				FLUSHP(); goto NX;
N1:				EXTP(1); FLUSHP(); goto NX;
N2:				FLUSHP(); DRAWSEG(1, 1); goto NX;
N3:				EXTP(2); FLUSHP(); goto NX;
N4:				FLUSHP(); DRAWSEG(2, 1); goto NX;
N5:				EXTP(1); FLUSHP(); DRAWSEG(2, 1); goto NX;
N6:				FLUSHP(); DRAWSEG(1, 2); goto NX;
N7:				EXTP(3); FLUSHP(); goto NX;
N8:				FLUSHP(); OPENP(3, 1); goto NX;
N9:				EXTP(1); FLUSHP(); OPENP(3, 1); goto NX;
NA:				FLUSHP(); DRAWSEG(1, 1); OPENP(3, 1); goto NX;
NB:				EXTP(2); FLUSHP(); OPENP(3, 1); goto NX;
NC:				FLUSHP(); OPENP(2, 2); goto NX;
ND:				EXTP(1); FLUSHP(); OPENP(2, 2); goto NX;
NE:				FLUSHP(); OPENP(1, 3); goto NX;
NF:				EXTP(4); goto NX;					/* 整nibble全脏: 保持开放继续接续 */
NX:
				d >>= 4;
				b += 4;
				left--;
			}while(d);
			b += left << 2;
			if(left)									/* 高位nibble全0跳过: 挂起run被隔断 */
				FLUSHP();
		}
		else
		{
			FLUSHP();									/* 整字无差异: 隔断 */
			b += 32;
		}
	}
	FLUSHP();											/* 收尾 */
#undef FLUSHP
#undef DRAWSEG
#undef OPENP
#undef EXTP
	return cp;
}

/******************************************************************************
差分帧: 三级流水 —— 绘制本批的同时, Flash后台流入下一批的颜色;
位图常备两批(本批+下一批), 下下批位图在绘制后启动读取。
颜色区拆成两个半区乒乓: 绘制半区A时下一批颜色流入半区B;
下一批颜色>半区(变化>67.5%)时退化为绘制后同步读入整区(罕见,效率低)
******************************************************************************/
static void GIF_Play_Diff(void)
{
	uint32_t bits_cursor = GIF_Cursor + GIF_BITS_BYTES;
	uint32_t colors_cursor = GIF_Cursor + GIF_BITS_TOTAL;
	uint32_t cur_need, next_need;	// 当前批和下一批次需要更新的脏点数
	uint16_t b;
	uint8_t pb = 0;										/* 本批位图缓冲面 */
	uint8_t *ccur = GB.d.colors;						/* 本批颜色区 */
	uint8_t *cnext = GB.d.colors;
	uint8_t cur_in_base, next_in_base = 0;				// 帧颜色区大于GIF_COLOR_HALF字节时无法乒乓，整体读入的标志

	/* 起步装填: 位图0+颜色0+异步位图1 */
	NorFlash_25Q_Read_Buffer(GIF_Cursor, (uint8_t *)GB.d.bits[0], GIF_BITS_BYTES);
	cur_need = GIF_Chunk_Popcount(GB.d.bits[0]);
	if(cur_need)
	{
		NorFlash_25Q_Read_Buffer(colors_cursor, ccur, cur_need);
		colors_cursor += cur_need;
	}
	cur_in_base = (cur_need > GIF_COLOR_HALF);
	if(GIF_BATCHES > 1)
	{
		NorFlash_25Q_Read_Async(bits_cursor, (uint8_t *)GB.d.bits[1], GIF_BITS_BYTES);
		bits_cursor += GIF_BITS_BYTES;
	}

	for(b = 0; b < GIF_BATCHES; b++)
	{
		/*
			一批的时序：
				1.等下上一批开始读的‘本批的下一批’位图到位，因为我们想要预取颜色区得从位图里取popcount拿到颜色区大小，所以bitmap一定要先准备好。
				2.如果下一批位图变化像素数<=GIF_COLOR_HALF个，可以塞进乒乓半面的话，立即开始异步预取本批下一批的颜色区到空闲color面
				3.上一批的1、(2或4)步已经把这一批的位图和颜色取得，cpu开始解码推屏
				4.本批推屏完成，这一步要确保下一批的颜色区准备好
					if 第2步未能安排预读，把它读入两个颜色面，因为这一步会覆盖本批用的颜色面所以只能在推屏完之后进行
					else 等待第2部发起的异步读取完成
				5.开始异步读取下下批的位图区，给下一批的第一步做准备
		*/
		uint8_t next_color_prefetched = 0;	// 颜色区是否已经安排异步预取
		next_need = 0;
		if((b + 1) < GIF_BATCHES)
		{
			NorFlash_25Q_Read_Wait();					// 等下一批位图到位，也就是等上一批最后的“下下批位图”取完
			next_need = GIF_Chunk_Popcount(GB.d.bits[pb ^ 1]);
			if(next_need && (next_need <= GIF_COLOR_HALF) && !cur_in_base)
			{	// 下一批diff像素少于等于GIF_COLOR_HALF,可以塞进颜色乒乓半区，在这里启动异步读取，和本批次上屏流程并行
				cnext = (ccur == GB.d.colors) ? (GB.d.colors + GIF_COLOR_HALF) : GB.d.colors;
				NorFlash_25Q_Read_Async(colors_cursor, cnext, next_need);
				colors_cursor += next_need;
				next_color_prefetched = 1;
			}
		}
		if(cur_need)
		{
			LCD_Runs_Begin();
			// 解码绘制当前批，这一批的位图是在上上批启动读取，上一批开头读完，颜色是上一批启动读取并在上一批推屏的时候读完的
			GIF_Draw_Bits(GB.d.bits[pb], b * GIF_ROWS, ccur); 
			LCD_Runs_End();
		}
		if((b + 1) < GIF_BATCHES)
		{
			if(next_need && !next_color_prefetched)
			{	// 下一帧像素变化大于GIF_COLOR_HALF个，半区装不下，无法继续乒乓，同步读入整区
				NorFlash_25Q_Read_Buffer(colors_cursor, GB.d.colors, next_need);
				colors_cursor += next_need;
				cnext = GB.d.colors;
				next_in_base = 1;
			}
			else
			{
				NorFlash_25Q_Read_Wait();	// 等待下一批颜色读取完成
				next_in_base = 0;
			}
			if((b + 2) < GIF_BATCHES)					// 下下批位图预取
			{
				NorFlash_25Q_Read_Async(bits_cursor, (uint8_t *)GB.d.bits[pb], GIF_BITS_BYTES);
				bits_cursor += GIF_BITS_BYTES;
			}
			ccur = cnext;
			cur_need = next_need;
			cur_in_base = next_in_base;
		}
		pb ^= 1;
	}
	GIF_Cursor = colors_cursor;							/* 下一帧起始=本帧颜色流末尾 */
}

void GIF_Play_Frame(void)
{
	if(0 == GIF_Frame_Idx)
		GIF_Play_First();
	else
		GIF_Play_Diff();
	if(++GIF_Frame_Idx >= GIF_Frames)					/* 循环回首帧 */
	{
		GIF_Frame_Idx = 0;
		GIF_Cursor = GIF_Base + GIF_DATA_OFFSET;
	}
	// delay_ms(GIF_Delay); 渲染一帧就耗时差不多了，还delay个p。
}

void GIF_Play(uint32_t flash_addr, uint16_t loops)
{
	uint32_t frames_left;
	if(GIF_Open(flash_addr))
	{
		LCD_Clear(BLACK);
		LCD_ShowString(24, 104, "GIF DATA BAD", RED, BLACK, 32);
		return;
	}
	frames_left = (uint32_t)loops * GIF_Frames;
	while(1)
	{
		GIF_Play_Frame();
		if(loops && (0 == --frames_left))
			return;
	}
}

/*********************************************** 动图包 ***********************************************/

uint16_t GIF_Pack_Count(uint32_t pack_addr)
{
	struct
	{
		uint32_t magic;
		uint16_t count;
		uint16_t reserved;
	} h;
	NorFlash_25Q_Read_Buffer(pack_addr, (uint8_t *)&h, sizeof(h));
	return (GPAK_MAGIC == h.magic) ? h.count : 0;
}

uint8_t GIF_Pack_Entry(uint32_t pack_addr, uint16_t index, uint32_t *gif_addr)
{
	uint32_t e[2];										/* {offset, size} */
	NorFlash_25Q_Read_Buffer(pack_addr + 8 + (uint32_t)index * 8, (uint8_t *)e, sizeof(e));
	if((0 == e[1]) || (0xFFFFFFFFU == e[0]))
		return 1;
	*gif_addr = pack_addr + e[0];
	return 0;
}

void GIF_Pack_Play(uint32_t pack_addr, uint16_t loops_each)
{
	GIF_Pack_Begin(pack_addr, loops_each);
	while(1)
		GIF_Pack_Tick();	/* 阻塞兼容旧调用 */
}

/*********************************************** 非阻塞API ***********************************************/

static uint32_t g_pk_base;			/* 包基地址(Flash) */
static uint16_t g_pk_count;			/* 包内GIF总数 */
static uint16_t g_pk_idx;			/* 当前GIF序号 */
static uint16_t g_pk_loops;			/* 每个GIF循环次数(0=无限) */
static uint16_t g_pk_left;			/* 当前GIF剩余循环 */
static uint8_t  g_pk_mode;			/* GIF_MODE_SINGLE / GIF_MODE_PACK */
static uint16_t g_next_idx;			/* 下一张要打开的GIF序号, 只用这一个值就搞定了上一张下一张和模式切换：Next/Prev/SetMode修改, Done只打开该值指向的图 */

void GIF_Pack_Begin(uint32_t pack_addr, uint16_t loops_each)
{
	uint32_t addr;
	g_pk_base = pack_addr;
	g_pk_count = GIF_Pack_Count(pack_addr);
	if(0 == g_pk_count)								/* 裸GDIF兼容: 单张无限循环 */
	{
		GIF_Open(pack_addr);
		g_pk_count = 1;
		g_pk_idx = 0;
		g_pk_loops = 0;
		g_pk_left = 0;
	g_pk_mode = GIF_MODE_SINGLE;
	g_next_idx = 0;
		return;
	}
	g_pk_idx = 0;
	g_pk_loops = loops_each ? loops_each : 1;
	g_pk_left = g_pk_loops;
	g_pk_mode = GIF_MODE_PACK;							/* 默认包轮播 */
	g_next_idx = (g_pk_count > 1U) ? 1U : 0U;
	GIF_Pack_Entry(pack_addr, 0, &addr);
	GIF_Open(addr);
}

uint8_t GIF_Pack_Tick(void)
{
	GIF_Play_Frame();
	if(0 == GIF_Frame_Idx)								/* 当前GIF刚循环回第0帧 */
	{
		if(g_pk_loops)									/* 有限循环 */
		{
			if(0 == --g_pk_left)						/* 本GIF播够 */
			{
				g_pk_left = g_pk_loops;
				GIF_Pack_Done();
				if(GIF_MODE_PACK == g_pk_mode)
					return GIF_TICK_GIF_DONE;
			}
		}
	}
	return GIF_TICK_OK;
}

// 播完一张/显存写脏后调用，打开g_next_idx，包模式自增
void GIF_Pack_Done(void)
{
	uint32_t addr;
	g_pk_idx = g_next_idx;
	GIF_Pack_Entry(g_pk_base, g_pk_idx, &addr);
	GIF_Open(addr);
	if(GIF_MODE_PACK == g_pk_mode)
	{
		g_next_idx++;
		if(g_next_idx >= g_pk_count)
			g_next_idx = 0;
	}
}

void GIF_Pack_Next(void)
{
	g_next_idx = g_pk_idx + 1;
	if(g_next_idx >= g_pk_count)
		g_next_idx = 0;
}

void GIF_Pack_Prev(void)
{
	if(0 == g_pk_idx)
		g_next_idx = g_pk_count - 1;
	else
		g_next_idx = g_pk_idx - 1;
}

void GIF_Pack_SetMode(uint8_t mode)
{
	g_pk_mode = (mode <= GIF_MODE_PACK) ? mode : GIF_MODE_PACK;
	g_next_idx = g_pk_idx; // 下一帧会从当前图片头从头播放
}

uint8_t GIF_Pack_GetMode(void)
{
	return g_pk_mode;
}

uint8_t GIF_Pack_Busy(void)
{
	return NorFlash_25Q_Read_Busy();
}
