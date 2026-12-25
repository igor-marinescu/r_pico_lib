# gpio_drv

Helpers for digital inputs on Raspberry Pi Pico (RP2040) and Pico 2 (RP2350), built on the Pico SDK.

- **Debounce filter** (`gpio_drv_filter_*`): time based. The output follows the input only after the input was stable for the configured time. It also reports rising and falling edges.
- **Quadrature encoder decoder** (`gpio_drv_encoder_*`): decodes the CH-A / CH-B signals of an incremental encoder with a lookup table. It gives the position, the position change since the last read, the direction and a counter of invalid transitions.
- **Test point macros** (`GPIO_DRV_TP_SET/CLR/TGL`): set, clear or toggle a debug output.

The functions don't access any pins. The application sets up the pins, reads them with `gpio_get()` and passes the values in. So the same code also works for signals that don't come straight from a pin, such as an I/O expander.

## Adding it to a project

```sh
git submodule add https://github.com/<user>/r_pico_lib.git lib/r_pico_lib
```

In the application's `CMakeLists.txt`, after `pico_sdk_init()`:

```cmake
add_subdirectory(lib/r_pico_lib)
target_link_libraries(my_app PRIVATE pico_stdlib gpio_drv)
```

## Usage

```c
#include "gpio_drv.h"

#define PIN_BTN     2       // button to GND, external pull-up (active low)
#define PIN_ENC_A   8
#define PIN_ENC_B   9

static gpio_drv_filter_t  btn, enc_a, enc_b;
static gpio_drv_encoder_t enc;

void app_init(void){
    gpio_init(PIN_BTN);   gpio_set_dir(PIN_BTN,   GPIO_IN);
    gpio_init(PIN_ENC_A); gpio_set_dir(PIN_ENC_A, GPIO_IN);
    gpio_init(PIN_ENC_B); gpio_set_dir(PIN_ENC_B, GPIO_IN);

    // Start the filters with the actual pin state (no false edge at startup)
    gpio_drv_filter_init(&btn,   20000, !gpio_get(PIN_BTN));   // 20 ms
    gpio_drv_filter_init(&enc_a,  1000,  gpio_get(PIN_ENC_A)); //  1 ms
    gpio_drv_filter_init(&enc_b,  1000,  gpio_get(PIN_ENC_B));
    gpio_drv_encoder_init(&enc, 4);     // 4 counts = 1 detent
}

// Call every program cycle
void app_poll(void){
    gpio_drv_filter_update(&btn, !gpio_get(PIN_BTN));
    if(gpio_drv_filter_rose(&btn))
        printf("pressed\n");

    gpio_drv_encoder_update(&enc,
        gpio_drv_filter_update(&enc_a, gpio_get(PIN_ENC_A)),
        gpio_drv_filter_update(&enc_b, gpio_get(PIN_ENC_B)));

    int32_t delta = gpio_drv_encoder_get_delta(&enc);
    if(delta != 0)
        printf("pos %ld (%+ld)\n", (long)gpio_drv_encoder_get_pos(&enc), (long)delta);
}
```

### Debounce filter

| Function | Meaning |
|---|---|
| `gpio_drv_filter_init(flt, debounce_us, init_state)` | Sets the debounce time [us] and the initial state |
| `gpio_drv_filter_update(flt, signal)` | Feeds the raw value. Returns the filtered state |
| `gpio_drv_filter_get_state(flt)` | Filtered state |
| `gpio_drv_filter_rose(flt)` / `gpio_drv_filter_fell(flt)` | `true` once after a rising / falling edge of the filtered state |

The timing uses `time_us_32()`, so the debounce time doesn't depend on how fast the main loop runs. Every change of the raw input restarts the stable time.

### Encoder

| Function | Meaning |
|---|---|
| `gpio_drv_encoder_init(enc, steps_per_pos)` | `steps_per_pos` = quadrature counts (1..4) per position step |
| `gpio_drv_encoder_update(enc, ch_a, ch_b)` | Decodes the (debounced) channel signals |
| `gpio_drv_encoder_get_pos(enc)` | Position (`quad / steps_per_pos`, rounded down) |
| `gpio_drv_encoder_get_delta(enc)` | Position change since the last call |
| `gpio_drv_encoder_get_dir(enc)` | Direction of the last valid step (`gpio_drv_dir_pos` / `gpio_drv_dir_neg`) |
| `gpio_drv_encoder_get_err_cnt(enc)` | Number of invalid transitions (both channels changed at once) |

The first `gpio_drv_encoder_update()` call only stores the channel state, so it doesn't count a step.

An increasing error counter means that steps are being lost. Either the update is called too rarely, or the debounce time of the channels is too long for the rotation speed.

### Test points

```c
gpio_init(TP_PIN);
gpio_set_dir(TP_PIN, GPIO_OUT);
GPIO_DRV_TP_TGL(TP_PIN);    // atomic toggle (SIO XOR register)
```

## Limitations

- Everything is polled. The main loop must run faster than the shortest debounce time and faster than the encoder changes state.
- `time_us_32()` wraps every ~71 minutes. That's harmless as long as `gpio_drv_filter_update()` is called regularly.
- It is not thread safe. Use each instance from one core or context only.

## License

GPL-3.0. See the header of each source file.
