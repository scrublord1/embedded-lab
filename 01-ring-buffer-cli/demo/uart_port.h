/**
 * @file uart_port.h
 * @brief The few board-specific hooks the shell demo needs from a platform.
 *
 * Everything in demo_app.c is portable. A board port supplies this struct
 * and wires two interrupt handlers to the application:
 *
 * @code
 *   void USART2_IRQHandler(void)                      // STM32 example
 *   {
 *       uint8_t b;
 *       if (USART2->SR & USART_SR_RXNE) {
 *           app_uart_rx_isr((uint8_t)USART2->DR);     // producer of RX buffer
 *       }
 *       if ((USART2->CR1 & USART_CR1_TXEIE) && (USART2->SR & USART_SR_TXE)) {
 *           if (app_uart_tx_isr(&b)) {                // consumer of TX buffer
 *               USART2->DR = b;
 *           } else {
 *               USART2->CR1 &= ~USART_CR1_TXEIE;      // nothing left to send
 *           }
 *       }
 *   }
 *
 *   static void board_tx_kick(void *ctx)
 *   {
 *       (void)ctx;
 *       USART2->CR1 |= USART_CR1_TXEIE;               // TXE fires, ISR sends
 *   }
 * @endcode
 *
 * On nRF52 (UARTE) or ESP32 (uart driver) the shape is the same: the RX path
 * calls app_uart_rx_isr() per byte, and tx_kick() starts the transmitter,
 * which pulls bytes with app_uart_tx_isr() until it returns false.
 */
#ifndef UART_PORT_H
#define UART_PORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Board hooks used by the demo application. */
typedef struct {
    /**
     * @brief Start transmitting from the TX ring buffer.
     *
     * Called after new bytes are queued and repeatedly while the application
     * waits for space, so it must be idempotent (e.g. "enable the TX-empty
     * interrupt"). It may return before the bytes have been sent.
     */
    void (*tx_kick)(void *ctx);

    /** @brief Milliseconds since start-up (wraps after ~49.7 days). */
    uint32_t (*millis)(void *ctx);

    /** @brief Opaque pointer passed to every hook. */
    void *ctx;
} uart_port_t;

#ifdef __cplusplus
}
#endif

#endif /* UART_PORT_H */
