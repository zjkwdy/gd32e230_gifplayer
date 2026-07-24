/******************************************************************************
 I2C0从机, NXP标准寄存器协议, 中断驱动, 让ai照着官方的i2c模板写的

 PB8=SCL(AF2)  PB9=SDA(AF2), 400kHz

 NXP协议:
   写: START+ADDR(W)  REG_ADDR  DATA0  DATA1 ...  STOP
   读: START+ADDR(W)  REG_ADDR  RE-START+ADDR(R)  RD0 RD1 ...  NACK+STOP
   
ps. ai写完之后我给魔改了，寄存器地址不自动递增，写完之后直接发读取，读到的是最后一次设定的寄存器
******************************************************************************/
#include "HW_I2C_Slave.h"

static i2c_cmd_cb_t g_cb[I2C_CMD_TABLE_SIZE];	/* 回调表, 未注册=NULL */
static volatile uint8_t g_reg;					/* 当前寄存器地址(0-F), 自动递增 */
static uint8_t g_result;						/* 读操作时发回的缓存值 */

enum
{
	ST_IDLE          = 0U,
	ST_WAIT_REGADDR  = 1U,			/* 等第一字节(寄存器地址) */
	ST_RX_DATA       = 2U,			/* 收数据字节(写) */
	ST_TX_DATA       = 3U			/* 发数据字节(读) */
};
static volatile uint8_t g_state = ST_IDLE;

void I2C_Cmd_Register(uint8_t cmd, i2c_cmd_cb_t cb)
{
	if(cmd < I2C_CMD_TABLE_SIZE)
		g_cb[cmd] = cb;
}

void HW_I2C0_Slave_Init(void)
{
	rcu_periph_clock_enable(RCU_GPIOB);
	rcu_periph_clock_enable(RCU_I2C0);

	/* PB8=SCL PB9=SDA  AF1 */
	gpio_af_set(GPIOB, GPIO_AF_1, GPIO_PIN_8|GPIO_PIN_9);
	gpio_mode_set(GPIOB, GPIO_MODE_AF, GPIO_PUPD_PULLUP, GPIO_PIN_8);
	gpio_output_options_set(GPIOB, GPIO_OTYPE_OD, GPIO_OSPEED_50MHZ, GPIO_PIN_8);
	gpio_mode_set(GPIOB, GPIO_MODE_AF, GPIO_PUPD_PULLUP, GPIO_PIN_9);
	gpio_output_options_set(GPIOB, GPIO_OTYPE_OD, GPIO_OSPEED_50MHZ, GPIO_PIN_9);

	/* 完全照搬官例的I2C初始化序列 */
	i2c_clock_config(I2C0, 400000, I2C_DTCY_2);
	i2c_mode_addr_config(I2C0, I2C_I2CMODE_ENABLE, I2C_ADDFORMAT_7BITS, (I2C_SLAVE_ADDR<<1));
	i2c_enable(I2C0);
	i2c_ack_config(I2C0, I2C_ACK_ENABLE);

	/* 官例: 先配NVIC再开中断, 且EV/ERR/BUF三根线全开 */
	nvic_irq_enable(I2C0_EV_IRQn, 3);
	nvic_irq_enable(I2C0_ER_IRQn, 3);
	i2c_interrupt_enable(I2C0, I2C_INT_ERR);
	i2c_interrupt_enable(I2C0, I2C_INT_EV);
	i2c_interrupt_enable(I2C0, I2C_INT_BUF);
}

/******************************************************************************
 I2C0_EV_IRQHandler: 完全复制官例i2c0_event_irq_handler的状态机逻辑,
 只是把 i2c_regs[] 替换成我们的回调表
******************************************************************************/
void I2C0_EV_IRQHandler(void)
{
	/* ADDSEND: 地址匹配 */
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_ADDSEND))
	{
		i2c_interrupt_flag_clear(I2C0, I2C_INT_FLAG_ADDSEND);
		if(i2c_flag_get(I2C0, I2C_FLAG_TR))				/* TR=1: 从机发(主读) */
		{
			g_state = ST_TX_DATA;
			g_result = g_cb[g_reg] ? g_cb[g_reg](0, 0U) : 0xFFU; //主机已经发完地址开始读了
		}
		else											/* TR=0: 从机收(主写) */
		{
			g_state = ST_WAIT_REGADDR;
		}
		return;
	}

	/* RBNE: 收到一字节 */
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_RBNE))
	{
		uint8_t d = (uint8_t)i2c_data_receive(I2C0);
		if(ST_WAIT_REGADDR == g_state)					/* 第一字节=寄存器地址 */
		{
			g_reg = d & 0xFU;
			g_state = ST_RX_DATA;
		}
		else if(ST_RX_DATA == g_state)					/* 后续字节=数据(写) */
		{
			if(g_cb[g_reg])
				g_cb[g_reg](d, 1U);						/* 调写回调 */
		}
		return;
	}

	/* TBE: 可以发一字节(读事务中) */
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_TBE))
	{
		if(ST_TX_DATA == g_state)
		{
			i2c_data_transmit(I2C0, g_result);
		}
		return;
	}

	/* STPDET: STOP到了, 回IDLE */
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_STPDET))
	{
		i2c_enable(I2C0);								/* 官例方式清STOP */
		g_state = ST_IDLE;
		return;
	}
}

/******************************************************************************
 I2C0_ER_IRQHandler: 复制官例i2c0_error_irq_handler
******************************************************************************/
void I2C0_ER_IRQHandler(void)
{
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_AERR))
	{
		i2c_interrupt_flag_clear(I2C0, I2C_INT_FLAG_AERR);
		g_state = ST_IDLE;
	}
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_SMBALT))
		i2c_interrupt_flag_clear(I2C0, I2C_INT_FLAG_SMBALT);
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_SMBTO))
		i2c_interrupt_flag_clear(I2C0, I2C_INT_FLAG_SMBTO);
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_OUERR))
		i2c_interrupt_flag_clear(I2C0, I2C_INT_FLAG_OUERR);
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_LOSTARB))
		i2c_interrupt_flag_clear(I2C0, I2C_INT_FLAG_LOSTARB);
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_BERR))
		i2c_interrupt_flag_clear(I2C0, I2C_INT_FLAG_BERR);
	if(RESET != i2c_interrupt_flag_get(I2C0, I2C_INT_FLAG_PECERR))
		i2c_interrupt_flag_clear(I2C0, I2C_INT_FLAG_PECERR);
}
