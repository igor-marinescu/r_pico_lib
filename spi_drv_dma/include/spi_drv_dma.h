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
 * All hardware configuration (SPI instance, pins, baudrate, DMA IRQ) is
 * passed in by the application at init time. Every SPI bus/device is an
 * instance (spi_drv_dma_t) owned by the application, so several instances
 * can be used at the same time (e.g. spi0 and spi1).
 *
 * Not thread safe: one instance must be used from a single core/context.
 ******************************************************************************/
#ifndef SPI_DRV_DMA_H
#define SPI_DRV_DMA_H

//******************************************************************************
// Includes
//******************************************************************************
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hardware/spi.h"

#ifdef __cplusplus
extern "C" {
#endif

//******************************************************************************
// Compile-time options (override with target_compile_definitions)
//******************************************************************************

// Max. number of instances initialized at the same time
#ifndef SPI_DRV_DMA_MAX_INSTANCES
#define SPI_DRV_DMA_MAX_INSTANCES   2
#endif

//******************************************************************************
// Types
//******************************************************************************

// Pin value meaning "not used"
#define SPI_DRV_DMA_PIN_UNUSED      (-1)

// Optional callback, called from the DMA IRQ when a transfer has finished
// (all bits shifted out, CS already released). Keep it short.
typedef void (*spi_drv_dma_done_cb_t)(void * user_ctx);

// Instance configuration - filled in by the application
typedef struct {
    spi_inst_t * spi;           // spi0 or spi1
    uint32_t     baudrate;      // requested SCK frequency [Hz]
    uint8_t      mode;          // SPI mode 0..3 (CPOL = bit1, CPHA = bit0)

    int          pin_tx;        // MOSI (required)
    int          pin_sck;       // SCK  (required)
    int          pin_rx;        // MISO, or SPI_DRV_DMA_PIN_UNUSED
    int          pin_cs;        // CS (active low, driven by the driver), or
                                // SPI_DRV_DMA_PIN_UNUSED if the caller drives CS

    uint8_t      dma_irq_index; // DMA IRQ line: 0 = DMA_IRQ_0, 1 = DMA_IRQ_1, ...

    // Optional transmit buffer. If set, spi_drv_dma_send() copies the data
    // into it, so the caller's buffer may be reused immediately (e.g. stack
    // arrays). If NULL, the caller's buffer is sent directly (zero-copy) and
    // must stay valid and unchanged until the transfer has finished.
    uint8_t *    tx_buf;
    size_t       tx_buf_size;

    spi_drv_dma_done_cb_t on_done;  // optional, may be NULL
    void *       user_ctx;          // passed to on_done
} spi_drv_dma_config_t;

// Instance state. Allocated by the application (static or global),
// the fields are private to the driver - do not access them directly.
typedef struct {
    spi_drv_dma_config_t cfg;
    uint32_t      actual_baudrate;
    int           dma_tx;
    int           dma_rx;
    uint8_t       rx_dummy;
    volatile bool busy;
} spi_drv_dma_t;

//******************************************************************************
// Exported Functions
//******************************************************************************

// Init SPI peripheral, pins and DMA channels. The config is copied.
// Returns false on invalid configuration or if no instance slot is free.
bool spi_drv_dma_init(spi_drv_dma_t * dev, const spi_drv_dma_config_t * cfg);

// Release DMA channels, IRQ and SPI peripheral (waits for a running transfer)
void spi_drv_dma_deinit(spi_drv_dma_t * dev);

// Change the SCK frequency (e.g. SD card: 400 kHz init, then fast).
// Returns false if a transfer is running.
bool spi_drv_dma_set_baudrate(spi_drv_dma_t * dev, uint32_t baudrate);

// Actual SCK frequency set by the hardware [Hz]
uint32_t spi_drv_dma_get_baudrate(const spi_drv_dma_t * dev);

// Initiate SPI data transfer (non-blocking, returns immediately).
// Returns false if busy, len == 0, tx_buff == NULL, or len > tx_buf_size
// (copy mode only).
bool spi_drv_dma_send(spi_drv_dma_t * dev, const uint8_t * tx_buff, size_t len);

// Busy-status: true until the last bit is out and CS is released
bool spi_drv_dma_is_busy(const spi_drv_dma_t * dev);

// Block until the running transfer (if any) has finished
void spi_drv_dma_wait_ready(const spi_drv_dma_t * dev);

#ifdef __cplusplus
}
#endif

//******************************************************************************
#endif /* SPI_DRV_DMA_H */
