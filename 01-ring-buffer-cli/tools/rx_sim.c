/**
 * @file rx_sim.c
 * @brief UART RX buffer sizing simulator implementation.
 *
 * Time is kept in units of 1 / (1e6 * baud) seconds, so both byte arrival
 * times and main-loop service times are exact 64-bit integers:
 *   byte i arrives at   (i + 1) * bits_per_byte * 1e6
 *   drain k happens at  k * service_interval_us * baud
 */
#include "rx_sim.h"

/** @brief Microseconds per second. */
#define US_PER_S 1000000u

/** @brief Read and discard everything in the buffer (main-loop drain). */
static void drain(ring_buffer_t *rb)
{
    uint8_t chunk[64];

    while (rb_read(rb, chunk, sizeof(chunk)) > 0u) {
        /* Bytes would be fed to the shell here; the simulation drops them. */
    }
}

/** @brief True if every rate and time parameter is non-zero. */
static int config_valid(const rx_sim_config_t *cfg)
{
    return (cfg->baud != 0u) && (cfg->bits_per_byte != 0u) &&
           (cfg->service_interval_us != 0u);
}

int rx_sim_run(const rx_sim_config_t *cfg, ring_buffer_t *rb, rx_sim_result_t *out)
{
    uint64_t end;
    uint64_t byte_period;
    uint64_t service_period;
    uint64_t next_service;
    uint64_t arrival;
    uint32_t seq = 0u;

    if ((cfg == NULL) || (rb == NULL) || (out == NULL) || !config_valid(cfg) ||
        (cfg->duration_us == 0u)) {
        return -1;
    }

    end = (uint64_t)cfg->duration_us * cfg->baud;
    byte_period = (uint64_t)cfg->bits_per_byte * US_PER_S;
    service_period = (uint64_t)cfg->service_interval_us * cfg->baud;
    next_service = service_period;

    rb_reset(rb);
    out->received = 0u;
    out->dropped = 0u;
    out->peak_fill = 0u;

    for (arrival = byte_period; arrival <= end; arrival += byte_period) {
        /* Main loop runs first if its service time is due (ties included). */
        while (next_service <= arrival) {
            drain(rb);
            next_service += service_period;
        }

        /* RX interrupt: push the completed byte or count it as lost. */
        out->received++;
        if (rb_put(rb, (uint8_t)seq++)) {
            const uint32_t fill = (uint32_t)rb_count(rb);
            if (fill > out->peak_fill) {
                out->peak_fill = fill;
            }
        } else {
            out->dropped++;
        }
    }
    return 0;
}

uint32_t rx_sim_worst_case_bytes(const rx_sim_config_t *cfg)
{
    uint64_t num;
    uint64_t den;

    if ((cfg == NULL) || !config_valid(cfg)) {
        return 0u;
    }
    num = (uint64_t)cfg->service_interval_us * cfg->baud;
    den = (uint64_t)cfg->bits_per_byte * US_PER_S;
    return (uint32_t)((num + den - 1u) / den);
}

uint32_t rx_sim_pow2_ceil(uint32_t n)
{
    uint32_t p = 1u;

    while (p < n) {
        p <<= 1;
    }
    return p;
}
