#ifndef __BACKLIGHT_H
#define __BACKLIGHT_H

#include <gd32e23x.h>

void Backlight_Init(void);				/* PA11 AF2 = TIMER0_CH3, 1kHz PWM */
void Backlight_Set(uint8_t duty);		/* 0(灭)-255(最亮) */
uint8_t Backlight_Get(void);

#endif
