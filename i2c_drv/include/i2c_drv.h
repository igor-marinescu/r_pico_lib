/*******************************************************************************
 * This file is part of the r_pico_lib library.
 * Copyright (c) 2024-2026 Igor Marinescu (igor.marinescu@gmail.com).
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 ******************************************************************************/
/*******************************************************************************
 * i2c_drv - non-blocking, interrupt driven I2C master driver for
 * RP2040 / RP2350.
 *
 * All hardware configuration (I2C instance, pins, baudrate, IRQ priority) is
 * passed in by the application at init time. Every I2C bus is an instance
 * (i2c_drv_t) owned by the application, so i2c0 and i2c1 can be used at the
 * same time.
 *
 * Not thread safe: one instance must be used from a single core/context.
 ******************************************************************************/
//******************************************************************************
//      Example use cases:
//
//      - Write a data buffer (wr_buff)
//
//          1. Initiate transfer:
//              i2c_drv_transfer_start(&bus, sl_addr, wr_buff, sizeof(wr_buff), 0);
//
//          2. Every program cycle check if the transfer finished:
//              i2c_state_t state = i2c_drv_poll_state(&bus);
//              if(state != i2c_state_busy)
//              { ...
//
//      - Write a data buffer (wr_buff) and after read a data buffer (rd_buff):
//
//          1. Initiate transfer:
//              i2c_drv_transfer_start(&bus, sl_addr, wr_buff, sizeof(wr_buff), sizeof(rd_buff));
//
//          2. Every program cycle check if the transfer finished (and the receive buffer is full):
//              i2c_state_t state = i2c_drv_poll_state(&bus);
//              if(state == i2c_state_full)
//              { ...
//
//          3. Copy the received data:
//                  int rx_len = i2c_drv_get_rx_data(&bus, rd_buff, sizeof(rd_buff));
//
//      - Read a data buffer (rd_buff):
//
//          1. Initiate transfer:
//              i2c_drv_transfer_start(&bus, sl_addr, NULL, 0, sizeof(rd_buff));
//
//          2. Every program cycle check if the transfer finished (and the receive buffer is full):
//              i2c_state_t state = i2c_drv_poll_state(&bus);
//              if(state == i2c_state_full)
//              { ...
//
//          3. Copy the received data:
//                  int rx_len = i2c_drv_get_rx_data(&bus, rd_buff, sizeof(rd_buff));
//
//******************************************************************************
#ifndef I2C_DRV_H
#define I2C_DRV_H

//******************************************************************************
// Includes
//******************************************************************************
#include <stdbool.h>
#include <stdint.h>

#include "hardware/i2c.h"

