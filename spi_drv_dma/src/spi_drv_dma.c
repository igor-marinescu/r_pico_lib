/*******************************************************************************
 * This file is part of the r_pico_lib library.
 * Copyright (c) 2026 Igor Marinescu (igor.marinescu@gmail.com).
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
 * spi_drv_dma - non-blocking SPI transmit driver for RP2040 / RP2350 (DMA).
 *
 * Two DMA channels per instance: TX (memory -> SPI DR) and RX (SPI DR ->
 * dummy byte). The RX channel completes only after the last byte has been
 * completely shifted out, so its IRQ is used to release CS and clear busy.
 ******************************************************************************/

//******************************************************************************
// Includes
//******************************************************************************
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/gpio.h"

#include "spi_drv_dma.h"

//******************************************************************************
// Defines
//******************************************************************************
#ifndef NUM_DMA_IRQS            // Pico SDK < 2.0
#define NUM_DMA_IRQS            2
#endif

#ifndef DMA_IRQ_NUM             // Pico SDK < 2.0
#define DMA_IRQ_NUM(n)          (DMA_IRQ_0 + (n))
#endif

//******************************************************************************
// Global Variables
//******************************************************************************
static spi_drv_dma_t * instances[SPI_DRV_DMA_MAX_INSTANCES];
static uint8_t irq_users[NUM_DMA_IRQS];   // instances per DMA IRQ line

//******************************************************************************
// Local Functions
//******************************************************************************

static inline void cs_assert(const spi_drv_dma_t * dev){
    if(dev->cfg.pin_cs >= 0)
        gpio_put((uint)dev->cfg.pin_cs, 0);
}

static inline void cs_release(const spi_drv_dma_t * dev){
    if(dev->cfg.pin_cs >= 0)
        gpio_put((uint)dev->cfg.pin_cs, 1);
}

static bool pin_valid(int pin, bool optional){
    if(pin == SPI_DRV_DMA_PIN_UNUSED)
        return optional;
    return (pin >= 0) && (pin < (int)NUM_BANK0_GPIOS);
}

/***************************************************************************//**
* @brief DMA IRQ (shared by all instances): RX channel finished =>
*        all bytes completely shifted out
*******************************************************************************/
static void spi_drv_dma_irq_handler(void){
    for(int i = 0; i < SPI_DRV_DMA_MAX_INSTANCES; i++){
        spi_drv_dma_t * dev = instances[i];
        if(dev == NULL)
            continue;
        uint irq_idx = dev->cfg.dma_irq_index;
        if(dma_irqn_get_channel_status(irq_idx, (uint)dev->dma_rx)){
            dma_irqn_acknowledge_channel(irq_idx, (uint)dev->dma_rx);
            cs_release(dev);
            dev->busy = false;
            if(dev->cfg.on_done != NULL)
                dev->cfg.on_done(dev->cfg.user_ctx);
        }
    }
}

//******************************************************************************
// Exported Functions
//******************************************************************************

