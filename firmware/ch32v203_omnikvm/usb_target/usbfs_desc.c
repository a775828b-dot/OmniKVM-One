#include "usbfs_desc.h"

/* Target B Device Descriptor (Composite HID: Boot Keyboard + Absolute Mouse) */
const uint8_t TgtDevDescr[] = {
    0x12,                                               /* bLength */
    0x01,                                               /* bDescriptorType (Device) */
    0x00, 0x02,                                         /* bcdUSB 2.00 */
    0x00,                                               /* bDeviceClass (per interface) */
    0x00,                                               /* bDeviceSubClass */
    0x00,                                               /* bDeviceProtocol */
    TGT_EP0_SIZE,                                       /* bMaxPacketSize0 */
    (uint8_t)TGT_USB_VID, (uint8_t)(TGT_USB_VID >> 8),  /* idVendor */
    (uint8_t)TGT_USB_PID, (uint8_t)(TGT_USB_PID >> 8),  /* idProduct */
    0x00, 0x04,                                         /* bcdDevice 4.00 */
    0x01,                                               /* iManufacturer */
    0x02,                                               /* iProduct */
    0x03,                                               /* iSerialNumber */
    0x01,                                               /* bNumConfigurations */
};

/* Target B Configuration Descriptor (59 = 0x3B bytes) */
const uint8_t TgtCfgDescr[] = {
    /* Configuration Descriptor (offset 0..8) */
    0x09, 0x02, 0x3B, 0x00, 0x02, 0x01, 0x00, 0xA0, 0x32,

    /* Interface 0: Boot Protocol Keyboard (offset 9..17) */
    0x09, 0x04, 0x00, 0x00, 0x01,
    0x03,   /* bInterfaceClass: HID */
    0x01,   /* bInterfaceSubClass: Boot Interface */
    0x01,   /* bInterfaceProtocol: Keyboard (BIOS/UEFI compatible!) */
    0x00,

    /* HID Descriptor 0 (offset 18..26) */
    0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22,
    (uint8_t)(TGT_REPORT_DESC_LEN_KB & 0xFF),
    (uint8_t)(TGT_REPORT_DESC_LEN_KB >> 8),

    /* Endpoint 1 IN: Keyboard Interrupt (offset 27..33) */
    0x07, 0x05, 0x81, 0x03, TGT_EP1_SIZE, 0x00, 0x04,

    /* Interface 1: 15-bit Absolute Mouse + Wheel (offset 34..42) */
    0x09, 0x04, 0x01, 0x00, 0x01,
    0x03,   /* bInterfaceClass: HID */
    0x00,   /* bInterfaceSubClass: None (full report descriptor) */
    0x00,   /* bInterfaceProtocol: None */
    0x00,

    /* HID Descriptor 1 (offset 43..51) */
    0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22,
    (uint8_t)(TGT_REPORT_DESC_LEN_MS & 0xFF),
    (uint8_t)(TGT_REPORT_DESC_LEN_MS >> 8),

    /* Endpoint 2 IN: Absolute Mouse Interrupt (offset 52..58) */
    0x07, 0x05, 0x82, 0x03, TGT_EP2_SIZE, 0x00, 0x02,
};

/* Standard USB HID 1.11 Boot Keyboard Report Descriptor (63 bytes) */
const uint8_t TgtKeyRepDesc[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x06,        /* Usage (Keyboard) */
    0xA1, 0x01,        /* Collection (Application) */
    0x05, 0x07,        /*   Usage Page (Key Codes) */
    0x19, 0xE0,        /*   Usage Minimum (224 - Left Ctrl) */
    0x29, 0xE7,        /*   Usage Maximum (231 - Right GUI) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x01,        /*   Logical Maximum (1) */
    0x75, 0x01,        /*   Report Size (1) */
    0x95, 0x08,        /*   Report Count (8) */
    0x81, 0x02,        /*   Input (Data, Variable, Absolute) - Modifier byte */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x08,        /*   Report Size (8) */
    0x81, 0x01,        /*   Input (Constant) - Reserved byte */
    0x95, 0x05,        /*   Report Count (5) */
    0x75, 0x01,        /*   Report Size (1) */
    0x05, 0x08,        /*   Usage Page (LEDs) */
    0x19, 0x01,        /*   Usage Minimum (Num Lock) */
    0x29, 0x05,        /*   Usage Maximum (Kana) */
    0x91, 0x02,        /*   Output (Data, Variable, Absolute) - LED report */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x03,        /*   Report Size (3) */
    0x91, 0x01,        /*   Output (Constant) - LED padding */
    0x95, 0x06,        /*   Report Count (6) */
    0x75, 0x08,        /*   Report Size (8) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x73,        /*   Logical Maximum (115 - includes F13..F24) */
    0x05, 0x07,        /*   Usage Page (Key Codes) */
    0x19, 0x00,        /*   Usage Minimum (0) */
    0x29, 0x73,        /*   Usage Maximum (115) */
    0x81, 0x00,        /*   Input (Data, Array) - 6 keycodes */
    0xC0               /* End Collection */
};

