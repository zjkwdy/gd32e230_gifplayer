#include "Backlight.h"

/* 1kHz PWM, 8位精度 (72MHz/281/256 ≈ 1kHz) */
#define BL_PSC			0
#define BL_PERIOD		255U

static uint8_t g_duty;					/* 0-255 */

void Backlight_Init(void)
{
	timer_oc_parameter_struct oc;
	timer_parameter_struct tim;

	rcu_periph_clock_enable(RCU_GPIOA);
	rcu_periph_clock_enable(RCU_TIMER0);

	/* PA11 = AF2 = TIMER0_CH3 */
	gpio_af_set(GPIOA, GPIO_AF_2, GPIO_PIN_11);
	gpio_mode_set(GPIOA, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO_PIN_11);
	gpio_output_options_set(GPIOA, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_11);

	timer_deinit(TIMER0);
	timer_struct_para_init(&tim);
	tim.prescaler         = BL_PSC;
	tim.period            = BL_PERIOD;
	tim.clockdivision     = TIMER_CKDIV_DIV1;
	tim.counterdirection  = TIMER_COUNTER_UP;
	timer_init(TIMER0, &tim);

	timer_channel_output_struct_para_init(&oc);
	oc.outputstate  = TIMER_CCX_ENABLE;
	oc.ocpolarity   = TIMER_OC_POLARITY_HIGH;
	oc.ocidlestate  = TIMER_OC_IDLE_STATE_LOW;
	timer_channel_output_config(TIMER0, TIMER_CH_3, &oc);
	timer_channel_output_mode_config(TIMER0, TIMER_CH_3, TIMER_OC_MODE_PWM0);
	timer_channel_output_shadow_config(TIMER0, TIMER_CH_3, TIMER_OC_SHADOW_DISABLE);

	g_duty = 255;
	timer_channel_output_pulse_value_config(TIMER0, TIMER_CH_3, g_duty);

	timer_primary_output_config(TIMER0, ENABLE);
	timer_enable(TIMER0);
}

void Backlight_Set(uint8_t duty)
{
	g_duty = duty;
	timer_channel_output_pulse_value_config(TIMER0, TIMER_CH_3, duty);
}

uint8_t Backlight_Get(void)
{
	return g_duty;
}
