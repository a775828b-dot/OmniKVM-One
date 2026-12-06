#include "usb_lib.h"
#include "usb_desc.h"
#include "usb_mem.h"
#include "hw_config.h"
#include "usb_istr.h"
#include "usb_pwr.h"
#include "usb_prop.h"
#include "ch32v20x_it.h"
#include "cdc_serial.h"
#include <string.h>

#define CDC_RX_RING_SIZE  512U
#define CDC_RX_RING_MASK  (CDC_RX_RING_SIZE - 1U)

static volatile uint8_t  g_ep3_busy = 0;
static volatile uint8_t  g_rx_paused = 0;
static uint8_t           g_rx_ring[CDC_RX_RING_SIZE];
static volatile uint16_t g_rx_head = 0;
static volatile uint16_t g_rx_tail = 0;
static uint8_t           g_ep2_tmp[DEF_USBD_MAX_PACK_SIZE];

static uint16_t rx_free_space(void)
{
    uint16_t used = (uint16_t)(g_rx_head - g_rx_tail);
    return (uint16_t)(CDC_RX_RING_SIZE - used);
}

void cdc_on_usb_reset(void)
{
    g_ep3_busy = 0;
    g_rx_paused = 0;
    g_rx_head = 0;
    g_rx_tail = 0;
}

void cdc_init(void)
{
    cdc_on_usb_reset();
    Set_USBConfig();
    USB_Init();
    USB_Interrupts_Config();
}

uint8_t cdc_is_ready(void)
{
    return (bDeviceState == CONFIGURED) ? 1 : 0;
}

uint16_t cdc_rx_available(void)
{
    return (uint16_t)(g_rx_head - g_rx_tail);
}

int cdc_rx_getc(void)
{
    if (g_rx_head == g_rx_tail) {
        return -1;
    }
    uint8_t c = g_rx_ring[g_rx_tail & CDC_RX_RING_MASK];
    g_rx_tail++;
    return (int)c;
}

void cdc_poll_rx_resume(void)
{
    if (g_rx_paused && rx_free_space() >= DEF_USBD_MAX_PACK_SIZE) {
        NVIC_DisableIRQ(USB_LP_CAN1_RX0_IRQn);
        if (g_rx_paused && rx_free_space() >= DEF_USBD_MAX_PACK_SIZE) {
            g_rx_paused = 0;
            SetEPRxValid(ENDP2);
        }
        NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);
    }
}

void EP1_IN_Callback(void)
{
}

void EP2_OUT_Callback(void)
{
    uint16_t len = GetEPRxCount(ENDP2);
    if (len > DEF_USBD_MAX_PACK_SIZE) {
        len = DEF_USBD_MAX_PACK_SIZE;
    }
    if (len > 0) {
        PMAToUserBufferCopy(g_ep2_tmp, GetEPRxAddr(ENDP2), len);
        for (uint16_t i = 0; i < len; i++) {
            if ((uint16_t)(g_rx_head - g_rx_tail) < CDC_RX_RING_SIZE) {
                g_rx_ring[g_rx_head & CDC_RX_RING_MASK] = g_ep2_tmp[i];
                g_rx_head++;
            }
        }
    }

    if (rx_free_space() >= DEF_USBD_MAX_PACK_SIZE) {
        SetEPRxValid(ENDP2);
    } else {
        g_rx_paused = 1;
    }
}

void EP3_IN_Callback(void)
{
    g_ep3_busy = 0;
}

uint8_t USBD_ENDPx_DataUp(uint8_t endp, uint8_t *pbuf, uint16_t len)
{
    if (endp != ENDP3) {
        return USB_ERROR;
    }
    if (g_ep3_busy) {
        return USB_ERROR;
    }
    if (len > 0) {
        USB_SIL_Write(EP3_IN, pbuf, len);
    } else {
        SetEPTxCount(ENDP3, 0);
    }
    g_ep3_busy = 1;
    SetEPTxStatus(ENDP3, EP_TX_VALID);
    return USB_SUCCESS;
}

static uint8_t cdc_send_packet(const uint8_t *buf, uint16_t len)
{
    uint32_t t0 = millis();
    while (g_ep3_busy) {
        if (bDeviceState != CONFIGURED || (uint32_t)(millis() - t0) > 40U) {
            g_ep3_busy = 0;
            return 0;
        }
    }
    if (bDeviceState != CONFIGURED) {
        return 0;
    }
    USBD_ENDPx_DataUp(ENDP3, (uint8_t *)buf, len);

    t0 = millis();
    while (g_ep3_busy) {
        if (bDeviceState != CONFIGURED || (uint32_t)(millis() - t0) > 40U) {
            g_ep3_busy = 0;
            return 0;
        }
    }
    return 1;
}

void cdc_write(const uint8_t *data, uint16_t len)
{
    if (!cdc_is_ready() || len == 0) {
        return;
    }
    uint16_t offset = 0;
    while (offset < len) {
        uint16_t chunk = (uint16_t)(len - offset);
        if (chunk > DEF_USBD_MAX_PACK_SIZE) {
            chunk = DEF_USBD_MAX_PACK_SIZE;
        }
        if (!cdc_send_packet(data + offset, chunk)) {
            return;
        }
        offset += chunk;
    }
    /* Send Zero-Length Packet if total size was an exact multiple of 64 */
    if ((len % DEF_USBD_MAX_PACK_SIZE) == 0) {
        cdc_send_packet(NULL, 0);
    }
}

void cdc_write_str(const char *s)
{
    cdc_write((const uint8_t *)s, (uint16_t)strlen(s));
}
