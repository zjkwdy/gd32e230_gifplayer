/******************************************************************************
gif2bin - GIF转NorFlash动图bin (配套GD32E230 gif_player)
用法:   gif2bin input.gif output.bin
编译:   gcc -O2 -o gif2bin.exe gif2bin.c gifdec-master/gifdec.c -Igifdec-master

输出格式(小端):
偏移0   : 头部16字节 {u32 magic="GDIF", u16 宽240, u16 高240, u16 总帧数, u16 帧间隔ms, u32 保留}
偏移16  : u16 调色板[256] RGB565 (固定512字节, 未用项填0)
偏移528 : 首帧 240*240字节调色板下标
之后    : 每帧差分 {u32 diff[1800]位图(7200字节, bit=1该像素有变化, 像素p对应diff[p/32]的bit(p%32))
                    + u8 diff_colors[变化像素数] (按像素顺序的调色板下标)}
******************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include "gifdec.h"

#define OUT_W		240
#define OUT_H		240
#define PIX			(OUT_W * OUT_H)
#define MAGIC		0x46494447U		/* "GDIF" */
#define BRIDGE_GAP	4				/* 行内脏run间隔≤该值时桥接合并(0=关闭) */

static uint8_t idx_cur[PIX];
static uint8_t idx_prev[PIX];
static uint8_t dirty[PIX];
static uint32_t bits[PIX / 32];
static uint8_t dcolors[PIX];
static uint16_t pal565[256];
static uint8_t pal888[256][3];
static int pal_n = 0;
static int32_t *cmap;				/* 24bit真彩->调色板下标查找表, O(1) */
static int pal_overflow = 0;

/* RGB888映射到调色板下标, 满256后取最近色 */
static uint8_t map_color(uint8_t r, uint8_t g, uint8_t b)
{
	uint32_t key = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
	int32_t v = cmap[key];
	int best, i;
	long best_d, d, dr, dg, db;
	if(v >= 0)
		return (uint8_t)v;
	if(pal_n < 256)
	{
		pal888[pal_n][0] = r;
		pal888[pal_n][1] = g;
		pal888[pal_n][2] = b;
		pal565[pal_n] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
		cmap[key] = pal_n;
		return (uint8_t)pal_n++;
	}
	pal_overflow = 1;
	best = 0;
	best_d = 0x7FFFFFFF;
	for(i = 0; i < 256; i++)
	{
		dr = (long)r - pal888[i][0];
		dg = (long)g - pal888[i][1];
		db = (long)b - pal888[i][2];
		d = dr * dr + dg * dg + db * db;
		if(d < best_d)
		{
			best_d = d;
			best = i;
		}
	}
	cmap[key] = best;
	return (uint8_t)best;
}

static void put_u16(FILE *f, uint16_t v)
{
	fputc(v & 0xFF, f);
	fputc(v >> 8, f);
}

static void put_u32(FILE *f, uint32_t v)
{
	fputc(v & 0xFF, f);
	fputc((v >> 8) & 0xFF, f);
	fputc((v >> 16) & 0xFF, f);
	fputc(v >> 24, f);
}

