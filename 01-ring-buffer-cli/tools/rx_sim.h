/**
 * @file rx_sim.h
 * @brief UART RX buffer sizing simulator built on the real ring buffer.
 *
 * Answers the question every UART driver raises: how big must the RX ring
 * buffer be so that no byte is lost while the main loop is busy elsewhere?
 *
 * Model:
 * - The UART receives a continuous stream at @c baud with @c bits_per_byte
 *   bits per character (10 for 8N1: start + 8 data + stop). Byte @e i is
 *   complete, and pushed by the RX interrupt with rb_put(), at time
 *   (i + 1) * bits_per_byte / baud seconds.
 * - The main loop empties the buffer every @c service_interval_us
 *   microseconds (the longest time it can spend away from app_poll(), e.g.
 *   a flash page erase or a blocking sensor read). Draining is treated as
 *   instantaneous, which holds when one main-loop pass is short compared with
 *   one byte time (87 us at 115200 baud).
 *
 * All timing is done in exact integer arithmetic (time scaled by baud), so
 * results are reproducible and contain no floating-point rounding.
 */
#ifndef RX_SIM_H
#define RX_SIM_H

#include <stddef.h>
#include <stdint.h>

#include "ring_buffer.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Simulation parameters. */
typedef struct {
    uint32_t baud;                /**< Line rate in bits per second, > 0. */
    uint32_t bits_per_byte;       /**< Bits per character on the wire, > 0 (10 for 8N1). */
    uint32_t service_interval_us; /**< Time between buffer drains in us, > 0. */
    uint32_t duration_us;         /**< Simulated time in us, > 0. */
} rx_sim_config_t;

/** @brief Simulation outcome. */
typedef struct {
    uint32_t received;   /**< Bytes delivered by the UART during the run. */
    uint32_t dropped;    /**< Bytes rejected because the buffer was full. */
    uint32_t peak_fill;  /**< Highest buffer fill level seen, in bytes. */
} rx_sim_result_t;

/**
 * @brief Run the simulation through a caller-initialised ring buffer.
 *
 * The buffer is reset first, so its capacity is the only state that matters.
 *
 * @param cfg Simulation parameters.
 * @param rb  Ring buffer to receive into (any power-of-two capacity).
 * @param out Result counters.
 * @return 0 on success, -1 if an argument is NULL or a parameter is zero.
 */
int rx_sim_run(const rx_sim_config_t *cfg, ring_buffer_t *rb, rx_sim_result_t *out);

/**
 * @brief Closed-form upper bound on bytes received in one service interval.
 *
 * ceil(service_interval_us * baud / (bits_per_byte * 1e6)): a buffer of at
 * least this many bytes can never overflow under the model above.
 *
 * @param cfg Simulation parameters (duration_us is ignored).
 * @return Worst-case bytes per interval, or 0 if a parameter is zero.
 */
uint32_t rx_sim_worst_case_bytes(const rx_sim_config_t *cfg);

/**
 * @brief Smallest power of two that is >= @p n (1 for n == 0).
 * @param n Required size; must not exceed 2^31.
 * @return Power-of-two buffer capacity.
 */
uint32_t rx_sim_pow2_ceil(uint32_t n);

#ifdef __cplusplus
}
#endif

#endif /* RX_SIM_H */
