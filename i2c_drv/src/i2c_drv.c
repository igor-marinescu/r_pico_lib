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
 * The bytes to write and the read commands are pushed one by one into the
 * TX FIFO from the I2C IRQ (TX_EMPTY). Received bytes are collected on RX_FULL.
 * The transfer ends with the STOP condition (STOP_DET), on which the final
 * state is reported to the user (idle / full / abort).
 ******************************************************************************/

//******************************************************************************
// Includes
//******************************************************************************
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "hardware/irq.h"
#include "hardware/gpio.h"
#include "hardware/timer.h"

#include "i2c_drv.h"

//******************************************************************************
// Defines
//******************************************************************************
#define I2C_DRV_HW_INSTANCES    2       // i2c0, i2c1

// Valid bits of IC_TX_ABRT_SOURCE (without TX_FLUSH_CNT)
#define I2C_DRV_ABRT_SRC_MASK   0x0001FFFFul

//******************************************************************************
// Global Variables
//******************************************************************************
static i2c_drv_t * instances[I2C_DRV_HW_INSTANCES];

//******************************************************************************
// Local Functions
//******************************************************************************

static inline uint hw_index(const i2c_inst_t * i2c){
    return (i2c == i2c0) ? 0u : 1u;
}

static inline uint irq_num(const i2c_drv_t * dev){
    return (uint)I2C0_IRQ + hw_index(dev->cfg.i2c);
}

/***************************************************************************//**
* @brief Read all available bytes from the RX FIFO
*******************************************************************************/
static void rx_drain(i2c_drv_t * dev, i2c_hw_t * hw){
    while(hw->rxflr > 0ul){
        uint8_t rx_data = (uint8_t)hw->data_cmd;
        if(dev->rd_idx < I2C_DRV_BUFF_LEN)
            dev->rd_buff[dev->rd_idx] = rx_data;
        dev->rd_idx++;

        // All received?
        if((dev->rd_idx >= dev->rd_cnt) && (dev->state_int == i2c_state_busy))
            dev->state_int = i2c_state_full;
    }
}

/***************************************************************************//**
* @brief I2C IRQ handler (common for all instances)
*******************************************************************************/
static void irq_handler(i2c_drv_t * dev){

    if(dev == NULL)
        return;

    i2c_hw_t * hw = i2c_get_hw(dev->cfg.i2c);
    uint32_t intr_stat = hw->intr_stat;

    // Abort detected? The controller flushes the TX FIFO and generates a STOP.
    // Do not queue any further bytes, only wait for STOP_DET.
    if(intr_stat & I2C_IC_INTR_STAT_R_TX_ABRT_BITS){
        dev->abort_src = hw->tx_abrt_source & I2C_DRV_ABRT_SRC_MASK;
        dev->state_int = i2c_state_abort;
        hw->intr_mask = I2C_IC_INTR_MASK_M_STOP_DET_BITS;
        // Clear TX_ABORT bit and source (releases the TX FIFO)
        (void)hw->clr_tx_abrt;
    }

    // Something received? (must be handled before STOP_DET: the last byte
    // and the STOP condition may be pending at the same time)
    if(intr_stat & I2C_IC_INTR_STAT_R_RX_FULL_BITS)
        rx_drain(dev, hw);

    // Something to send?
    if((intr_stat & I2C_IC_INTR_STAT_R_TX_EMPTY_BITS) &&
       (dev->state_int != i2c_state_abort)){

        uint32_t tx_flags = 0ul;
        int tx_idx = dev->tx_idx;

        // Transfer Write-Bytes
        if(tx_idx < dev->wr_cnt){
            // First write-byte? Send (re)start
            if(tx_idx == 0)
                tx_flags |= I2C_IC_DATA_CMD_RESTART_BITS;

            // Last write-byte and no bytes to read? Send stop
            if((tx_idx >= (dev->wr_cnt - 1)) && (dev->wr_cnt == dev->tx_all))
                tx_flags |= I2C_IC_DATA_CMD_STOP_BITS;

            hw->data_cmd = tx_flags | (uint32_t)dev->wr_buff[tx_idx];
            dev->tx_idx = tx_idx + 1;
        }
        // Transfer Read-Commands
        else if(tx_idx < dev->tx_all){
            // First read-command? Send (re)start
            if(tx_idx == dev->wr_cnt)
                tx_flags |= I2C_IC_DATA_CMD_RESTART_BITS;

            // Last read-command? Send stop
            if(tx_idx >= (dev->tx_all - 1))
                tx_flags |= I2C_IC_DATA_CMD_STOP_BITS;

            hw->data_cmd = tx_flags | I2C_IC_DATA_CMD_CMD_BITS;
            dev->tx_idx = tx_idx + 1;
        }
        else{
            // Everything queued, disable tx empty interrupt
            hw->intr_mask = hw->intr_mask & ~I2C_IC_INTR_MASK_M_TX_EMPTY_BITS;
        }
    }

    // Stop detected? End of transmission
    if(intr_stat & I2C_IC_INTR_STAT_R_STOP_DET_BITS){
        (void)hw->clr_stop_det;
        // Bytes received between reading intr_stat and now
        if(dev->state_int == i2c_state_busy)
            rx_drain(dev, hw);
        hw->intr_mask = 0;
        dev->state = (dev->state_int == i2c_state_busy) ? i2c_state_idle : dev->state_int;
    }
}

