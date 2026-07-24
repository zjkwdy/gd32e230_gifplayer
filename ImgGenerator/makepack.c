/******************************************************************************
makepack - 把多个gif2bin生成的动图bin合并成一个动图包, 烧录进NorFlash
用法:   makepack output.pack a.bin b.bin c.bin ...
编译:   gcc -O2 -o makepack.exe makepack.c

包格式(小端):
偏移0 : u32 magic="GPAK"
偏移4 : u16 动图数量
偏移6 : u16 保留(0)
偏移8 : {u32 offset; u32 size;}[数量]   offset相对包起始(烧在Flash 0处即绝对地址)
数据  : 每个动图为完整GDIF bin, 按4KB对齐存放(可单独按扇区擦除更新),
        空隙填0xFF(Flash擦除态, 编程更快)
******************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define PACK_MAGIC		0x4B415047U		/* "GPAK" */
#define GDIF_MAGIC		0x46494447U		/* "GDIF" */
#define PACK_ALIGN		4096U			/* 扇区对齐 */
#define MAX_ENTRY		511				/* 8+511*8=4096, 表不超过首扇区 */

static uint8_t buf[65536];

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

static void pad_ff(FILE *f, uint32_t n)
{
	memset(buf, 0xFF, sizeof(buf));
	while(n)
	{
		uint32_t k = n > sizeof(buf) ? (uint32_t)sizeof(buf) : n;
		fwrite(buf, 1, k, f);
		n -= k;
	}
}

int main(int argc, char *argv[])
{
	FILE *out, *in;
	uint32_t tab[MAX_ENTRY][2];
	uint32_t cur, hdr_size, total_sec100 = 0;
	int count = argc - 2, i;

	if(count < 1)
	{
		fprintf(stderr, "usage: %s output.pack a.bin b.bin ...\n", argv[0]);
		return 1;
	}
	if(count > MAX_ENTRY)
	{
		fprintf(stderr, "error: too many files (max %d)\n", MAX_ENTRY);
		return 1;
	}
	out = fopen(argv[1], "wb");
	if(!out)
	{
		fprintf(stderr, "error: cannot create %s\n", argv[1]);
		return 1;
	}
	hdr_size = 8 + (uint32_t)count * 8;
	cur = (hdr_size + PACK_ALIGN - 1) & ~(PACK_ALIGN - 1);

	/* 头部占位: magic+count+空表, 补0xFF到首个对齐位置 */
	put_u32(out, PACK_MAGIC);
	put_u16(out, (uint16_t)count);
	put_u16(out, 0);
	pad_ff(out, cur - 8);

	printf("idx  offset      size        frames  time\n");
	for(i = 0; i < count; i++)
	{
		uint32_t size = 0, frames, delay;
		size_t k;
		uint8_t head[16];

		in = fopen(argv[i + 2], "rb");
		if(!in)
		{
			fprintf(stderr, "error: cannot open %s\n", argv[i + 2]);
			return 1;
		}
		if(fread(head, 1, 16, in) != 16 ||
		   (uint32_t)(head[0] | (head[1] << 8) | (head[2] << 16) | ((uint32_t)head[3] << 24)) != GDIF_MAGIC)
		{
			fprintf(stderr, "error: %s is not a gif2bin file\n", argv[i + 2]);
			return 1;
		}
		frames = head[8] | (head[9] << 8);
		delay = head[10] | (head[11] << 8);

		fseek(in, 0, SEEK_SET);
		while((k = fread(buf, 1, sizeof(buf), in)) > 0)
		{
			fwrite(buf, 1, k, out);
			size += (uint32_t)k;
		}
		fclose(in);

		tab[i][0] = cur;
		tab[i][1] = size;
		total_sec100 += frames * delay / 10;
		printf("%-4d 0x%08X  %-10u  %-6u  %.1fs  %s\n",
			   i, cur, size, frames, frames * delay / 1000.0, argv[i + 2]);

		cur += size;
		if(cur & (PACK_ALIGN - 1))						/* 补0xFF到下一个对齐位置 */
		{
			uint32_t pad = PACK_ALIGN - (cur & (PACK_ALIGN - 1));
			pad_ff(out, pad);
			cur += pad;
		}
	}

	/* 回填条目表 */
	fseek(out, 8, SEEK_SET);
	for(i = 0; i < count; i++)
	{
		put_u32(out, tab[i][0]);
		put_u32(out, tab[i][1]);
	}
	fclose(out);

	printf("pack       : %d gifs, %u bytes (%.2f MB), 16MB used %.1f%%, total %.1fs\n",
		   count, cur, cur / 1048576.0, 100.0 * cur / (16.0 * 1024 * 1024), total_sec100 / 100.0);
	return 0;
}