/* 15-bit Absolute Mouse (0..32767) + 3 Buttons + Relative Wheel (72 bytes) */
const uint8_t TgtMouseRepDesc[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x02,        /* Usage (Mouse) */
    0xA1, 0x01,        /* Collection (Application) */
    0x09, 0x01,        /*   Usage (Pointer) */
    0xA1, 0x00,        /*   Collection (Physical) */
    /* 3 Buttons + 5 Padding bits = 1 byte */
    0x05, 0x09,        /*     Usage Page (Button) */
    0x19, 0x01,        /*     Usage Minimum (Button 1) */
    0x29, 0x03,        /*     Usage Maximum (Button 3) */
    0x15, 0x00,        /*     Logical Minimum (0) */
    0x25, 0x01,        /*     Logical Maximum (1) */
    0x95, 0x03,        /*     Report Count (3) */
    0x75, 0x01,        /*     Report Size (1) */
    0x81, 0x02,        /*     Input (Data, Variable, Absolute) */
    0x95, 0x01,        /*     Report Count (1) */
    0x75, 0x05,        /*     Report Size (5) */
    0x81, 0x03,        /*     Input (Constant, Variable, Absolute) */
    /* Absolute X, Y (16-bit unsigned, 0..32767) = 4 bytes */
    0x05, 0x01,        /*     Usage Page (Generic Desktop) */
    0x09, 0x30,        /*     Usage (X) */
    0x09, 0x31,        /*     Usage (Y) */
    0x15, 0x00,        /*     Logical Minimum (0) */
    0x26, 0xFF, 0x7F,  /*     Logical Maximum (32767) */
    0x35, 0x00,        /*     Physical Minimum (0) */
    0x46, 0xFF, 0x7F,  /*     Physical Maximum (32767) */
    0x75, 0x10,        /*     Report Size (16) */
    0x95, 0x02,        /*     Report Count (2) */
    0x81, 0x02,        /*     Input (Data, Variable, Absolute) */
    /* Relative Wheel (8-bit signed, -127..127) = 1 byte */
    0x09, 0x38,        /*     Usage (Wheel) */
    0x15, 0x81,        /*     Logical Minimum (-127) */
    0x25, 0x7F,        /*     Logical Maximum (127) */
    0x35, 0x00,        /*     Physical Minimum (0) */
    0x45, 0x00,        /*     Physical Maximum (0) */
    0x75, 0x08,        /*     Report Size (8) */
    0x95, 0x01,        /*     Report Count (1) */
    0x81, 0x06,        /*     Input (Data, Variable, Relative) */
    0xC0,              /*   End Collection (Physical) */
    0xC0               /* End Collection (Application) */
};

_Static_assert(sizeof(TgtKeyRepDesc) == TGT_REPORT_DESC_LEN_KB, "Keyboard report descriptor length mismatch");
_Static_assert(sizeof(TgtMouseRepDesc) == TGT_REPORT_DESC_LEN_MS, "Mouse report descriptor length mismatch");
_Static_assert(sizeof(TgtCfgDescr) == 0x3B, "Target config descriptor length mismatch");

const uint8_t TgtLangDescr[] = { 0x04, 0x03, 0x09, 0x04 };

const uint8_t TgtManuDescr[] = {
    16, 0x03,
    'O',0,'m',0,'n',0,'i',0,'K',0,'V',0,'M',0
};

const uint8_t TgtProdDescr[] = {
    32, 0x03,
    'O',0,'m',0,'n',0,'i',0,'K',0,'V',0,'M',0,' ',0,
    'H',0,'I',0,'D',0,' ',0,'K',0,'B',0,'M',0
};

const uint8_t TgtSerNumDescr[] = {
    30, 0x03,
    'O',0,'M',0,'N',0,'I',0,'K',0,'V',0,'M',0,'-',0,
    'H',0,'I',0,'D',0,'-',0,'0',0,'1',0
};
