# spi_drv_dma

Non-blocking SPI transmit driver for Raspberry Pi Pico (RP2040) and Pico 2 (RP2350), built on DMA and the Pico SDK.

- The application passes in all hardware settings at init time: SPI instance, pins, baudrate, SPI mode and DMA IRQ line.
- Each SPI device is a separate instance, so `spi0` and `spi1` can run at the same time.
- Transfers don't block. CS is released and `busy` is cleared in the DMA IRQ once the last bit is shifted out.
- An optional completion callback runs from the IRQ.
- You can choose copy mode (data goes into a buffer you provide) or zero-copy mode.
- The baudrate can be changed at runtime, for example 400 kHz during SD card init and then full speed.

## Adding it to a project

```sh
git submodule add https://github.com/<user>/r_pico_lib.git lib/spi_drv_dma
```

In the application's `CMakeLists.txt`, after `pico_sdk_init()`:

```cmake
add_subdirectory(lib/spi_drv_dma)
target_link_libraries(my_app PRIVATE pico_stdlib spi_drv_dma)
```

After cloning a project that uses it:

```sh
git submodule update --init --recursive
```

## Usage

```c
#include "spi_drv_dma.h"

static uint8_t       oled_tx_buf[256];
static spi_drv_dma_t oled_spi;

static const spi_drv_dma_config_t oled_spi_cfg = {
    .spi           = spi0,
    .baudrate      = 1000000,
    .mode          = 0,
    .pin_tx        = 19,
    .pin_sck       = 18,
    .pin_rx        = 16,                    // or SPI_DRV_DMA_PIN_UNUSED
    .pin_cs        = 17,                    // or SPI_DRV_DMA_PIN_UNUSED
    .dma_irq_index = 0,                     // DMA_IRQ_0
    .tx_buf        = oled_tx_buf,           // copy mode; NULL = zero-copy
    .tx_buf_size   = sizeof(oled_tx_buf),
};

void app_init(void){
    if(!spi_drv_dma_init(&oled_spi, &oled_spi_cfg))
        panic("SPI init failed");
}

void app_poll(void){
    static const uint8_t cmd[] = { 0xAF };
    if(!spi_drv_dma_is_busy(&oled_spi))
        spi_drv_dma_send(&oled_spi, cmd, sizeof(cmd));
}
```

### Copy mode and zero-copy mode

| `cfg.tx_buf` | Behaviour |
|---|---|
| set | `spi_drv_dma_send()` copies the data into `tx_buf`. The caller's buffer can be reused right away, including stack arrays. `len` must not exceed `tx_buf_size`. |
| `NULL` | The caller's buffer is sent directly. It must stay valid and unchanged until `spi_drv_dma_is_busy()` returns `false`. |

### Chip select

When `pin_cs` is set, the driver pulls CS low for each `spi_drv_dma_send()` and releases it at the end. With `SPI_DRV_DMA_PIN_UNUSED`, the caller drives CS. Use this for several devices on one bus, or for SD cards, which need clocks with CS high.

## Compile-time options

You can override these from the application's CMake file. Don't edit the library:

```cmake
target_compile_definitions(my_app PRIVATE SPI_DRV_DMA_MAX_INSTANCES=1)
```

| Define | Default | Meaning |
|---|---|---|
| `SPI_DRV_DMA_MAX_INSTANCES` | 2 | Maximum number of instances initialized at the same time |

## Limitations

- The driver only transmits. Received data is discarded.
- It is not thread safe. Use each instance from one core or context only.
- It claims two DMA channels per instance.

## License

GPL-3.0. See the header of each source file.