static void i2c0_irq_handler(void){
    irq_handler(instances[0]);
}

static void i2c1_irq_handler(void){
    irq_handler(instances[1]);
}

//******************************************************************************
// Exported Functions
//******************************************************************************

/***************************************************************************//**
* @brief Init I2C peripheral, pins and IRQ
* @param dev [out] instance (allocated by the caller)
* @param cfg [in] configuration (copied into dev)
* @return true on success, false on invalid configuration / I2C already in use
*******************************************************************************/
bool i2c_drv_init(i2c_drv_t * dev, const i2c_drv_config_t * cfg){

    if((dev == NULL) || (cfg == NULL) ||
       ((cfg->i2c != i2c0) && (cfg->i2c != i2c1)) ||
       (cfg->baudrate == 0ul) ||
       (cfg->pin_sda >= NUM_BANK0_GPIOS) || (cfg->pin_scl >= NUM_BANK0_GPIOS) ||
       (cfg->pin_sda == cfg->pin_scl))
        return false;

    uint idx = hw_index(cfg->i2c);
    if(instances[idx] != NULL)
        return false;                   // I2C instance already in use

    memset(dev, 0, sizeof(*dev));
    dev->cfg = *cfg;
    dev->state = dev->state_int = i2c_state_idle;

    // Pins & I2C peripheral
    gpio_set_function(cfg->pin_sda, GPIO_FUNC_I2C);
    gpio_set_function(cfg->pin_scl, GPIO_FUNC_I2C);
    if(cfg->pull_up){
        gpio_pull_up(cfg->pin_sda);
        gpio_pull_up(cfg->pin_scl);
    }
    dev->actual_baudrate = i2c_init(cfg->i2c, cfg->baudrate);
    dev->byte_time_us = I2C_DRV_BYTE_TIME_US(dev->actual_baudrate);
    if(dev->byte_time_us == 0ul)
        dev->byte_time_us = 1ul;

    // Disable all interrupts
    i2c_get_hw(cfg->i2c)->intr_mask = 0;

    // Register instance before enabling its interrupt
    instances[idx] = dev;

    uint irq = irq_num(dev);
    irq_set_exclusive_handler(irq, (idx == 0u) ? i2c0_irq_handler : i2c1_irq_handler);
    irq_set_priority(irq, cfg->irq_priority);
    irq_set_enabled(irq, true);
    return true;
}

/***************************************************************************//**
* @brief Release IRQ handler, I2C peripheral and pins.
*        A running transfer is interrupted.
* @param dev [in] instance
*******************************************************************************/
void i2c_drv_deinit(i2c_drv_t * dev){

    if((dev == NULL) || (dev->cfg.i2c == NULL))
        return;

    uint idx = hw_index(dev->cfg.i2c);
    if(instances[idx] != dev)
        return;                         // not initialized

    uint irq = irq_num(dev);
    i2c_get_hw(dev->cfg.i2c)->intr_mask = 0;
    irq_set_enabled(irq, false);
    irq_remove_handler(irq, (idx == 0u) ? i2c0_irq_handler : i2c1_irq_handler);
    instances[idx] = NULL;

    i2c_deinit(dev->cfg.i2c);
    gpio_deinit(dev->cfg.pin_sda);
    gpio_deinit(dev->cfg.pin_scl);
    if(dev->cfg.pull_up){
        gpio_disable_pulls(dev->cfg.pin_sda);
        gpio_disable_pulls(dev->cfg.pin_scl);
    }

    dev->state = dev->state_int = i2c_state_idle;
}

