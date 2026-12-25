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
 * gpio_drv - helpers for digital inputs on RP2040 / RP2350:
 *
 *  - gpio_drv_filter_*  : time based debounce filter for a binary signal
 *  - gpio_drv_encoder_* : quadrature (incremental) encoder decoder
 *  - GPIO_DRV_TP_*      : test point macros (debug outputs)
 *
 * The functions are "pure": they do not access any pins. The application
 * configures the pins, reads them (gpio_get) and passes the values in.
 *
 * Not thread safe: one instance must be used from a single core/context.
 ******************************************************************************/
//******************************************************************************
//      Example use case - button (active low) and encoder:
//
//          gpio_drv_filter_t  btn, enc_a, enc_b;
//          gpio_drv_encoder_t enc;
//
//          gpio_drv_filter_init(&btn,   20000, !gpio_get(PIN_BTN));
//          gpio_drv_filter_init(&enc_a,  1000,  gpio_get(PIN_ENC_A));
//          gpio_drv_filter_init(&enc_b,  1000,  gpio_get(PIN_ENC_B));
//          gpio_drv_encoder_init(&enc, 2);
//
//          // every program cycle:
//          gpio_drv_filter_update(&btn, !gpio_get(PIN_BTN));
//          if(gpio_drv_filter_rose(&btn))
//              ... button pressed
//
//          gpio_drv_encoder_update(&enc,
//              gpio_drv_filter_update(&enc_a, gpio_get(PIN_ENC_A)),
//              gpio_drv_filter_update(&enc_b, gpio_get(PIN_ENC_B)));
//          int32_t delta = gpio_drv_encoder_get_delta(&enc);
//
//******************************************************************************
#ifndef GPIO_DRV_H
#define GPIO_DRV_H

//******************************************************************************
// Includes
//******************************************************************************
#include <stdbool.h>
#include <stdint.h>

#include "hardware/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

//******************************************************************************
// Defines
//******************************************************************************

// Test points (debug outputs). The pin must be initialized as output.
// GPIO_DRV_TP_TGL uses the atomic SIO XOR register (no read-modify-write).
#define GPIO_DRV_TP_SET(pin)    gpio_put((pin), 1)
#define GPIO_DRV_TP_CLR(pin)    gpio_put((pin), 0)
#define GPIO_DRV_TP_TGL(pin)    gpio_xor_mask(1u << (pin))

//******************************************************************************
// Types
//******************************************************************************

// Debounce filter instance. Allocated by the application (static or global),
// the fields are private - use the gpio_drv_filter_* functions.
typedef struct {
    uint32_t debounce_us;   // time the input must be stable [us]
    uint32_t t_change;      // time [us] of the last change of the raw input
    bool     raw;           // last raw input value
    bool     state;         // filtered (debounced) state
    bool     rose;          // rising edge of state, not yet read
    bool     fell;          // falling edge of state, not yet read
} gpio_drv_filter_t;

// Encoder direction (of the last valid step)
typedef enum {
    gpio_drv_dir_pos = 0,   // forward  (quadrature counter increases)
    gpio_drv_dir_neg = 1,   // backward (quadrature counter decreases)
} gpio_drv_dir_t;

// Encoder instance. Allocated by the application (static or global),
// the fields are private - use the gpio_drv_encoder_* functions.
typedef struct {
    int32_t        quad;            // quadrature counter (4 counts per cycle)
    int32_t        pos;             // position (quad / steps_per_pos)
    int32_t        pos_read;        // position at the last get_delta call
    uint32_t       err_cnt;         // number of invalid transitions
    uint8_t        steps_per_pos;   // quadrature counts per position step
    uint8_t        ab;              // last channel state: bit0 = A, bit1 = B
    bool           synced;          // false until the first update
    gpio_drv_dir_t dir;             // direction of the last valid step
} gpio_drv_encoder_t;

//******************************************************************************
// Exported Functions - debounce filter
//******************************************************************************

// Init the filter. The output state changes only after the input was stable
// for debounce_us. init_state is the initial input and output state.
void gpio_drv_filter_init(gpio_drv_filter_t * flt, uint32_t debounce_us,
                          bool init_state);

// Feed the raw input value (call it every program cycle, the timing is done
// with time_us_32). Returns the filtered state.
bool gpio_drv_filter_update(gpio_drv_filter_t * flt, bool signal_in);

// Returns the filtered state
bool gpio_drv_filter_get_state(const gpio_drv_filter_t * flt);

// Returns true once after the filtered state changed from false to true
bool gpio_drv_filter_rose(gpio_drv_filter_t * flt);

// Returns true once after the filtered state changed from true to false
bool gpio_drv_filter_fell(gpio_drv_filter_t * flt);

//******************************************************************************
// Exported Functions - quadrature encoder
//******************************************************************************

// Init the encoder. steps_per_pos: quadrature counts (1..4) per position
// step, e.g. 4 for an encoder with one detent per full quadrature cycle.
void gpio_drv_encoder_init(gpio_drv_encoder_t * enc, uint8_t steps_per_pos);

// Decode the (debounced) CH-A / CH-B signals. Call it every program cycle,
// at least once per quadrature state, otherwise steps are lost.
void gpio_drv_encoder_update(gpio_drv_encoder_t * enc, bool ch_a, bool ch_b);

// Returns the position
int32_t gpio_drv_encoder_get_pos(const gpio_drv_encoder_t * enc);

// Returns the position change since the last call
int32_t gpio_drv_encoder_get_delta(gpio_drv_encoder_t * enc);

// Returns the direction of the last valid step
gpio_drv_dir_t gpio_drv_encoder_get_dir(const gpio_drv_encoder_t * enc);

// Returns the number of invalid transitions (both channels changed at once).
// Increasing values mean that the update is called too rarely or that the
// debounce time of the channels is too long.
uint32_t gpio_drv_encoder_get_err_cnt(const gpio_drv_encoder_t * enc);

#ifdef __cplusplus
}
#endif

//******************************************************************************
#endif /* GPIO_DRV_H */
