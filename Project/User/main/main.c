#include <gd32e23x.h>
#include "RCU.h"
#include "systick.h"
#include "Hardware_SPI.h"
#include "TFT_LCD.h"
#include "Backlight.h"
#include "NorFlash_25Q.h"
#include "gif_player.h"
#include "HW_I2C_Slave.h"
#include "string_table.h"

typedef enum {
	STATE_RUNNING = 0,
	STATE_PAUSED  = 1,
	STATE_FLASHING= 2,
	STATE_NOTIFY_REQUESTED = 3,
} PState;

static PState state = STATE_RUNNING;
static uint8_t screen_dirty;
static volatile uint8_t notify_pending;		/* 待刷通知的string_table索引, 0xFF=无 */

// 在下一帧预约一个屏显通知
void request_notify(uint8_t idx) {
	screen_dirty=1;
	notify_pending = idx;
	state = STATE_NOTIFY_REQUESTED;
}

uint8_t cb_bl(uint8_t arg, uint8_t is_write) {
	if(is_write) Backlight_Set(arg);
	return Backlight_Get();
}

uint8_t cb_ps(uint8_t arg, uint8_t is_write) {
	if(is_write) state = (PState)(arg);
	return (uint8_t)state;
}

uint8_t cb_gif(uint8_t arg, uint8_t is_write) {
	if(is_write) {
		switch(arg) {
			case GIF_CMD_SINGLE: GIF_Pack_SetMode(GIF_MODE_SINGLE); request_notify(STR_SINGLE); break;
			case GIF_CMD_PACK:   GIF_Pack_SetMode(GIF_MODE_PACK);   request_notify(STR_PACK);   break;
			case GIF_CMD_NEXT:   GIF_Pack_Next();                   request_notify(STR_NEXT);   break;
			case GIF_CMD_PREV:   GIF_Pack_Prev();                   request_notify(STR_PREV);   break;
		}
	}
	return GIF_Pack_GetMode();
}

void show_title(uint8_t idx){
	screen_dirty=1;
	LCD_ShowString(0, 40, STRING_TABLE[STR_BORDER], GRAY, BLACK, 16);
	LCD_ShowString(0, 100, STRING_TABLE[idx], RED, BLACK, 32);
	LCD_ShowString(0, 180, STRING_TABLE[STR_BORDER], GRAY, BLACK, 16);
}
void flashmode_enter(){
	NorFlash_25Q_ReleaseBus();
	show_title(STR_DOWNLOAD);
}

int main(void)
{
	RCU_Init();
	systick_config();

	Hardware_SPI0_Init();
	Hardware_SPI1_Init();
	NorFlash_25Q_Init();
	TFT_LCD_Init();
	Backlight_Init();
	// 7bit i2c从机地址0x11，虚拟出16个寄存器供上位机和我们交互
	HW_I2C0_Slave_Init();

	I2C_Cmd_Register(0xA, cb_bl); // i2c读写寄存器0xA可以控制背光强度0-ff
	I2C_Cmd_Register(0x1, cb_gif); // 播放模式切换命令，单张/图包循环，上一张下一张
	I2C_Cmd_Register(0xF, cb_ps);  // 全局状态切换，可以暂停cpu、进入下载模式和恢复播放
	LCD_Display_Color(0,0,240,240,RED);

	GIF_Pack_Begin(0, 3);
	while(1)
	{
		
		switch(state)
		{
			case STATE_RUNNING:
				if(screen_dirty) { GIF_Pack_Done(); screen_dirty = 0; }
				GIF_Pack_Tick();
			break;
			case STATE_PAUSED:
				__WFI();
			break;
			case STATE_FLASHING:
				// 解除本机对spi flash的占用，把cs mosi miso sclk配置成浮空，拉起HOLD和WP#，外部编程器可随意读写flash下载图包
				flashmode_enter();
				__WFI();
				NorFlash_25Q_Init();
				Hardware_SPI1_Init();
				GIF_Pack_Begin(0, 3);
				state=STATE_RUNNING;
		break;
			case STATE_NOTIFY_REQUESTED:
				if(0xFF == notify_pending) goto NOTIFY_DONE;
				LCD_ShowString(80, 222, STRING_TABLE[notify_pending], WHITE, BLACK, 16);
				notify_pending = 0xFF;
NOTIFY_DONE:
				state=STATE_RUNNING;
				delay_ms(300);
		break;
		}
	}
}