int main(int argc, char *argv[])
{
	gd_GIF *gif;
	FILE *f;
	uint8_t *rgb;
	uint16_t frames = 0, delay_ms = 33;
	uint32_t total_diff = 0, max_frame = 0, total_bridge = 0;
	long size;
	int gw, gh, x, y, p, n;

	if(argc != 3)
	{
		fprintf(stderr, "usage: %s input.gif output.bin\n", argv[0]);
		return 1;
	}
#ifdef _WIN32
	_set_fmode(_O_BINARY);			/* gifdec用POSIX open(), Windows下必须默认二进制模式 */
#endif
	gif = gd_open_gif(argv[1]);
	if(!gif)
	{
		fprintf(stderr, "error: cannot open %s\n", argv[1]);
		return 1;
	}
	gw = gif->width;
	gh = gif->height;
	if(gw != OUT_W || gh != OUT_H)
		printf("notice: %dx%d -> %dx%d nearest scale\n", gw, gh, OUT_W, OUT_H);

	rgb = malloc((size_t)gw * gh * 3);
	cmap = malloc((size_t)(1 << 24) * sizeof(int32_t));
	if(!rgb || !cmap)
	{
		fprintf(stderr, "error: out of memory\n");
		return 1;
	}
	memset(cmap, 0xFF, (size_t)(1 << 24) * sizeof(int32_t));	/* 全-1 */

	f = fopen(argv[2], "wb");
	if(!f)
	{
		fprintf(stderr, "error: cannot create %s\n", argv[2]);
		return 1;
	}
	fseek(f, 16 + 512, SEEK_SET);		/* 头部和调色板最后补写 */

	while(gd_get_frame(gif) == 1)
	{
		gd_render_frame(gif, rgb);
		/* 最近邻缩放+调色板量化 */
		for(y = 0; y < OUT_H; y++)
		{
			const uint8_t *row = rgb + (size_t)(y * gh / OUT_H) * gw * 3;
			for(x = 0; x < OUT_W; x++)
			{
				const uint8_t *c = row + (size_t)(x * gw / OUT_W) * 3;
				idx_cur[y * OUT_W + x] = map_color(c[0], c[1], c[2]);
			}
		}
		if(frames == 0)
		{
			delay_ms = gif->gce.delay ? (uint16_t)(gif->gce.delay * 10) : 33;
			fwrite(idx_cur, 1, PIX, f);			/* 首帧直存下标 */
		}
		else
		{
			int y2, last;
			memset(bits, 0, sizeof(bits));
			n = 0;
			for(p = 0; p < PIX; p++)
				dirty[p] = (idx_cur[p] != idx_prev[p]);
			/* 行内桥接: 两段脏run间隔≤BRIDGE_GAP个未变像素时把间隙也标脏,
			   桥接像素发送其当前颜色(显示无差别), 换取解码端长run合并, 大幅减少寻址命令 */
			for(y2 = 0; y2 < OUT_H; y2++)
			{
				uint8_t *row2 = dirty + y2 * OUT_W;
				last = -1;
				for(x = 0; x < OUT_W; x++)
				{
					if(row2[x])
					{
						if(last >= 0 && (x - last) > 1 && (x - last - 1) <= BRIDGE_GAP)
						{
							memset(row2 + last + 1, 1, (size_t)(x - last - 1));
							total_bridge += x - last - 1;
						}
						last = x;
					}
				}
			}
			for(p = 0; p < PIX; p++)
			{
				if(dirty[p])
				{
					bits[p >> 5] |= 1U << (p & 31);
					dcolors[n++] = idx_cur[p];
				}
			}
			fwrite(bits, 1, sizeof(bits), f);
			fwrite(dcolors, 1, n, f);
			total_diff += n;
			if((uint32_t)n > max_frame)
				max_frame = n;
		}
		memcpy(idx_prev, idx_cur, PIX);
		frames++;
	}
	size = ftell(f);

	/* 回填头部和调色板 */
	fseek(f, 0, SEEK_SET);
	put_u32(f, MAGIC);
	put_u16(f, OUT_W);
	put_u16(f, OUT_H);
	put_u16(f, frames);
	put_u16(f, delay_ms);
	put_u32(f, 0);
	fwrite(pal565, 2, 256, f);
	fclose(f);
	gd_close_gif(gif);
	free(rgb);
	free(cmap);

	if(frames == 0)
	{
		fprintf(stderr, "error: no frames decoded\n");
		return 1;
	}
	printf("frames     : %u @ %ums (%.1f fps)\n", frames, delay_ms, 1000.0 / delay_ms);
	printf("palette    : %d colors%s\n", pal_n, pal_overflow ? " (>256, nearest matched!)" : "");
	if(frames > 1)
		printf("diff pixels: avg %.1f%%, worst frame %.1f%%, bridged +%lu px\n",
			   100.0 * total_diff / ((frames - 1) * (double)PIX), 100.0 * max_frame / PIX,
			   (unsigned long)total_bridge);
	printf("output     : %ld bytes (%.1f KB), 16MB flash fits %.0f s\n",
		   size, size / 1024.0, size > 16 + 512 ? (16.0 * 1024 * 1024 - 528) /
		   ((double)(size - 528) / frames) * delay_ms / 1000.0 : 0);
	return 0;
}
