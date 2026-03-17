/**
 * @file  smartwatch_ble.c
 * @brief Hardware-agnostic BLE communication library – implementation.
 */

#include "smartwatch_ble.h"

#include <string.h>
#include <stdio.h>

/* -------------------------------------------------------------------------- */
/*  Parser state machine                                                       */
/* -------------------------------------------------------------------------- */

typedef enum {
    PARSER_STATE_IDLE,       /**< Waiting for a packet type byte.          */
    PARSER_STATE_LEN_HI,     /**< Waiting for high byte of payload length. */
    PARSER_STATE_LEN_LO,     /**< Waiting for low byte of payload length.  */
    PARSER_STATE_PAYLOAD     /**< Accumulating payload bytes.              */
} ParserState;

/* -------------------------------------------------------------------------- */
/*  Module-level state (static = translation-unit scope only)                 */
/* -------------------------------------------------------------------------- */

static BLE_Config     s_config;
static ParserState    s_state        = PARSER_STATE_IDLE;
static BLE_PacketType s_packet_type  = BLE_PACKET_TIME; /* initialised below */
static uint16_t       s_payload_len  = 0u;
static uint16_t       s_payload_idx  = 0u;
static uint8_t        s_payload_buf[BLE_PAYLOAD_BUF_SIZE];

/** Sentinel value: battery level not yet sent (forces the first transmission). */
#define BATTERY_UNSET 0xFFu
static uint8_t s_last_battery = BATTERY_UNSET;

/* -------------------------------------------------------------------------- */
/*  Internal helpers                                                           */
/* -------------------------------------------------------------------------- */

/**
 * @brief Decode a 7-byte time payload and fire the time callback.
 *
 * Expected layout:
 *   [Year_Hi][Year_Lo][Month][Day][Hour][Minute][Second]
 */
static void process_time_payload(const uint8_t *buf, uint16_t len)
{
    if (len < 7u) {
        return; /* malformed – silently discard */
    }

    BLE_TimeSync ts;
    ts.year   = ((uint16_t)buf[0] << 8) | (uint16_t)buf[1];
    ts.month  = buf[2];
    ts.day    = buf[3];
    ts.hour   = buf[4];
    ts.minute = buf[5];
    ts.second = buf[6];

    if (s_config.on_time_received != NULL) {
        s_config.on_time_received(&ts);
    }
}

/**
 * @brief Decode a notification payload and fire the notification callback.
 *
 * Expected layout:
 *   [Title_Len : 1 byte][Title : Title_Len bytes][Message : remaining bytes]
 *
 * Both title and message are NUL-terminated before being passed to the
 * callback.  Oversized strings are silently truncated to the configured
 * maximum lengths (BLE_MAX_TITLE_LEN / BLE_MAX_MESSAGE_LEN).
 */
static void process_notification_payload(const uint8_t *buf, uint16_t len)
{
    /* Need at least the title_len field (1 byte). */
    if (len < 1u) {
        return;
    }

    uint8_t raw_title_len = buf[0];

    /* Title_len must not exceed the remaining payload. */
    if ((uint16_t)raw_title_len >= len) {
        return; /* malformed – no room for message or title_len too large */
    }

    /* Clamp title to our buffer (reserve one byte for NUL). */
    uint16_t title_len = raw_title_len;
    if (title_len > (BLE_MAX_TITLE_LEN - 1u)) {
        title_len = BLE_MAX_TITLE_LEN - 1u;
    }

    uint16_t msg_offset = 1u + (uint16_t)raw_title_len;
    uint16_t msg_len    = len - msg_offset;

    /* Clamp message to our buffer (reserve one byte for NUL). */
    if (msg_len > (BLE_MAX_MESSAGE_LEN - 1u)) {
        msg_len = BLE_MAX_MESSAGE_LEN - 1u;
    }

    char title[BLE_MAX_TITLE_LEN];
    char message[BLE_MAX_MESSAGE_LEN];

    memcpy(title,   &buf[1],          title_len);
    title[title_len] = '\0';

    memcpy(message, &buf[msg_offset], msg_len);
    message[msg_len] = '\0';

    if (s_config.on_notification_received != NULL) {
        s_config.on_notification_received(title, message);
    }
}

