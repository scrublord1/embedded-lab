/**
 * @file rx_sizing.c
 * @brief Command-line front end for the RX buffer sizing simulator.
 *
 * Usage:
 * @code
 *   rx_sizing sweep    CSV: baud, interval_us, closed-form bound,
 *                      simulated peak fill, smallest safe power-of-two size
 *   rx_sizing drops    CSV: interval_us, capacity, received, dropped,
 *                      drop percentage at 115200 baud 8N1
 * @endcode
 *
 * tools/plot_rx_sizing.py turns both tables into docs/rx_buffer_sizing.png.
 */
#include <stdio.h>
#include <string.h>

#include "rx_sim.h"

/** @brief Bits per character for 8N1 framing. */
#define BITS_8N1 10u

/** @brief Storage large enough for the worst sweep point (1 Mbaud, 100 ms). */
#define MAX_CAPACITY 16384u

/** @brief Simulated time per point: at least this long ... */
#define MIN_DURATION_US 1000000u

/** @brief ... and at least this many service intervals. */
#define MIN_INTERVALS 50u

static uint8_t storage[MAX_CAPACITY];

static const uint32_t sweep_bauds[] = { 9600u, 115200u, 460800u, 1000000u };

static const uint32_t sweep_intervals_us[] = {
    250u,   500u,   750u,   1000u,  1500u,  2000u,  3000u,  5000u,
    7500u,  10000u, 15000u, 20000u, 30000u, 50000u, 75000u, 100000u,
};

static const uint32_t drop_intervals_us[] = { 2000u, 5000u, 10000u, 20000u };

static const uint32_t drop_capacities[] = { 16u, 32u, 64u, 128u, 256u, 512u, 1024u };

#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

/** @brief Fill in a configuration with the standard simulated duration. */
static rx_sim_config_t make_config(uint32_t baud, uint32_t interval_us)
{
    rx_sim_config_t cfg;
    const uint32_t span = interval_us * MIN_INTERVALS;

    cfg.baud = baud;
    cfg.bits_per_byte = BITS_8N1;
    cfg.service_interval_us = interval_us;
    cfg.duration_us = (span > MIN_DURATION_US) ? span : MIN_DURATION_US;
    return cfg;
}

/** @brief Run one point with a buffer of @p capacity bytes. */
static int run_point(const rx_sim_config_t *cfg, uint32_t capacity, rx_sim_result_t *res)
{
    ring_buffer_t rb;

    if (rb_init(&rb, storage, capacity) != RB_OK) {
        return -1;
    }
    return rx_sim_run(cfg, &rb, res);
}

static int print_sweep(void)
{
    size_t b;
    size_t i;

    printf("baud,interval_us,bound_bytes,peak_fill,min_pow2\n");
    for (b = 0u; b < COUNT_OF(sweep_bauds); b++) {
        for (i = 0u; i < COUNT_OF(sweep_intervals_us); i++) {
            const rx_sim_config_t cfg = make_config(sweep_bauds[b], sweep_intervals_us[i]);
            rx_sim_result_t res;

            if (run_point(&cfg, MAX_CAPACITY, &res) != 0 || res.dropped != 0u) {
                fprintf(stderr, "sweep point %lu baud %lu us failed\n",
                        (unsigned long)cfg.baud, (unsigned long)cfg.service_interval_us);
                return 1;
            }
            printf("%lu,%lu,%lu,%lu,%lu\n", (unsigned long)cfg.baud,
                   (unsigned long)cfg.service_interval_us,
                   (unsigned long)rx_sim_worst_case_bytes(&cfg),
                   (unsigned long)res.peak_fill,
                   (unsigned long)rx_sim_pow2_ceil(res.peak_fill));
        }
    }
    return 0;
}

static int print_drops(void)
{
    size_t i;
    size_t c;

    printf("interval_us,capacity,received,dropped,drop_percent\n");
    for (i = 0u; i < COUNT_OF(drop_intervals_us); i++) {
        for (c = 0u; c < COUNT_OF(drop_capacities); c++) {
            const rx_sim_config_t cfg = make_config(115200u, drop_intervals_us[i]);
            rx_sim_result_t res;

            if (run_point(&cfg, drop_capacities[c], &res) != 0) {
                fprintf(stderr, "drop point failed\n");
                return 1;
            }
            printf("%lu,%lu,%lu,%lu,%.3f\n", (unsigned long)cfg.service_interval_us,
                   (unsigned long)drop_capacities[c], (unsigned long)res.received,
                   (unsigned long)res.dropped,
                   100.0 * (double)res.dropped / (double)res.received);
        }
    }
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc == 2 && strcmp(argv[1], "sweep") == 0) {
        return print_sweep();
    }
    if (argc == 2 && strcmp(argv[1], "drops") == 0) {
        return print_drops();
    }
    fprintf(stderr, "usage: %s sweep|drops\n", (argc > 0) ? argv[0] : "rx_sizing");
    return 2;
}
