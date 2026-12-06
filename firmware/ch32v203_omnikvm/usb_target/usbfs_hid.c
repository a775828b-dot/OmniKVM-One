#include "usbfs_hid.h"
#include "usbfs_desc.h"
#include "ch32v20x.h"
#include "ch32v20x_usb.h"
#include "ch32v20x_it.h"
#include <string.h>

#define DEF_UEP_IN      0x80
#define DEF_UEP0        0x00
#define DEF_UEP1        0x01
#define DEF_UEP2        0x02

#define pSetupReqPak    ((PUSB_SETUP_REQ)g_ep0_buf)

static const uint8_t   *g_pDescr = NULL;
static volatile uint8_t  g_setup_req_code = 0;
static volatile uint8_t  g_setup_req_type = 0;
static volatile uint16_t g_setup_req_val = 0;
static volatile uint16_t g_setup_req_idx = 0;
static volatile uint16_t g_setup_req_len = 0;

static volatile uint8_t  g_dev_config = 0;
static volatile uint8_t  g_dev_addr = 0;
static volatile uint8_t  g_dev_sleep = 0;
static volatile uint8_t  g_dev_enum = 0;

static volatile uint8_t  g_hid_idle[2] = {0, 0};
static volatile uint8_t  g_hid_proto[2] = {1, 1};
static volatile uint8_t  g_kb_leds = 0;

static volatile uint8_t  g_ep1_busy = 0;
static volatile uint8_t  g_ep2_busy = 0;

__attribute__((aligned(4))) static uint8_t g_ep0_buf[TGT_EP0_SIZE];
__attribute__((aligned(4))) static uint8_t g_ep1_buf[64];
__attribute__((aligned(4))) static uint8_t g_ep2_buf[64];

void USBFS_IRQHandler(void) __attribute__((interrupt("machine")));

static void short_delay_nop(uint32_t loops)
{
    while (loops--) {
        __NOP();
    }
}

static void usbfs_endp_init(void)
{
    USBFSD->UEP4_1_MOD = USBFS_UEP1_TX_EN;
    USBFSD->UEP2_3_MOD = USBFS_UEP2_TX_EN;

    USBFSD->UEP0_DMA = (uint32_t)g_ep0_buf;
    USBFSD->UEP1_DMA = (uint32_t)g_ep1_buf;
    USBFSD->UEP2_DMA = (uint32_t)g_ep2_buf;

    USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_RES_ACK;
    USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_RES_NAK;
    USBFSD->UEP1_TX_CTRL = USBFS_UEP_T_RES_NAK;
    USBFSD->UEP2_TX_CTRL = USBFS_UEP_T_RES_NAK;

    g_ep1_busy = 0;
    g_ep2_busy = 0;
}

void tgt_hid_init(void)
{
    RCC_ClocksTypeDef clocks = {0};
    RCC_GetClocksFreq(&clocks);
    if (clocks.SYSCLK_Frequency == 144000000U) {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div3);
    } else if (clocks.SYSCLK_Frequency == 96000000U) {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div2);
    } else if (clocks.SYSCLK_Frequency == 48000000U) {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div1);
    }
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_USBFS, ENABLE);

    /* Reset USBFS SIE */
    USBFSH->BASE_CTRL = USBFS_UC_RESET_SIE | USBFS_UC_CLR_ALL;
    short_delay_nop(500);
    USBFSH->BASE_CTRL = 0;

    g_dev_config = 0;
    g_dev_addr = 0;
    g_dev_sleep = 0;
    g_dev_enum = 0;

    usbfs_endp_init();
    USBFSD->INT_EN = USBFS_UIE_SUSPEND | USBFS_UIE_BUS_RST | USBFS_UIE_TRANSFER;
    USBFSD->BASE_CTRL = USBFS_UC_DEV_PU_EN | USBFS_UC_INT_BUSY | USBFS_UC_DMA_EN;
    USBFSD->UDEV_CTRL = USBFS_UD_PD_DIS | USBFS_UD_PORT_EN;

    NVIC_InitTypeDef nvic = {0};
    nvic.NVIC_IRQChannel = USBFS_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 1;
    nvic.NVIC_IRQChannelSubPriority = 1;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);
}

