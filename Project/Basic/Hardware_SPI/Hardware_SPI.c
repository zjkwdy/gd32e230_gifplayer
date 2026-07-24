#include "Hardware_SPI.h"

/* DMA通道映射(GD32E23x硬件固定): SPI0_TX=CH2  SPI1_RX=CH3  SPI1_TX=CH4 */
#define SPI0_TX_DMA_CH			DMA_CH2
#define SPI1_RX_DMA_CH			DMA_CH3
#define SPI1_TX_DMA_CH			DMA_CH4
#define SPI_DATA_ADDR(spix)		((uint32_t)((spix) + 0x0CU))
/* SPI1带FIFO, 单字节收发必须按8位访问数据寄存器 */
#define SPI1_DATA8				(*(volatile uint8_t *)(SPI1 + 0x0CU))
/* DMA单通道单次最大传输数 */
#define DMA_CHUNK_MAX			65535U

/* SPI0发送状态机 */
typedef struct
{
	volatile uint8_t busy;					/* 0=空闲 1=繁忙 */
	volatile uint8_t mem_inc;				/* 存储器地址是否递增 */
	volatile uint8_t unit;					/* 单次传输字节数(1/2) */
	volatile uint32_t addr;					/* 下一块数据地址 */
	volatile uint32_t remaining;			/* 剩余未装载的传输数 */
} SPI0_TX_State;

static SPI0_TX_State SPI0_TX;

/* DMA通道一次性静态配置, 之后每次传输只需重装地址和计数 */
static void DMA_Channel_Setup(dma_channel_enum ch, uint32_t periph_addr, uint8_t dir_m2p, uint8_t bits16)
{
	dma_parameter_struct cfg;
	dma_struct_para_init(&cfg);
	dma_deinit(ch);
	cfg.periph_addr		= periph_addr;
	cfg.memory_addr		= 0;
	cfg.direction		= dir_m2p ? DMA_MEMORY_TO_PERIPHERAL : DMA_PERIPHERAL_TO_MEMORY;
	cfg.periph_width	= bits16 ? DMA_PERIPHERAL_WIDTH_16BIT : DMA_PERIPHERAL_WIDTH_8BIT;
	cfg.memory_width	= bits16 ? DMA_MEMORY_WIDTH_16BIT : DMA_MEMORY_WIDTH_8BIT;
	cfg.priority		= DMA_PRIORITY_ULTRA_HIGH;
	cfg.number			= 0;
	cfg.periph_inc		= DMA_PERIPH_INCREASE_DISABLE;
	cfg.memory_inc		= DMA_MEMORY_INCREASE_ENABLE;
	dma_init(ch, &cfg);
	dma_circulation_disable(ch);
	dma_memory_to_memory_disable(ch);
}

/* 重装并启动DMA通道(不重复初始化其余参数) */
static void DMA_Channel_Restart(dma_channel_enum ch, uint32_t mem_addr, uint32_t count, uint8_t mem_inc)
{
	DMA_CHCTL(ch) &= ~DMA_CHXCTL_CHEN;
	dma_flag_clear(ch, DMA_FLAG_G);
	if(mem_inc)
		DMA_CHCTL(ch) |= DMA_CHXCTL_MNAGA;
	else
		DMA_CHCTL(ch) &= ~DMA_CHXCTL_MNAGA;
	DMA_CHMADDR(ch) = mem_addr;
	DMA_CHCNT(ch) = count;
	DMA_CHCTL(ch) |= DMA_CHXCTL_CHEN;
}

/*********************************************** SPI0 ***********************************************/

