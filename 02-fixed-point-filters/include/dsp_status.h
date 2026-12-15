/**
 * @file dsp_status.h
 * @brief Status codes shared by every filter in this library.
 */
#ifndef DSP_STATUS_H
#define DSP_STATUS_H

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Result of a filter initialisation call. */
typedef enum {
    DSP_OK = 0,      /**< Operation succeeded. */
    DSP_EINVAL = -1  /**< Invalid argument (NULL pointer or bad length). */
} dsp_status_t;

#ifdef __cplusplus
}
#endif

#endif /* DSP_STATUS_H */