/***************************************************************************//**
* @brief Init SPI peripheral, pins and DMA channels
* @param dev [out] instance (allocated by the caller)
* @param cfg [in] configuration (copied into dev)
* @return true on success, false on invalid configuration / no free slot
*******************************************************************************/
bool spi_drv_dma_init(spi_drv_dma_t * dev, const spi_drv_dma_config_t * cfg){

    if((dev == NULL) || (cfg == NULL) || (cfg->spi == NULL) ||
       (cfg->baudrate == 0) || (cfg->mode > 3) ||
       (cfg->dma_irq_index >= NUM_DMA_IRQS) ||
       !pin_valid(cfg->pin_tx, false) || !pin_valid(cfg->pin_sck, false) ||
       !pin_valid(cfg->pin_rx, true)  || !pin_valid(cfg->pin_cs, true) ||
       ((cfg->tx_buf != NULL) && (cfg->tx_buf_size == 0)))
        return false;

    // Find a free instance slot
    int slot = -1;
    for(int i = 0; i < SPI_DRV_DMA_MAX_INSTANCES; i++){
        if(instances[i] == dev)
            return false;               // already initialized
        if((slot < 0) && (instances[i] == NULL))
            slot = i;
    }
    if(slot < 0)
        return false;

    memset(dev, 0, sizeof(*dev));
    dev->cfg = *cfg;

    // SPI peripheral and pins
    dev->actual_baudrate = spi_init(cfg->spi, cfg->baudrate);
    spi_set_format(cfg->spi, 8,
                   (cfg->mode & 2u) ? SPI_CPOL_1 : SPI_CPOL_0,
                   (cfg->mode & 1u) ? SPI_CPHA_1 : SPI_CPHA_0,
                   SPI_MSB_FIRST);
    gpio_set_function((uint)cfg->pin_tx,  GPIO_FUNC_SPI);
    gpio_set_function((uint)cfg->pin_sck, GPIO_FUNC_SPI);
    if(cfg->pin_rx >= 0)
        gpio_set_function((uint)cfg->pin_rx, GPIO_FUNC_SPI);

    if(cfg->pin_cs >= 0){
        gpio_init((uint)cfg->pin_cs);
        gpio_set_dir((uint)cfg->pin_cs, GPIO_OUT);
        cs_release(dev);
    }

    // DMA channels
    dev->dma_tx = dma_claim_unused_channel(true);
    dev->dma_rx = dma_claim_unused_channel(true);

    // TX: memory (incrementing) -> SPI DR (fixed), paced by SPI TX DREQ
    dma_channel_config c = dma_channel_get_default_config((uint)dev->dma_tx);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_dreq(&c, spi_get_dreq(cfg->spi, true));
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    dma_channel_configure((uint)dev->dma_tx, &c,
                          &spi_get_hw(cfg->spi)->dr, NULL, 0, false);

    // RX: SPI DR (fixed) -> dummy byte (fixed), paced by SPI RX DREQ
    c = dma_channel_get_default_config((uint)dev->dma_rx);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_dreq(&c, spi_get_dreq(cfg->spi, false));
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, false);
    dma_channel_configure((uint)dev->dma_rx, &c,
                          &dev->rx_dummy, &spi_get_hw(cfg->spi)->dr, 0, false);

    // Register instance before enabling its interrupt
    instances[slot] = dev;

    // Interrupt only on RX completion
    uint irq_num = DMA_IRQ_NUM(cfg->dma_irq_index);
    if(irq_users[cfg->dma_irq_index]++ == 0){
        irq_add_shared_handler(irq_num, spi_drv_dma_irq_handler,
                               PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
        irq_set_enabled(irq_num, true);
    }
    dma_irqn_set_channel_enabled(cfg->dma_irq_index, (uint)dev->dma_rx, true);
    return true;
}

/***************************************************************************//**
* @brief Release DMA channels, IRQ handler, SPI peripheral and pins.
*        Waits for a running transfer to finish.
* @param dev [in] instance
*******************************************************************************/
void spi_drv_dma_deinit(spi_drv_dma_t * dev){

    int slot = -1;
    for(int i = 0; i < SPI_DRV_DMA_MAX_INSTANCES; i++)
        if((dev != NULL) && (instances[i] == dev))
            slot = i;
    if(slot < 0)
        return;                         // not initialized

    spi_drv_dma_wait_ready(dev);

    uint irq_idx = dev->cfg.dma_irq_index;
    dma_irqn_set_channel_enabled(irq_idx, (uint)dev->dma_rx, false);
    dma_irqn_acknowledge_channel(irq_idx, (uint)dev->dma_rx);
    instances[slot] = NULL;

    // Remove our handler when the last instance on this IRQ line is gone.
    // The IRQ itself stays enabled: other code may share the line.
    if(--irq_users[irq_idx] == 0)
        irq_remove_handler(DMA_IRQ_NUM(irq_idx), spi_drv_dma_irq_handler);

    dma_channel_unclaim((uint)dev->dma_tx);
    dma_channel_unclaim((uint)dev->dma_rx);

    spi_deinit(dev->cfg.spi);
    gpio_deinit((uint)dev->cfg.pin_tx);
    gpio_deinit((uint)dev->cfg.pin_sck);
    if(dev->cfg.pin_rx >= 0)
        gpio_deinit((uint)dev->cfg.pin_rx);
    if(dev->cfg.pin_cs >= 0)
        gpio_deinit((uint)dev->cfg.pin_cs);

    dev->dma_tx = dev->dma_rx = -1;
}

