#ifndef __USBFS_DESC_H
#define __USBFS_DESC_H

#include <stdint.h>

#define TGT_USB_VID                 0x1A86
#define TGT_USB_PID                 0xFE01  /* OmniKVM Composite HID */

#define TGT_EP0_SIZE                64
#define TGT_EP1_SIZE                8       /* Boot Keyboard (8 bytes) */
#define TGT_EP2_SIZE                8       /* Absolute Mouse (6 bytes) */

#define TGT_REPORT_DESC_LEN_KB      63      /* 0x3F */
#define TGT_REPORT_DESC_LEN_MS      72      /* 0x48 */

#define TGT_DEV_DESC_LEN            ((uint16_t)TgtDevDescr[0])
#define TGT_CFG_DESC_LEN            ((uint16_t)TgtCfgDescr[2] | ((uint16_t)TgtCfgDescr[3] << 8))
#define TGT_LANG_DESC_LEN           ((uint16_t)TgtLangDescr[0])
#define TGT_MANU_DESC_LEN           ((uint16_t)TgtManuDescr[0])
#define TGT_PROD_DESC_LEN           ((uint16_t)TgtProdDescr[0])
#define TGT_SERN_DESC_LEN           ((uint16_t)TgtSerNumDescr[0])

extern const uint8_t TgtDevDescr[];
extern const uint8_t TgtCfgDescr[];
extern const uint8_t TgtKeyRepDesc[];
extern const uint8_t TgtMouseRepDesc[];
extern const uint8_t TgtLangDescr[];
extern const uint8_t TgtManuDescr[];
extern const uint8_t TgtProdDescr[];
extern const uint8_t TgtSerNumDescr[];

#endif /* __USBFS_DESC_H */
