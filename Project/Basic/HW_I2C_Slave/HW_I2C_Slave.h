#ifndef __HW_I2C_SLAVE_H
#define __HW_I2C_SLAVE_H

#include <gd32e23x.h>

#define I2C_SLAVE_ADDR			0x11U				/* 7位地址0x11 */
#define I2C_CMD_TABLE_SIZE		16U

// i2c寄存器读写回调
typedef uint8_t (*i2c_cmd_cb_t)(uint8_t arg, uint8_t is_write);

void HW_I2C0_Slave_Init(void);
void I2C_Cmd_Register(uint8_t cmd, i2c_cmd_cb_t cb);

#endif
