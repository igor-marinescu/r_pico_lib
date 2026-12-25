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
 * gpio_drv - debounce filter and quadrature encoder decoder.
 ******************************************************************************/

//******************************************************************************
// Includes
//******************************************************************************
#include "pico/stdlib.h"
#include "hardware/timer.h"

#include "gpio_drv.h"

//******************************************************************************
// Defines
//******************************************************************************

// Lookup table value of an invalid transition (both channels changed)
#define QDEC_ERR    2

//******************************************************************************
// Global Variables
//******************************************************************************

// Quadrature decoder table, index = (old BA << 2) | new BA
// (bit0 = CH-A, bit1 = CH-B). Value: +1 forward, -1 backward,
// 0 no change, QDEC_ERR invalid transition.
static const int8_t qdec_tbl[16] = {
    //  new BA:  00        01        10        11
    /* old 00 */  0,       +1,       -1,       QDEC_ERR,
    /* old 01 */ -1,        0,       QDEC_ERR, +1,
    /* old 10 */ +1,       QDEC_ERR,  0,       -1,
    /* old 11 */ QDEC_ERR, -1,       +1,        0,
};

//******************************************************************************
// Debounce filter
//******************************************************************************

/***************************************************************************//**
* @brief Init the debounce filter
* @param flt [out] filter instance
* @param debounce_us [in] time the input must be stable before the output
*        state follows it [us]
* @param init_state [in] initial input and output state
*******************************************************************************/
void gpio_drv_filter_init(gpio_drv_filter_t * flt, uint32_t debounce_us,
                          bool init_state)
{
    *flt = (gpio_drv_filter_t){0};
    flt->debounce_us = debounce_us;
    flt->t_change    = time_us_32();
    flt->raw         = init_state;
    flt->state       = init_state;
}

/***************************************************************************//**
* @brief Feed the raw input value. Must be called every program cycle.
* @param flt [in/out] filter instance
* @param signal_in [in] raw input value
* @return filtered state
*******************************************************************************/
bool gpio_drv_filter_update(gpio_drv_filter_t * flt, bool signal_in)
{
    uint32_t now = time_us_32();

    if(signal_in != flt->raw)
    {
        // Input changed: restart the stable time
        flt->raw      = signal_in;
        flt->t_change = now;
    }
    else if((flt->raw != flt->state)
         && ((uint32_t)(now - flt->t_change) >= flt->debounce_us))
    {
        // Input stable long enough: take it over
        flt->state = flt->raw;
        if(flt->state)
            flt->rose = true;
        else
            flt->fell = true;
    }

    return flt->state;
}

/***************************************************************************//**
* @brief Get the filtered state
* @param flt [in] filter instance
* @return filtered state
*******************************************************************************/
bool gpio_drv_filter_get_state(const gpio_drv_filter_t * flt)
{
    return flt->state;
}

/***************************************************************************//**
* @brief Check (and clear) the rising edge of the filtered state
* @param flt [in/out] filter instance
* @return true once after the state changed from false to true
*******************************************************************************/
bool gpio_drv_filter_rose(gpio_drv_filter_t * flt)
{
    bool res = flt->rose;
    flt->rose = false;
    return res;
}

/***************************************************************************//**
* @brief Check (and clear) the falling edge of the filtered state
* @param flt [in/out] filter instance
* @return true once after the state changed from true to false
*******************************************************************************/
bool gpio_drv_filter_fell(gpio_drv_filter_t * flt)
{
    bool res = flt->fell;
    flt->fell = false;
    return res;
}

//******************************************************************************
// Quadrature encoder
//******************************************************************************

/***************************************************************************//**
* @brief Init the encoder
* @param enc [out] encoder instance
* @param steps_per_pos [in] quadrature counts per position step (1..4)
*******************************************************************************/
void gpio_drv_encoder_init(gpio_drv_encoder_t * enc, uint8_t steps_per_pos)
{
    if(steps_per_pos < 1) steps_per_pos = 1;
    if(steps_per_pos > 4) steps_per_pos = 4;

    *enc = (gpio_drv_encoder_t){0};
    enc->steps_per_pos = steps_per_pos;
    enc->dir           = gpio_drv_dir_pos;
}

/***************************************************************************//**
* @brief Decode the quadrature CH-A / CH-B signals
* @param enc [in/out] encoder instance
* @param ch_a [in] CH-A signal (debounced)
* @param ch_b [in] CH-B signal (debounced)
*******************************************************************************/
void gpio_drv_encoder_update(gpio_drv_encoder_t * enc, bool ch_a, bool ch_b)
{
    uint8_t ab = (uint8_t)((ch_b ? 0x02u : 0u) | (ch_a ? 0x01u : 0u));

    // First call: only take over the actual state
    if(!enc->synced)
    {
        enc->ab     = ab;
        enc->synced = true;
        return;
    }

    int8_t step = qdec_tbl[(enc->ab << 2) | ab];
    enc->ab = ab;

    if(step == QDEC_ERR)
    {
        enc->err_cnt++;
    }
    else if(step != 0)
    {
        enc->quad += step;
        enc->dir   = (step > 0) ? gpio_drv_dir_pos : gpio_drv_dir_neg;

        // Floor division (also for negative values)
        int32_t q = enc->quad;
        int32_t s = enc->steps_per_pos;
        enc->pos = (q >= 0) ? (q / s) : -((-q + s - 1) / s);
    }
}

/***************************************************************************//**
* @brief Get the position
* @param enc [in] encoder instance
* @return position
*******************************************************************************/
int32_t gpio_drv_encoder_get_pos(const gpio_drv_encoder_t * enc)
{
    return enc->pos;
}

/***************************************************************************//**
* @brief Get the position change since the last call
* @param enc [in/out] encoder instance
* @return position change
*******************************************************************************/
int32_t gpio_drv_encoder_get_delta(gpio_drv_encoder_t * enc)
{
    int32_t delta = enc->pos - enc->pos_read;
    enc->pos_read = enc->pos;
    return delta;
}

/***************************************************************************//**
* @brief Get the direction of the last valid step
* @param enc [in] encoder instance
* @return direction
*******************************************************************************/
gpio_drv_dir_t gpio_drv_encoder_get_dir(const gpio_drv_encoder_t * enc)
{
    return enc->dir;
}

/***************************************************************************//**
* @brief Get the number of invalid transitions (both channels changed at once)
* @param enc [in] encoder instance
* @return error counter
*******************************************************************************/
uint32_t gpio_drv_encoder_get_err_cnt(const gpio_drv_encoder_t * enc)
{
    return enc->err_cnt;
}
