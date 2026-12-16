# i2c_drv

Non-blocking, interrupt driven I2C master driver for Raspberry Pi Pico (RP2040) and Pico 2 (RP2350), built on the Pico SDK.

- The application passes in all hardware settings at init time: I2C instance, pins, baudrate, pull-ups and IRQ priority.
- Each I2C bus is a separate instance, so `i2c0` and `i2c1` can run at the same time.
- Transfers don't block. A transfer is a write, a read, or a write followed by a read (repeated start), for example "write register address, read register data".
- The data to write is copied into the driver, so the caller's buffer can be reused right away.
- Every transfer has a timeout, computed from the baudrate and the transfer length.

## Adding it to a project

```sh
git submodule add https://github.com/<user>/r_pico_lib.git lib/r_pico_lib
```

In the application's `CMakeLists.txt`, after `pico_sdk_init()`:

```cmake
add_subdirectory(lib/r_pico_lib)
target_link_libraries(my_app PRIVATE pico_stdlib i2c_drv)
```

## Usage

```c
#include "i2c_drv.h"

static i2c_drv_t i2c_bus;

static const i2c_drv_config_t i2c_bus_cfg = {
    .i2c          = i2c1,
    .baudrate     = 400000,
    .pin_sda      = 14,
    .pin_scl      = 15,
    .pull_up      = true,
    .irq_priority = PICO_HIGHEST_IRQ_PRIORITY,
};

void app_init(void){
    if(!i2c_drv_init(&i2c_bus, &i2c_bus_cfg))
        panic("I2C init failed");
}

// Read 7 bytes starting at register 0x00 of the device 0x68
void app_poll(void){
    static const uint8_t reg = 0x00;
    static uint8_t rx[7];

    switch(i2c_drv_poll_state(&i2c_bus)){
    case i2c_state_busy:
        break;                                  // still running
    case i2c_state_full:
        i2c_drv_get_rx_data(&i2c_bus, rx, sizeof(rx));
        break;                                  // data in rx
    case i2c_state_abort:                       // e.g. NAK, see abort source
        (void)i2c_drv_get_abort_source(&i2c_bus);
        // fall through
    default:                                    // idle or timeout: start a new transfer
        i2c_drv_transfer_start(&i2c_bus, 0x68, &reg, 1, sizeof(rx));
        break;
    }
}
```

### States

| `i2c_drv_poll_state()` | Meaning |
|---|---|
| `i2c_state_idle` | No transfer running, or a write-only transfer finished successfully |
| `i2c_state_busy` | Transfer running |
| `i2c_state_full` | Read transfer finished, get the data with `i2c_drv_get_rx_data()` (state goes back to idle) |
| `i2c_state_abort` | Transfer aborted, e.g. NAK. `i2c_drv_get_abort_source()` returns the `IC_TX_ABRT_SOURCE` bits (`0x01` = address not acknowledged) |
| `i2c_state_tout` | Transfer did not finish in time and was stopped |

`i2c_err_t` is not used by the driver itself. It is a common set of error codes for device drivers built on top of `i2c_drv`.

## Compile-time options

You can override these from the application's CMake file. Don't edit the library:

```cmake
target_compile_definitions(my_app PRIVATE I2C_DRV_BUFF_LEN=64)
```

| Define | Default | Meaning |
|---|---|---|
| `I2C_DRV_BUFF_LEN` | 256 | Maximum number of bytes written and maximum number of bytes read in one transfer. Each instance holds two buffers of this size |

## Limitations

- Master mode with 7-bit addresses only.
- It is not thread safe. Use each instance from one core or context only.
- The timeout assumes the slave doesn't stretch the clock for long. Clock stretching beyond the reserve (2x the nominal transfer time) is reported as `i2c_state_tout`.
- The I2C IRQ of the used instance (`I2C0_IRQ` / `I2C1_IRQ`) is claimed exclusively.

## License

GPL-3.0. See the header of each source file.