uint8_t tgt_hid_is_ready(void)
{
    return g_dev_enum;
}

uint8_t tgt_hid_get_kb_leds(void)
{
    return g_kb_leds;
}

uint8_t tgt_hid_send_keyboard(uint8_t mod, const uint8_t keys[6])
{
    if (!g_dev_enum) {
        return 0;
    }

    uint32_t t0 = millis();
    while (g_ep1_busy) {
        if (!g_dev_enum || (uint32_t)(millis() - t0) > 25U) {
            return 0;
        }
    }

    uint8_t report[8];
    report[0] = mod;
    report[1] = 0x00;
    for (int i = 0; i < 6; i++) {
        report[2 + i] = keys ? keys[i] : 0x00;
    }

    NVIC_DisableIRQ(USBFS_IRQn);
    memcpy(g_ep1_buf, report, 8);
    g_ep1_busy = 1;
    USBFSD->UEP1_TX_LEN = 8;
    USBFSD->UEP1_TX_CTRL = (USBFSD->UEP1_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_ACK;
    NVIC_EnableIRQ(USBFS_IRQn);
    return 1;
}

uint8_t tgt_hid_send_mouse_abs(uint8_t buttons, uint16_t x, uint16_t y, int8_t wheel)
{
    if (!g_dev_enum) {
        return 0;
    }
    if (x > 32767U) x = 32767U;
    if (y > 32767U) y = 32767U;

    uint32_t t0 = millis();
    while (g_ep2_busy) {
        if (!g_dev_enum || (uint32_t)(millis() - t0) > 25U) {
            return 0;
        }
    }

    uint8_t report[6];
    report[0] = buttons & 0x07U;
    report[1] = (uint8_t)(x & 0xFFU);
    report[2] = (uint8_t)((x >> 8) & 0xFFU);
    report[3] = (uint8_t)(y & 0xFFU);
    report[4] = (uint8_t)((y >> 8) & 0xFFU);
    report[5] = (uint8_t)wheel;

    NVIC_DisableIRQ(USBFS_IRQn);
    memcpy(g_ep2_buf, report, 6);
    g_ep2_busy = 1;
    USBFSD->UEP2_TX_LEN = 6;
    USBFSD->UEP2_TX_CTRL = (USBFSD->UEP2_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_ACK;
    NVIC_EnableIRQ(USBFS_IRQn);
    return 1;
}

void USBFS_IRQHandler(void)
{
    uint8_t intflag = USBFSD->INT_FG;
    uint8_t intst   = USBFSD->INT_ST;
    uint8_t errflag = 0;
    uint16_t len = 0;

    if (intflag & USBFS_UIF_TRANSFER) {
        switch (intst & USBFS_UIS_TOKEN_MASK) {
            case USBFS_UIS_TOKEN_IN:
                switch (intst & (USBFS_UIS_TOKEN_MASK | USBFS_UIS_ENDP_MASK)) {
                    case USBFS_UIS_TOKEN_IN | DEF_UEP0:
                        if (g_setup_req_len == 0) {
                            USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_TOG | USBFS_UEP_R_RES_ACK;
                        }
                        if ((g_setup_req_type & USB_REQ_TYP_MASK) == USB_REQ_TYP_STANDARD) {
                            switch (g_setup_req_code) {
                                case USB_GET_DESCRIPTOR:
                                    len = (g_setup_req_len >= TGT_EP0_SIZE) ? TGT_EP0_SIZE : g_setup_req_len;
                                    if (len > 0) {
                                        memcpy(g_ep0_buf, g_pDescr, len);
                                        g_setup_req_len -= len;
                                        g_pDescr += len;
                                        USBFSD->UEP0_TX_LEN = len;
                                        USBFSD->UEP0_TX_CTRL ^= USBFS_UEP_T_TOG;
                                    } else {
                                        USBFSD->UEP0_TX_LEN = 0;
                                        USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_RES_NAK;
                                    }
                                    break;
                                case USB_SET_ADDRESS:
                                    USBFSD->DEV_ADDR = (USBFSD->DEV_ADDR & USBFS_UDA_GP_BIT) | g_dev_addr;
                                    break;
                                default:
                                    break;
                            }
                        }
                        break;

                    case USBFS_UIS_TOKEN_IN | DEF_UEP1:
                        USBFSD->UEP1_TX_CTRL = (USBFSD->UEP1_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_NAK;
                        USBFSD->UEP1_TX_CTRL ^= USBFS_UEP_T_TOG;
                        g_ep1_busy = 0;
                        break;

                    case USBFS_UIS_TOKEN_IN | DEF_UEP2:
                        USBFSD->UEP2_TX_CTRL = (USBFSD->UEP2_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_NAK;
                        USBFSD->UEP2_TX_CTRL ^= USBFS_UEP_T_TOG;
                        g_ep2_busy = 0;
                        break;

                    default:
                        break;
                }
                break;

            case USBFS_UIS_TOKEN_OUT:
                if ((intst & (USBFS_UIS_TOKEN_MASK | USBFS_UIS_ENDP_MASK)) == (USBFS_UIS_TOKEN_OUT | DEF_UEP0)) {
                    if (intst & USBFS_UIS_TOG_OK) {
                        if ((g_setup_req_type & USB_REQ_TYP_MASK) == USB_REQ_TYP_CLASS &&
                            g_setup_req_code == HID_SET_REPORT) {
                            g_kb_leds = g_ep0_buf[0];
                            g_setup_req_len = 0;
                        }
                    }
                    if (g_setup_req_len == 0) {
                        USBFSD->UEP0_TX_LEN = 0;
                        USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_ACK;
                    }
                }
                break;

            case USBFS_UIS_TOKEN_SETUP:
                USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_NAK;
                USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_TOG | USBFS_UEP_R_RES_NAK;

                g_setup_req_type = pSetupReqPak->bRequestType;
                g_setup_req_code = pSetupReqPak->bRequest;
                g_setup_req_len  = pSetupReqPak->wLength;
                g_setup_req_val  = pSetupReqPak->wValue;
                g_setup_req_idx  = pSetupReqPak->wIndex;
                len = 0;
                errflag = 0;

                if ((g_setup_req_type & USB_REQ_TYP_MASK) != USB_REQ_TYP_STANDARD) {
                    if ((g_setup_req_type & USB_REQ_TYP_MASK) == USB_REQ_TYP_CLASS) {
                        switch (g_setup_req_code) {
                            case HID_SET_REPORT:
                                break;
                            case HID_SET_IDLE:
                                if (g_setup_req_idx <= 1) {
                                    g_hid_idle[g_setup_req_idx] = (uint8_t)(g_setup_req_val >> 8);
                                } else {
                                    errflag = 0xFF;
                                }
                                break;
                            case HID_SET_PROTOCOL:
                                if (g_setup_req_idx <= 1) {
                                    g_hid_proto[g_setup_req_idx] = (uint8_t)g_setup_req_val;
                                } else {
                                    errflag = 0xFF;
                                }
                                break;
                            case HID_GET_IDLE:
                                if (g_setup_req_idx <= 1) {
                                    g_ep0_buf[0] = g_hid_idle[g_setup_req_idx];
                                    if (g_setup_req_len > 1) g_setup_req_len = 1;
                                    len = 1;
                                } else {
                                    errflag = 0xFF;
                                }
                                break;
                            case HID_GET_PROTOCOL:
                                if (g_setup_req_idx <= 1) {
                                    g_ep0_buf[0] = g_hid_proto[g_setup_req_idx];
                                    if (g_setup_req_len > 1) g_setup_req_len = 1;
                                    len = 1;
                                } else {
                                    errflag = 0xFF;
                                }
                                break;
                            default:
                                errflag = 0xFF;
                                break;
                        }
                    } else {
                        errflag = 0xFF;
                    }
                } else {
                    switch (g_setup_req_code) {
                        case USB_GET_DESCRIPTOR:
                            switch ((uint8_t)(g_setup_req_val >> 8)) {
                                case USB_DESCR_TYP_DEVICE:
                                    g_pDescr = TgtDevDescr;
                                    len = TGT_DEV_DESC_LEN;
                                    break;
                                case USB_DESCR_TYP_CONFIG:
                                    g_pDescr = TgtCfgDescr;
                                    len = TGT_CFG_DESC_LEN;
                                    break;
                                case USB_DESCR_TYP_HID:
                                    if (g_setup_req_idx == 0) {
                                        g_pDescr = &TgtCfgDescr[18];
                                        len = 9;
                                    } else if (g_setup_req_idx == 1) {
                                        g_pDescr = &TgtCfgDescr[43];
                                        len = 9;
                                    } else {
                                        errflag = 0xFF;
                                    }
                                    break;
                                case USB_DESCR_TYP_REPORT:
                                    if (g_setup_req_idx == 0) {
                                        g_pDescr = TgtKeyRepDesc;
                                        len = TGT_REPORT_DESC_LEN_KB;
                                    } else if (g_setup_req_idx == 1) {
                                        g_pDescr = TgtMouseRepDesc;
                                        len = TGT_REPORT_DESC_LEN_MS;
                                    } else {
                                        errflag = 0xFF;
                                    }
                                    break;
                                case USB_DESCR_TYP_STRING:
                                    switch ((uint8_t)(g_setup_req_val & 0xFF)) {
                                        case 0: g_pDescr = TgtLangDescr;   len = TGT_LANG_DESC_LEN; break;
                                        case 1: g_pDescr = TgtManuDescr;   len = TGT_MANU_DESC_LEN; break;
                                        case 2: g_pDescr = TgtProdDescr;   len = TGT_PROD_DESC_LEN; break;
                                        case 3: g_pDescr = TgtSerNumDescr; len = TGT_SERN_DESC_LEN; break;
                                        default: errflag = 0xFF; break;
                                    }
                                    break;
                                default:
                                    errflag = 0xFF;
                                    break;
                            }
                            if (errflag == 0) {
                                if (g_setup_req_len > len) {
                                    g_setup_req_len = len;
                                }
                                len = (g_setup_req_len >= TGT_EP0_SIZE) ? TGT_EP0_SIZE : g_setup_req_len;
                                memcpy(g_ep0_buf, g_pDescr, len);
                                g_pDescr += len;
                            }
                            break;

                        case USB_SET_ADDRESS:
                            g_dev_addr = (uint8_t)(g_setup_req_val & 0xFF);
                            break;

                        case USB_GET_CONFIGURATION:
                            g_ep0_buf[0] = g_dev_config;
                            if (g_setup_req_len > 1) g_setup_req_len = 1;
                            break;

                        case USB_SET_CONFIGURATION:
                            g_dev_config = (uint8_t)(g_setup_req_val & 0xFF);
                            g_dev_enum = (g_dev_config != 0) ? 1 : 0;
                            USBFSD->UEP1_TX_CTRL = USBFS_UEP_T_RES_NAK;
                            USBFSD->UEP2_TX_CTRL = USBFS_UEP_T_RES_NAK;
                            g_ep1_busy = 0;
                            g_ep2_busy = 0;
                            break;

                        case USB_CLEAR_FEATURE:
                            if ((g_setup_req_type & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE &&
                                (g_setup_req_val & 0xFF) == USB_REQ_FEAT_REMOTE_WAKEUP) {
                                g_dev_sleep &= ~0x01;
                            } else if ((g_setup_req_type & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP &&
                                       (g_setup_req_val & 0xFF) == USB_REQ_FEAT_ENDP_HALT) {
                                uint8_t ep = (uint8_t)(g_setup_req_idx & 0xFF);
                                if (ep == (DEF_UEP_IN | DEF_UEP1)) {
                                    USBFSD->UEP1_TX_CTRL = USBFS_UEP_T_RES_NAK;
                                    g_ep1_busy = 0;
                                } else if (ep == (DEF_UEP_IN | DEF_UEP2)) {
                                    USBFSD->UEP2_TX_CTRL = USBFS_UEP_T_RES_NAK;
                                    g_ep2_busy = 0;
                                } else {
                                    errflag = 0xFF;
                                }
                            } else {
                                errflag = 0xFF;
                            }
                            break;

                        case USB_SET_FEATURE:
                            if ((g_setup_req_type & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE &&
                                (g_setup_req_val & 0xFF) == USB_REQ_FEAT_REMOTE_WAKEUP) {
                                g_dev_sleep |= 0x01;
                            } else if ((g_setup_req_type & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP &&
                                       (g_setup_req_val & 0xFF) == USB_REQ_FEAT_ENDP_HALT) {
                                uint8_t ep = (uint8_t)(g_setup_req_idx & 0xFF);
                                if (ep == (DEF_UEP_IN | DEF_UEP1)) {
                                    USBFSD->UEP1_TX_CTRL = (USBFSD->UEP1_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_STALL;
                                } else if (ep == (DEF_UEP_IN | DEF_UEP2)) {
                                    USBFSD->UEP2_TX_CTRL = (USBFSD->UEP2_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_STALL;
                                } else {
                                    errflag = 0xFF;
                                }
                            } else {
                                errflag = 0xFF;
                            }
                            break;

                        case USB_GET_INTERFACE:
                            g_ep0_buf[0] = 0x00;
                            if (g_setup_req_len > 1) g_setup_req_len = 1;
                            break;

                        case USB_SET_INTERFACE:
                            break;

                        case USB_GET_STATUS:
                            g_ep0_buf[0] = 0x00;
                            g_ep0_buf[1] = 0x00;
                            if ((g_setup_req_type & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE) {
                                if (g_dev_sleep & 0x01) g_ep0_buf[0] = 0x02;
                            } else if ((g_setup_req_type & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP) {
                                uint8_t ep = (uint8_t)(g_setup_req_idx & 0xFF);
                                if (ep == (DEF_UEP_IN | DEF_UEP1) &&
                                    (USBFSD->UEP1_TX_CTRL & USBFS_UEP_T_RES_MASK) == USBFS_UEP_T_RES_STALL) {
                                    g_ep0_buf[0] = 0x01;
                                } else if (ep == (DEF_UEP_IN | DEF_UEP2) &&
                                           (USBFSD->UEP2_TX_CTRL & USBFS_UEP_T_RES_MASK) == USBFS_UEP_T_RES_STALL) {
                                    g_ep0_buf[0] = 0x01;
                                }
                            }
                            if (g_setup_req_len > 2) g_setup_req_len = 2;
                            break;

                        default:
                            errflag = 0xFF;
                            break;
                    }
                }

                if (errflag == 0xFF) {
                    USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_STALL;
                    USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_TOG | USBFS_UEP_R_RES_STALL;
                } else {
                    if (g_setup_req_type & DEF_UEP_IN) {
                        len = (g_setup_req_len > TGT_EP0_SIZE) ? TGT_EP0_SIZE : g_setup_req_len;
                        g_setup_req_len -= len;
                        USBFSD->UEP0_TX_LEN = len;
                        USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_ACK;
                    } else {
                        if (g_setup_req_len == 0) {
                            USBFSD->UEP0_TX_LEN = 0;
                            USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_ACK;
                        } else {
                            USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_TOG | USBFS_UEP_R_RES_ACK;
                        }
                    }
                }
                break;

            default:
                break;
        }
        USBFSD->INT_FG = USBFS_UIF_TRANSFER;
    } else if (intflag & USBFS_UIF_BUS_RST) {
        g_dev_config = 0;
        g_dev_addr = 0;
        g_dev_sleep = 0;
        g_dev_enum = 0;
        USBFSD->DEV_ADDR = 0;
        usbfs_endp_init();
        USBFSD->INT_FG = USBFS_UIF_BUS_RST;
    } else if (intflag & USBFS_UIF_SUSPEND) {
        USBFSD->INT_FG = USBFS_UIF_SUSPEND;
        short_delay_nop(100);
        if (USBFSD->MIS_ST & USBFS_UMS_SUSPEND) {
            g_dev_sleep |= 0x02;
        } else {
            g_dev_sleep &= ~0x02;
        }
    } else {
        USBFSD->INT_FG = intflag;
    }
}