void Hardware_SPI0_Init(void)
{
	spi_parameter_struct spi_init_struct;
	rcu_periph_clock_enable(RCU_SPI0);
	rcu_periph_clock_enable(RCU_GPIOB);
	rcu_periph_clock_enable(RCU_DMA);
	gpio_af_set(GPIOB, GPIO_AF_0, GPIO_PIN_3|GPIO_PIN_5);
	gpio_mode_set(GPIOB, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO_PIN_3|GPIO_PIN_5);
	gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_3|GPIO_PIN_5);
	spi_i2s_deinit(SPI0);
	spi_struct_para_init(&spi_init_struct);
	spi_init_struct.trans_mode				= SPI_BIDIRECTIONAL_TRANSMIT;
	spi_init_struct.device_mode				= SPI_MASTER;
	spi_init_struct.frame_size				= SPI_FRAMESIZE_8BIT;
	spi_init_struct.clock_polarity_phase	= SPI_CK_PL_HIGH_PH_2EDGE;
	spi_init_struct.nss						= SPI_NSS_SOFT;
	spi_init_struct.prescale				= SPI_PSC_2;
	spi_init_struct.endian					= SPI_ENDIAN_MSB;
	spi_init(SPI0, &spi_init_struct);
	DMA_Channel_Setup(SPI0_TX_DMA_CH, SPI_DATA_ADDR(SPI0), 1, 1);		/* TX通道固定16位(仅像素流使用) */
	dma_interrupt_enable(SPI0_TX_DMA_CH, DMA_INT_FTF);					/* 传输完成中断驱动状态机 */
	nvic_irq_enable(DMA_Channel1_2_IRQn, 0);
	spi_dma_enable(SPI0, SPI_DMA_TRANSMIT);								/* 请求常开, 通道未使能时无副作用 */
	spi_enable(SPI0);
}

void SPI0_Wait_Idle(void)
{
	while(SPI0_TX.busy);
	while(0U == (SPI_STAT(SPI0) & SPI_STAT_TBE));
	while(SPI_STAT(SPI0) & SPI_STAT_TRANS);
}

void SPI0_Frame_16Bit(void)
{
	SPI0_Wait_Idle();
	spi_disable(SPI0);
	SPI_CTL0(SPI0) |= SPI_CTL0_FF16;
	spi_enable(SPI0);
}

void SPI0_Frame_8Bit(void)
{
	SPI0_Wait_Idle();
	spi_disable(SPI0);
	SPI_CTL0(SPI0) &= ~SPI_CTL0_FF16;
	spi_enable(SPI0);
}

/* 启动一次异步发送: 繁忙返回0, 成功受理返回1; bits16同时决定DMA宽度和计数单位,
   每块按DMA最大块装载, 剩余部分由完成中断续传 */
static uint8_t SPI0_DMA_Start(const void *buff, uint32_t count, uint8_t mem_inc, uint8_t bits16)
{
	uint32_t n, ctl;
	if(SPI0_TX.busy)
		return 0;
	if(0 == count)
		return 1;
	SPI0_TX.busy = 1;
	SPI0_TX.mem_inc = mem_inc;
	SPI0_TX.unit = bits16 ? 2 : 1;
	n = (count > DMA_CHUNK_MAX) ? DMA_CHUNK_MAX : count;
	SPI0_TX.addr = (uint32_t)buff + (mem_inc ? (n << (bits16 ? 1 : 0)) : 0);
	SPI0_TX.remaining = count - n;
	ctl = DMA_CHCTL(SPI0_TX_DMA_CH) & ~(DMA_CHXCTL_CHEN | DMA_CHXCTL_PWIDTH | DMA_CHXCTL_MWIDTH);
	if(bits16)
		ctl |= DMA_PERIPHERAL_WIDTH_16BIT | DMA_MEMORY_WIDTH_16BIT;
	DMA_CHCTL(SPI0_TX_DMA_CH) = ctl;					/* 关通道并切换8/16位宽度 */
	DMA_Channel_Restart(SPI0_TX_DMA_CH, (uint32_t)buff, n, mem_inc);
	return 1;
}

uint8_t SPI0_DMA_Send16(const void *buff, uint32_t count, uint8_t mem_inc)
{
	return SPI0_DMA_Start(buff, count, mem_inc, 1);
}

uint8_t SPI0_DMA_Send8(const void *buff, uint32_t count, uint8_t mem_inc)
{
	return SPI0_DMA_Start(buff, count, mem_inc, 0);
}

uint8_t SPI0_DMA_Busy(void)
{
	return SPI0_TX.busy;
}