#ifdef __cplusplus
extern "C" {
#endif

//******************************************************************************
// Compile-time options (override with target_compile_definitions)
//******************************************************************************

// Size (in bytes) of the write buffer and of the read buffer of an instance.
// It is the maximal number of bytes written / read in one transfer.
#ifndef I2C_DRV_BUFF_LEN
#define I2C_DRV_BUFF_LEN    256
#endif

//******************************************************************************
// Defines
//******************************************************************************

// Time required to send a byte (1 start + 8 bit + 1 ack) (in usec)
#define I2C_DRV_BYTE_TIME_US(baudrate)  ((1000000ul * 10ul) / (uint32_t)(baudrate))

// Time until the driver starts to send data. Practically measured (with analyzer)
// between the call to i2c_drv_transfer_start() and the generated i2c start condition.
// Tested with baudrate 100KHz and 400KHz, the time is ~ 75us.
#define I2C_DRV_START_TIME_US   100ul

//******************************************************************************
// Types
//******************************************************************************

typedef enum {
    i2c_state_idle = 0,     // No transfer running / write transfer finished
    i2c_state_busy,         // Transfer running
    i2c_state_full,         // Read transfer finished, data available
    i2c_state_abort,        // Transfer aborted (see i2c_drv_get_abort_source)
    i2c_state_tout          // Transfer timed out
} i2c_state_t;

// Generic error codes, intended for the I2C device drivers built on i2c_drv
typedef enum {
    i2c_success = 0,        // No error, Operation finished with success
    i2c_err_busy,           // Driver is busy
    i2c_err_abort,          // Driver has aborted the communication
    i2c_err_tout,           // i2c communication has timed out
    i2c_err_length,         // Incorrect length of received data
    i2c_err_unknown,        // Unknown error, incorrect status
    i2c_err_argument,       // Incorrect argument value in function call
    i2c_err_format,         // Incorrect data format
} i2c_err_t;

// Instance configuration - filled in by the application
typedef struct {
    i2c_inst_t * i2c;       // i2c0 or i2c1
    uint32_t     baudrate;  // requested SCL frequency [Hz], e.g. 100000 or 400000
    uint8_t      pin_sda;   // SDA pin
    uint8_t      pin_scl;   // SCL pin
    bool         pull_up;   // enable the internal pull-ups on SDA/SCL
    uint8_t      irq_priority;  // NVIC priority of the I2C IRQ
                                // (0 = PICO_HIGHEST_IRQ_PRIORITY)
} i2c_drv_config_t;

// Instance state. Allocated by the application (static or global),
// the fields are private to the driver - do not access them directly.
typedef struct {
    i2c_drv_config_t     cfg;
    uint32_t             actual_baudrate;
    uint32_t             byte_time_us;  // time to send one byte [us]

    volatile i2c_state_t state;         // state reported to the user
    volatile i2c_state_t state_int;     // internal state (applied at STOP)
    volatile uint32_t    abort_src;     // abort source of the last transfer

    uint32_t             time_start;    // time [us] when the transfer started
    uint32_t             time_tout;     // max. duration [us] of the transfer

    volatile int         wr_cnt;        // number of bytes to write
    volatile int         rd_cnt;        // number of bytes to read
    volatile int         tx_all;        // total commands to send (write + read)
    volatile int         tx_idx;        // index of the next command to send
    volatile int         rd_idx;        // number of bytes received

    uint8_t              wr_buff[I2C_DRV_BUFF_LEN];
    uint8_t              rd_buff[I2C_DRV_BUFF_LEN];
} i2c_drv_t;

//******************************************************************************
// Exported Functions
//******************************************************************************

// Init I2C peripheral, pins and IRQ. The config is copied.
// Returns false on invalid configuration or if the I2C instance is in use.
bool i2c_drv_init(i2c_drv_t * dev, const i2c_drv_config_t * cfg);

// Release IRQ handler, I2C peripheral and pins (a running transfer is cut)
void i2c_drv_deinit(i2c_drv_t * dev);

// Start an I2C transfer: write wr_len bytes, then read rd_len bytes
// (repeated start between them). Non-blocking, returns immediately.
// Returns false if busy, or if wr_len/rd_len > I2C_DRV_BUFF_LEN.
bool i2c_drv_transfer_start(i2c_drv_t * dev, uint8_t sl_addr,
                            const uint8_t * wr_ptr, int wr_len, int rd_len);

// Polls and returns the state of the I2C interface (checks the timeout)
i2c_state_t i2c_drv_poll_state(i2c_drv_t * dev);

// Copies the last read I2C data (if there is any received)
int i2c_drv_get_rx_data(i2c_drv_t * dev, uint8_t * ptr_dst, int dst_max);

// Returns (and clears) the abort source (as mask) of the last transfer
uint32_t i2c_drv_get_abort_source(i2c_drv_t * dev);

// Actual SCL frequency set by the hardware [Hz]
uint32_t i2c_drv_get_baudrate(const i2c_drv_t * dev);

// Time required to send one byte [us] (based on the configured baudrate)
uint32_t i2c_drv_get_byte_time_us(const i2c_drv_t * dev);

#ifdef __cplusplus
}
#endif

//******************************************************************************
#endif /* I2C_DRV_H */
