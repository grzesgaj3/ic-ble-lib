/**
 * @file    smartwatch_ble.h
 * @brief   Hardware-agnostic BLE communication library for a smartwatch prototype.
 *
 * Packet framing
 * ─────────────
 *   [TYPE : 1 byte] [PAYLOAD_LEN : 2 bytes, big-endian] [PAYLOAD : N bytes]
 *
 * Supported packet types
 * ──────────────────────
 *   0x01  Time sync   – payload = 7 bytes:
 *                       [Year_Hi][Year_Lo][Month][Day][Hour][Minute][Second]
 *
 *   0x02  Notification – payload = variable:
 *                        [Title_Len : 1 byte][Title : Title_Len bytes][Message ...]
 *
 * Battery TX
 * ──────────
 *   BLE_SendBatteryLevel() builds an AT command ("AT+BLECHAR=FFE4,<val>\r\n")
 *   and passes it to the registered transmit callback.  The function contains a
 *   simple change filter so the command is only issued when the level changes.
 *
 * Integration with STM32CubeMX / HAL
 * ───────────────────────────────────
 *   1.  Implement the three callbacks defined in BLE_Config.
 *   2.  Call BLE_Init() once during system startup.
 *   3.  Call BLE_ProcessByte() from your UART/SPI receive interrupt or DMA
 *       completion handler.
 *   4.  Call BLE_SendBatteryLevel() periodically (e.g. from a TIM interrupt)
 *       after reading the ADC.
 */

#ifndef SMARTWATCH_BLE_H
#define SMARTWATCH_BLE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/*  Buffer size limits                                                         */
/* -------------------------------------------------------------------------- */

/** Maximum title string length (including NUL terminator). */
#define BLE_MAX_TITLE_LEN    64u

/** Maximum message string length (including NUL terminator). */
#define BLE_MAX_MESSAGE_LEN  256u

/**
 * Internal payload accumulation buffer.
 * Must be large enough to hold the largest expected notification payload:
 *   1 (title_len field) + (BLE_MAX_TITLE_LEN-1) + (BLE_MAX_MESSAGE_LEN-1)
 */
#define BLE_PAYLOAD_BUF_SIZE 512u

/* -------------------------------------------------------------------------- */
/*  Enumerations                                                               */
/* -------------------------------------------------------------------------- */

/** BLE packet type identifiers. */
typedef enum {
    BLE_PACKET_TIME         = 0x01, /**< Time synchronisation packet. */
    BLE_PACKET_NOTIFICATION = 0x02  /**< Push notification packet.    */
} BLE_PacketType;

/* -------------------------------------------------------------------------- */
/*  Structures                                                                 */
/* -------------------------------------------------------------------------- */

/** Decoded time/date received from the companion phone application. */
typedef struct {
    uint16_t year;   /**< Full year, e.g. 2024. */
    uint8_t  month;  /**< Month:  1–12.         */
    uint8_t  day;    /**< Day:    1–31.         */
    uint8_t  hour;   /**< Hour:   0–23.         */
    uint8_t  minute; /**< Minute: 0–59.         */
    uint8_t  second; /**< Second: 0–59.         */
} BLE_TimeSync;

/* -------------------------------------------------------------------------- */
/*  Callback typedefs                                                          */
/* -------------------------------------------------------------------------- */

/**
 * @brief Called when a valid Time packet has been fully parsed.
 * @param time  Pointer to the decoded time structure (valid for the duration
 *              of the callback only – copy if needed).
 */
typedef void (*BLE_TimeCb)(const BLE_TimeSync *time);

/**
 * @brief Called when a valid Notification packet has been fully parsed.
 * @param title    NUL-terminated title string (valid for duration of callback).
 * @param message  NUL-terminated message string (valid for duration of callback).
 */
typedef void (*BLE_NotificationCb)(const char *title, const char *message);

/**
 * @brief HAL-level transmit function provided by the application.
 * @param data    Pointer to the bytes to transmit.
 * @param length  Number of bytes to transmit.
 */
typedef void (*BLE_TransmitCb)(const uint8_t *data, uint16_t length);

/* -------------------------------------------------------------------------- */
/*  Configuration structure                                                    */
/* -------------------------------------------------------------------------- */

/**
 * @brief Library configuration passed to BLE_Init().
 *
 * All fields are optional (NULL is accepted), but the library will silently
 * skip the corresponding action when a callback is not provided.
 */
typedef struct {
    BLE_TimeCb         on_time_received;         /**< Time sync callback.          */
    BLE_NotificationCb on_notification_received; /**< Notification callback.       */
    BLE_TransmitCb     transmit;                 /**< HAL TX callback (UART/SPI).  */
} BLE_Config;

/* -------------------------------------------------------------------------- */
/*  Public API                                                                 */
/* -------------------------------------------------------------------------- */

/**
 * @brief Initialise the BLE library and register application callbacks.
 *
 * Must be called once before any other library function.  Safe to call again
 * to re-configure the library (resets the parser state machine).
 *
 * @param config  Pointer to a filled-in BLE_Config structure.
 *                The structure is copied internally; the caller does not need
 *                to keep it in memory after this call.
 */
void BLE_Init(const BLE_Config *config);

/**
 * @brief Feed one raw byte from the BLE module into the parser.
 *
 * Call this function for every byte received from the BLE module (e.g. from
 * a UART RX interrupt or a DMA completion callback).  The parser runs a
 * non-blocking state machine, so this function always returns immediately.
 *
 * @param byte  The received byte.
 */
void BLE_ProcessByte(uint8_t byte);

/**
 * @brief Send the current battery level to the companion phone application.
 *
 * Builds an AT command of the form "AT+BLECHAR=FFE4,<val>\r\n" and passes it
 * to the registered transmit callback.  A simple change filter prevents
 * redundant transmissions: the command is only issued when @p battery_percent
 * differs from the last successfully sent value.
 *
 * @param battery_percent  Battery level in percent (0–100).  Values above 100
 *                         are clamped to 100.
 */
void BLE_SendBatteryLevel(uint8_t battery_percent);

#ifdef __cplusplus
}
#endif

#endif /* SMARTWATCH_BLE_H */