/* SPI0_TX(CH2)传输完成中断: 续传下一块或转空闲 */
void DMA_Channel1_2_IRQHandler(void)
{
	if(RESET != dma_interrupt_flag_get(SPI0_TX_DMA_CH, DMA_INT_FLAG_FTF))
	{
		dma_interrupt_flag_clear(SPI0_TX_DMA_CH, DMA_INT_FLAG_G);
		if(0 == SPI0_TX.remaining)
			SPI0_TX.busy = 0;
		else
		{
			uint32_t n = (SPI0_TX.remaining > DMA_CHUNK_MAX) ? DMA_CHUNK_MAX : SPI0_TX.remaining;
			DMA_Channel_Restart(SPI0_TX_DMA_CH, SPI0_TX.addr, n, SPI0_TX.mem_inc);
			SPI0_TX.remaining -= n;
			if(SPI0_TX.mem_inc)
				SPI0_TX.addr += n * SPI0_TX.unit;
		}
	}
}

/*********************************************** SPI1 ***********************************************/

static uint8_t SPI1_Dummy_TX = 0xFF;	/* 只收模式的哑元发送值 */
static uint8_t SPI1_Dummy_RX;			/* 只发模式的接收排空槽 */

/* SPI1全双工收发状态机(RX完成中断驱动, TX/RX同步分块续传) */
typedef struct
{
	volatile uint8_t busy;					/* 0=空闲 1=繁忙 */
	const uint8_t *volatile tx_addr;		/* 下一块发送地址 */
	uint8_t *volatile rx_addr;				/* 下一块接收地址 */
	volatile uint32_t remaining;			/* 剩余未装载的传输数 */
	volatile uint8_t tx_inc;
	volatile uint8_t rx_inc;
	void (*volatile done_cb)(void);			/* 全部完成后的回调(中断上下文) */
} SPI1_XFER_State;

static SPI1_XFER_State SPI1_XFER;

void Hardware_SPI1_Init(void)
{
	spi_parameter_struct spi_init_struct;
	rcu_periph_clock_enable(RCU_SPI1);
	rcu_periph_clock_enable(RCU_GPIOB);
	rcu_periph_clock_enable(RCU_DMA);
	gpio_af_set(GPIOB, GPIO_AF_0, GPIO_PIN_13|GPIO_PIN_14|GPIO_PIN_15);
	gpio_mode_set(GPIOB, GPIO_MODE_AF, GPIO_PUPD_PULLDOWN, GPIO_PIN_13|GPIO_PIN_14|GPIO_PIN_15);
	gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_13|GPIO_PIN_14|GPIO_PIN_15);
	spi_i2s_deinit(SPI1);
	spi_struct_para_init(&spi_init_struct);
	spi_init_struct.trans_mode				= SPI_TRANSMODE_FULLDUPLEX;
	spi_init_struct.device_mode				= SPI_MASTER;
	spi_init_struct.frame_size				= SPI_FRAMESIZE_8BIT;
	spi_init_struct.clock_polarity_phase	= SPI_CK_PL_LOW_PH_1EDGE;
	spi_init_struct.nss						= SPI_NSS_SOFT;
	spi_init_struct.prescale				= SPI_PSC_2;				/* 36MHz, 配合Fast Read(0x0B) */
	spi_init_struct.endian					= SPI_ENDIAN_MSB;
	spi_init(SPI1, &spi_init_struct);
	DMA_Channel_Setup(SPI1_RX_DMA_CH, SPI_DATA_ADDR(SPI1), 0, 0);
	DMA_Channel_Setup(SPI1_TX_DMA_CH, SPI_DATA_ADDR(SPI1), 1, 0);
	dma_interrupt_enable(SPI1_RX_DMA_CH, DMA_INT_FTF);					/* 仅RX完成中断驱动状态机 */
	nvic_irq_enable(DMA_Channel3_4_IRQn, 1);
	spi_dma_enable(SPI1, SPI_DMA_RECEIVE);
	spi_dma_enable(SPI1, SPI_DMA_TRANSMIT);
	spi_enable(SPI1);
	spi_fifo_access_size_config(SPI1, SPI_BYTE_ACCESS);
}