/***************************************************************************//**
* @brief Change the SCK frequency
* @param dev [in] instance
* @param baudrate [in] requested frequency [Hz]
* @return false if a transfer is running (baudrate not changed)
*******************************************************************************/
bool spi_drv_dma_set_baudrate(spi_drv_dma_t * dev, uint32_t baudrate){
    if(dev->busy || (baudrate == 0))
        return false;
    dev->cfg.baudrate = baudrate;
    dev->actual_baudrate = spi_set_baudrate(dev->cfg.spi, baudrate);
    return true;
}

/***************************************************************************//**
* @brief Actual SCK frequency set by the hardware [Hz]
*******************************************************************************/
uint32_t spi_drv_dma_get_baudrate(const spi_drv_dma_t * dev){
    return dev->actual_baudrate;
}

/***************************************************************************//**
* @brief Initiate SPI data transfer.
*        Warning! This is non-blocking function. The function doesn't wait
*        until the transfer finishes.
* @param dev [in] instance
* @param tx_buff [in] pointer to data buffer to send. In zero-copy mode
*        (cfg.tx_buf == NULL) it must stay valid until the transfer finished.
* @param len [in] count of bytes to send
* @return true if SPI has been initiated for transfer
*         false if the SPI is busy or the parameters are invalid
*******************************************************************************/
bool spi_drv_dma_send(spi_drv_dma_t * dev, const uint8_t * tx_buff, size_t len){

    if(dev->busy || (len == 0) || (tx_buff == NULL))
        return false;

    const uint8_t * src = tx_buff;
    if(dev->cfg.tx_buf != NULL){
        if(len > dev->cfg.tx_buf_size)
            return false;
        memcpy(dev->cfg.tx_buf, tx_buff, len);
        src = dev->cfg.tx_buf;
    }

    // Discard any stale RX data and clear overrun flag
    spi_hw_t * hw = spi_get_hw(dev->cfg.spi);
    while(spi_is_readable(dev->cfg.spi))
        (void)hw->dr;
    hw->icr = SPI_SSPICR_RORIC_BITS;

    dev->busy = true;
    cs_assert(dev);

    // Set addresses/counts without starting, then start both simultaneously
    dma_channel_set_write_addr((uint)dev->dma_rx, &dev->rx_dummy, false);
    dma_channel_set_trans_count((uint)dev->dma_rx, (uint32_t)len, false);
    dma_channel_set_read_addr((uint)dev->dma_tx, src, false);
    dma_channel_set_trans_count((uint)dev->dma_tx, (uint32_t)len, false);
    dma_start_channel_mask((1u << dev->dma_tx) | (1u << dev->dma_rx));
    return true;
}

/***************************************************************************//**
* @brief Return busy-status of the SPI
* @return true until the last bit is out and CS is released
*******************************************************************************/
bool spi_drv_dma_is_busy(const spi_drv_dma_t * dev){
    return dev->busy;
}

/***************************************************************************//**
* @brief Block until the running transfer (if any) has finished
*******************************************************************************/
void spi_drv_dma_wait_ready(const spi_drv_dma_t * dev){
    while(dev->busy)
        tight_loop_contents();
}