/***************************************************************************//**
* @brief Start I2C Transfer: write wr_len bytes, then read rd_len bytes.
*        Warning! This is non-blocking function. The function doesn't wait
*        until the transfer finishes, poll the state with i2c_drv_poll_state.
* @param dev [in] instance
* @param sl_addr [in] 7-bit slave address
* @param wr_ptr [in] pointer to data buffer to write (copied into the driver)
* @param wr_len [in] length (in bytes) of data to write (<= I2C_DRV_BUFF_LEN)
* @param rd_len [in] length (in bytes) of data to read (<= I2C_DRV_BUFF_LEN)
* @return true - if the transfer has started
*         false - error starting the transfer (i2c is busy or invalid arguments)
*******************************************************************************/
bool i2c_drv_transfer_start(i2c_drv_t * dev, uint8_t sl_addr,
                            const uint8_t * wr_ptr, int wr_len, int rd_len){

    if((dev == NULL) || (dev->state == i2c_state_busy))
        return false;

    if((wr_ptr == NULL) || (wr_len < 0))
        wr_len = 0;
    if(rd_len < 0)
        rd_len = 0;
    if((wr_len > I2C_DRV_BUFF_LEN) || (rd_len > I2C_DRV_BUFF_LEN) || (sl_addr > 0x7Fu))
        return false;

    i2c_hw_t * hw = i2c_get_hw(dev->cfg.i2c);

    hw->intr_mask = 0;
    hw->enable = 0;
    hw->tar = (uint32_t)sl_addr;
    hw->enable = 1;
    // Clear all interrupts
    (void)hw->clr_intr;

    dev->abort_src = 0ul;
    dev->state = dev->state_int = i2c_state_idle;

    dev->tx_idx = 0;
    dev->rd_idx = 0;
    dev->rd_cnt = rd_len;
    dev->wr_cnt = wr_len;
    if(wr_len > 0)
        memcpy(dev->wr_buff, wr_ptr, (size_t)wr_len);

    // The total commands to send = wr bytes + rd commands
    dev->tx_all = wr_len + rd_len;

    // Time (in usec) required to finish the transfer (with double reserve)
    dev->time_start = time_us_32();
    dev->time_tout = I2C_DRV_START_TIME_US + (dev->byte_time_us * (uint32_t)dev->tx_all * 2ul);

    // Unmask necessary interrupts (this jumps in interrupt and starts sending data)
    if(dev->tx_all > 0){
        dev->state = dev->state_int = i2c_state_busy;
        hw->intr_mask = I2C_IC_INTR_MASK_M_TX_EMPTY_BITS    // Tx-Empty -> next byte can be sent
                      | I2C_IC_INTR_MASK_M_TX_ABRT_BITS     // Tx-Abort -> abort detected
                      | I2C_IC_INTR_MASK_M_RX_FULL_BITS     // Rx-Full -> new byte received
                      | I2C_IC_INTR_MASK_M_STOP_DET_BITS;   // Stop -> end of transmission
    }
    return true;
}

/***************************************************************************//**
* @brief Polls and returns the state of the I2C interface (checks the timeout)
* @param dev [in] instance
* @return state - the state of I2C interface
*******************************************************************************/
i2c_state_t i2c_drv_poll_state(i2c_drv_t * dev){

    // If i2c still busy, check timeout
    if((dev->state == i2c_state_busy) &&
       ((time_us_32() - dev->time_start) >= dev->time_tout)){

        // Lock out the IRQ, the transfer may finish right now
        uint irq = irq_num(dev);
        irq_set_enabled(irq, false);
        if(dev->state == i2c_state_busy){
            // Timeout occurred, stop transfer
            i2c_hw_t * hw = i2c_get_hw(dev->cfg.i2c);
            hw->intr_mask = 0;
            hw->enable = 0;
            dev->state = dev->state_int = i2c_state_tout;
        }
        irq_set_enabled(irq, true);
    }

    return dev->state;
}

/***************************************************************************//**
* @brief Copies the last read I2C data (if there is any received).
*        Afterwards the state is set to idle.
* @param dev [in] instance
* @param ptr_dst [out] pointer to buffer where the received data is copied
* @param dst_max [in] the maximal capacity (in bytes) of ptr_dst buffer
* @return the number of received and copied bytes in ptr_dst
*         if there are more received bytes than dst_max, dst_max is returned
*******************************************************************************/
int i2c_drv_get_rx_data(i2c_drv_t * dev, uint8_t * ptr_dst, int dst_max){

    if(dev->state != i2c_state_full)
        return 0;

    int len = dev->rd_idx;
    if(len > I2C_DRV_BUFF_LEN)
        len = I2C_DRV_BUFF_LEN;

    //!!! TODO: Improvement idea: if there is no place in ptr_dst to store
    // the entire rd_buff, copy dst_max elements, after this don't
    // reset the state but keep the remaining (unread) elements in rd_buff.
    // In this case man can read the remaining elements by calling
    // the function once more
    if(len > dst_max)
        len = dst_max;

    if((len > 0) && (ptr_dst != NULL))
        memcpy(ptr_dst, dev->rd_buff, (size_t)len);
    else
        len = 0;

    dev->state = i2c_state_idle;
    return len;
}

/***************************************************************************//**
* @brief Returns the abort source (as mask) of the last transfer or 0ul in case
*        the transfer has finished with success. The value is cleared.
* @param dev [in] instance
* @return 0x00ul - the last transfer finished with success
*         0x01ul - 7-bit address not ACKed by any slave
*         0x02ul - byte 1 of 10Bit address not ACKed by any slave
*         0x04ul - byte 2 of 10Bit address not ACKed by any slave
*         0x08ul - transmitted data not ACKed by addressed slave
*          ...     (see RP2040/RP2350 datasheet, IC_TX_ABRT_SOURCE)
*******************************************************************************/
uint32_t i2c_drv_get_abort_source(i2c_drv_t * dev){
    uint32_t ret = dev->abort_src;
    dev->abort_src = 0ul;
    return ret;
}

/***************************************************************************//**
* @brief Actual SCL frequency set by the hardware [Hz]
*******************************************************************************/
uint32_t i2c_drv_get_baudrate(const i2c_drv_t * dev){
    return dev->actual_baudrate;
}

/***************************************************************************//**
* @brief Time required to send one byte [us]
*******************************************************************************/
uint32_t i2c_drv_get_byte_time_us(const i2c_drv_t * dev){
    return dev->byte_time_us;
}