/** Dispatch a fully accumulated payload to the correct decoder. */
static void dispatch_packet(void)
{
    switch (s_packet_type) {
        case BLE_PACKET_TIME:
            process_time_payload(s_payload_buf, s_payload_idx);
            break;

        case BLE_PACKET_NOTIFICATION:
            process_notification_payload(s_payload_buf, s_payload_idx);
            break;

        default:
            /* Unknown packet type – discard. */
            break;
    }
}

/* -------------------------------------------------------------------------- */
/*  Public API                                                                 */
/* -------------------------------------------------------------------------- */

void BLE_Init(const BLE_Config *config)
{
    if (config == NULL) {
        return;
    }

    s_config       = *config;         /* shallow copy */
    s_state        = PARSER_STATE_IDLE;
    s_last_battery = BATTERY_UNSET;
    s_payload_len  = 0u;
    s_payload_idx  = 0u;
}

void BLE_ProcessByte(uint8_t byte)
{
    switch (s_state) {

        case PARSER_STATE_IDLE:
            if (byte == (uint8_t)BLE_PACKET_TIME ||
                byte == (uint8_t)BLE_PACKET_NOTIFICATION) {
                s_packet_type = (BLE_PacketType)byte;
                s_state       = PARSER_STATE_LEN_HI;
            }
            /* Bytes that are not a recognised type are silently ignored. */
            break;

        case PARSER_STATE_LEN_HI:
            s_payload_len = (uint16_t)byte << 8;
            s_state       = PARSER_STATE_LEN_LO;
            break;

        case PARSER_STATE_LEN_LO:
            s_payload_len |= (uint16_t)byte;
            if (s_payload_len == 0u || s_payload_len > BLE_PAYLOAD_BUF_SIZE) {
                /* Zero-length or oversized payload – reset and re-sync. */
                s_state = PARSER_STATE_IDLE;
            } else {
                s_payload_idx = 0u;
                s_state       = PARSER_STATE_PAYLOAD;
            }
            break;

        case PARSER_STATE_PAYLOAD:
            /* Guard against buffer overflow even though s_payload_len is
             * already bounded to BLE_PAYLOAD_BUF_SIZE above. */
            if (s_payload_idx < BLE_PAYLOAD_BUF_SIZE) {
                s_payload_buf[s_payload_idx] = byte;
            }
            s_payload_idx++;

            if (s_payload_idx >= s_payload_len) {
                dispatch_packet();
                s_state = PARSER_STATE_IDLE;
            }
            break;

        default:
            /* Should never happen – recover gracefully. */
            s_state = PARSER_STATE_IDLE;
            break;
    }
}

void BLE_SendBatteryLevel(uint8_t battery_percent)
{
    /* Clamp to valid range. */
    if (battery_percent > 100u) {
        battery_percent = 100u;
    }

    /* Change filter: skip transmission if the level has not changed. */
    if (battery_percent == s_last_battery) {
        return;
    }

    s_last_battery = battery_percent;

    if (s_config.transmit == NULL) {
        return;
    }

    /*
     * Build AT command understood by common BLE UART modules, targeting the
     * battery characteristic UUID FFE4:
     *   AT+BLECHAR=FFE4,<percent>\r\n
     *
     * "AT+BLECHAR=FFE4,100\r\n" is 22 characters; 32 bytes is ample.
     */
    uint8_t cmd[32];
    int len = snprintf((char *)cmd, sizeof(cmd),
                       "AT+BLECHAR=FFE4,%u\r\n",
                       (unsigned int)battery_percent);

    if (len > 0 && (unsigned int)len < sizeof(cmd)) {
        s_config.transmit(cmd, (uint16_t)len);
    }
}