uint8_t SPI1_Transfer_Byte(uint8_t data)
{
	while(0U == (SPI_STAT(SPI1) & SPI_STAT_TBE));
	SPI1_DATA8 = data;
	while(0U == (SPI_STAT(SPI1) & SPI_STAT_RBNE));
	return SPI1_DATA8;
}

void SPI1_Set_Done_Callback(void (*cb)(void))
{
	SPI1_XFER.done_cb = cb;
}

uint8_t SPI1_DMA_Busy(void)
{
	return SPI1_XFER.busy;
}

/* 启动一次异步全双工传输: 繁忙返回0, 成功受理返回1, 先装载RX通道再启动TX */
static uint8_t SPI1_DMA_Transfer_Async(const uint8_t *tx, uint8_t tx_inc, uint8_t *rx, uint8_t rx_inc, uint32_t length)
{
	uint32_t n;
	if(SPI1_XFER.busy)
		return 0;
	if(0 == length)
		return 1;
	SPI1_XFER.busy = 1;
	SPI1_XFER.tx_inc = tx_inc;
	SPI1_XFER.rx_inc = rx_inc;
	n = (length > DMA_CHUNK_MAX) ? DMA_CHUNK_MAX : length;
	SPI1_XFER.tx_addr = tx + (tx_inc ? n : 0);
	SPI1_XFER.rx_addr = rx + (rx_inc ? n : 0);
	SPI1_XFER.remaining = length - n;
	DMA_Channel_Restart(SPI1_RX_DMA_CH, (uint32_t)rx, n, rx_inc);
	DMA_Channel_Restart(SPI1_TX_DMA_CH, (uint32_t)tx, n, tx_inc);
	return 1;
}

uint8_t SPI1_DMA_Receive_Async(uint8_t *rx_data, uint32_t length)
{
	return SPI1_DMA_Transfer_Async(&SPI1_Dummy_TX, 0, rx_data, 1, length);
}

void SPI1_DMA_Send(const uint8_t *tx_data, uint32_t length)
{
	while(0 == SPI1_DMA_Transfer_Async(tx_data, 1, &SPI1_Dummy_RX, 0, length));
	while(SPI1_XFER.busy);
}

void SPI1_DMA_Receive(uint8_t *rx_data, uint32_t length)
{
	while(0 == SPI1_DMA_Transfer_Async(&SPI1_Dummy_TX, 0, rx_data, 1, length));
	while(SPI1_XFER.busy);
}

/* SPI1_RX(CH3)传输完成中断: 续传下一块或转空闲并回调 */
void DMA_Channel3_4_IRQHandler(void)
{
	if(RESET != dma_interrupt_flag_get(SPI1_RX_DMA_CH, DMA_INT_FLAG_FTF))
	{
		dma_interrupt_flag_clear(SPI1_RX_DMA_CH, DMA_INT_FLAG_G);
		if(0 == SPI1_XFER.remaining)
		{
			while(SPI_STAT(SPI1) & SPI_STAT_TRANS);		/* RX已收完, 至多再等亚微秒级尾沿 */
			SPI1_XFER.busy = 0;
			if(SPI1_XFER.done_cb)
				SPI1_XFER.done_cb();
		}
		else
		{
			uint32_t n = (SPI1_XFER.remaining > DMA_CHUNK_MAX) ? DMA_CHUNK_MAX : SPI1_XFER.remaining;
			DMA_Channel_Restart(SPI1_RX_DMA_CH, (uint32_t)SPI1_XFER.rx_addr, n, SPI1_XFER.rx_inc);
			DMA_Channel_Restart(SPI1_TX_DMA_CH, (uint32_t)SPI1_XFER.tx_addr, n, SPI1_XFER.tx_inc);
			SPI1_XFER.remaining -= n;
			if(SPI1_XFER.tx_inc)
				SPI1_XFER.tx_addr += n;
			if(SPI1_XFER.rx_inc)
				SPI1_XFER.rx_addr += n;
		}
	}
}
