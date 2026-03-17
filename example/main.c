/**
 * @file  main.c
 * @brief Example: integrating smartwatch_ble with STM32 HAL (or a POSIX stub).
 *
 * In a real STM32CubeMX project:
 *  - Replace printf() calls with your display/logging driver.
 *  - Replace HAL_BLE_Transmit() body with HAL_UART_Transmit() (or SPI).
 *  - Call BLE_ProcessByte() from UART RX interrupt / DMA callback.
 *  - Call BLE_SendBatteryLevel() periodically from a timer interrupt after
 *    reading the ADC.
 */

#include "smartwatch_ble.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/*  HAL-level transmit stub                                                    */
/*  Replace body with: HAL_UART_Transmit(&huart1, data, length, HAL_MAX_DELAY) */
/* -------------------------------------------------------------------------- */

static void HAL_BLE_Transmit(const uint8_t *data, uint16_t length)
{
    printf("[TX -> BLE module] %.*s", (int)length, (const char *)data);
}

/* -------------------------------------------------------------------------- */
/*  BLE callback implementations                                               */
/* -------------------------------------------------------------------------- */

static void on_time_received(const BLE_TimeSync *time)
{
    printf("[BLE] Time sync received: %04u-%02u-%02u %02u:%02u:%02u\n",
           (unsigned)time->year,
           (unsigned)time->month,
           (unsigned)time->day,
           (unsigned)time->hour,
           (unsigned)time->minute,
           (unsigned)time->second);

    /*
     * Set the on-chip RTC (STM32 example):
     *
     *   RTC_TimeTypeDef sTime = {0};
     *   sTime.Hours   = time->hour;
     *   sTime.Minutes = time->minute;
     *   sTime.Seconds = time->second;
     *   HAL_RTC_SetTime(&hrtc, &sTime, RTC_FORMAT_BIN);
     *
     *   RTC_DateTypeDef sDate = {0};
     *   sDate.Year  = (uint8_t)(time->year - 2000u);
     *   sDate.Month = time->month;
     *   sDate.Date  = time->day;
     *   HAL_RTC_SetDate(&hrtc, &sDate, RTC_FORMAT_BIN);
     */
}

static void on_notification_received(const char *title, const char *message)
{
    printf("[BLE] Notification received:\n");
    printf("        Title:   %s\n", title);
    printf("        Message: %s\n", message);

    /* Display on smartwatch OLED/LCD screen (driver-specific call). */
}

/* -------------------------------------------------------------------------- */
/*  ADC battery read stub                                                      */
/*  Replace with real HAL_ADC_* calls as shown in the comments below.         */
/* -------------------------------------------------------------------------- */

static uint8_t read_battery_percent(void)
{
    /*
     * STM32 HAL ADC example (12-bit ADC, 3.3 V full-scale → 4.2 V battery
     * mapped via resistor divider):
     *
     *   HAL_ADC_Start(&hadc1);
     *   HAL_ADC_PollForConversion(&hadc1, HAL_MAX_DELAY);
     *   uint32_t raw = HAL_ADC_GetValue(&hadc1);
     *   HAL_ADC_Stop(&hadc1);
     *   return (uint8_t)((raw * 100UL) / 4095UL);
     */
    return 75u; /* stub: 75 % */
}

/* -------------------------------------------------------------------------- */
/*  Main                                                                       */
/* -------------------------------------------------------------------------- */

int main(void)
{
    /* ------------------------------------------------------------------ */
    /* 1. Configure and initialise the BLE library.                        */
    /* ------------------------------------------------------------------ */
    BLE_Config ble_cfg;
    memset(&ble_cfg, 0, sizeof(ble_cfg));
    ble_cfg.on_time_received         = on_time_received;
    ble_cfg.on_notification_received = on_notification_received;
    ble_cfg.transmit                 = HAL_BLE_Transmit;

    BLE_Init(&ble_cfg);

    /* ------------------------------------------------------------------ */
    /* 2. Simulate receiving a Time packet (0x01).                         */
    /*                                                                     */
    /*    Frame:  [0x01][0x00][0x07]                                       */
    /*    Payload (7 bytes):                                               */
    /*            [0x07][0xE8]  Year  = 2024 (0x07E8)                     */
    /*            [0x03]        Month = 3                                  */
    /*            [0x11]        Day   = 17 (0x11)                         */
    /*            [0x0C]        Hour  = 12                                 */
    /*            [0x00]        Minute = 0                                 */
    /*            [0x00]        Second = 0                                 */
    /* ------------------------------------------------------------------ */
    {
        const uint8_t time_packet[] = {
            0x01,               /* packet type */
            0x00, 0x07,         /* payload length = 7 */
            0x07, 0xE8,         /* Year = 2024 */
            0x03,               /* Month = 3   */
            0x11,               /* Day   = 17  */
            0x0C,               /* Hour  = 12  */
            0x00,               /* Min   = 0   */
            0x00                /* Sec   = 0   */
        };

        printf("\n--- Feeding Time packet ---\n");
        for (size_t i = 0u; i < sizeof(time_packet); i++) {
            BLE_ProcessByte(time_packet[i]);
        }
    }

    /* ------------------------------------------------------------------ */
    /* 3. Simulate receiving a Notification packet (0x02).                 */
    /*                                                                     */
    /*    Payload layout:                                                  */
    /*            [Title_Len = 5]["Hello"]["World message"]                */
    /* ------------------------------------------------------------------ */
    {
        const char    title[]   = "Hello";
        const char    msg[]     = "World message";
        const uint8_t title_len = (uint8_t)sizeof(title) - 1u; /* no NUL */

        /* Payload = 1 (title_len field) + title + message */
        uint16_t payload_len = 1u + title_len + (uint16_t)(sizeof(msg) - 1u);

        uint8_t notif_packet[3u + 1u + 5u + 13u]; /* 3 header + payload */
        notif_packet[0] = (uint8_t)BLE_PACKET_NOTIFICATION;
        notif_packet[1] = (uint8_t)(payload_len >> 8);
        notif_packet[2] = (uint8_t)(payload_len & 0xFFu);
        notif_packet[3] = title_len;
        memcpy(&notif_packet[4],              title, title_len);
        memcpy(&notif_packet[4 + title_len],  msg,   sizeof(msg) - 1u);

        printf("\n--- Feeding Notification packet ---\n");
        for (size_t i = 0u; i < sizeof(notif_packet); i++) {
            BLE_ProcessByte(notif_packet[i]);
        }
    }

    /* ------------------------------------------------------------------ */
    /* 4. Periodically read the ADC and update battery level over BLE.     */
    /*    In a real project this would be called from a TIM ISR or an RTOS */
    /*    task rather than inline in main().                                */
    /* ------------------------------------------------------------------ */
    printf("\n--- Battery level updates ---\n");

    uint8_t battery = read_battery_percent(); /* 75 % */
    BLE_SendBatteryLevel(battery);            /* SENT  – first call, value changed from UNSET */
    BLE_SendBatteryLevel(battery);            /* SKIP  – same value, filter suppresses TX     */
    BLE_SendBatteryLevel(80u);               /* SENT  – level changed to 80 %               */
    BLE_SendBatteryLevel(80u);               /* SKIP  – same value again                    */

    return 0;
}
