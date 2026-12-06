#include "usb_lib.h"
#include "usb_desc.h"

const uint8_t USBD_DeviceDescriptor[USBD_SIZE_DEVICE_DESC] = {
    USBD_SIZE_DEVICE_DESC,          /* bLength */
    0x01,                           /* bDescriptorType (Device) */
    0x00, 0x02,                     /* bcdUSB 2.00 */
    0x02,                           /* bDeviceClass (CDC) */
    0x00,                           /* bDeviceSubClass */
    0x00,                           /* bDeviceProtocol */
    DEF_USBD_UEP0_SIZE,             /* bMaxPacketSize0 */
    0x86, 0x1A,                     /* idVendor  0x1A86 (WCH) */
    0x0C, 0xFE,                     /* idProduct 0xFE0C (CDC ACM) */
    0x00, 0x04,                     /* bcdDevice 4.00 (Rev 4.0) */
    0x01,                           /* iManufacturer */
    0x02,                           /* iProduct */
    0x03,                           /* iSerialNumber */
    0x01,                           /* bNumConfigurations */
};

const uint8_t USBD_ConfigDescriptor[USBD_SIZE_CONFIG_DESC] = {
    /* Configuration Descriptor */
    0x09,                           /* bLength */
    0x02,                           /* bDescriptorType */
    USBD_SIZE_CONFIG_DESC & 0xFF, USBD_SIZE_CONFIG_DESC >> 8,
    0x02,                           /* bNumInterfaces */
    0x01,                           /* bConfigurationValue */
    0x00,                           /* iConfiguration */
    0x80,                           /* bmAttributes: Bus Powered */
    0x32,                           /* MaxPower: 100mA */

    /* Interface 0 (CDC Control) */
    0x09, 0x04, 0x00, 0x00, 0x01, 0x02, 0x02, 0x01, 0x00,

    /* CDC Functional Descriptors */
    0x05, 0x24, 0x00, 0x10, 0x01,   /* Header */
    0x05, 0x24, 0x01, 0x00, 0x01,   /* Call Management (Data IF = 1) */
    0x04, 0x24, 0x02, 0x02,         /* ACM (Set/Get Line Coding + Line State) */
    0x05, 0x24, 0x06, 0x00, 0x01,   /* Union (Master IF 0, Slave IF 1) */

    /* Endpoint 1 IN (Interrupt Notification) */
    0x07, 0x05, 0x81, 0x03, 0x40, 0x00, 0x10,

    /* Interface 1 (CDC Data) */
    0x09, 0x04, 0x01, 0x00, 0x02, 0x0A, 0x00, 0x00, 0x00,

    /* Endpoint 2 OUT (Bulk RX from Host A) */
    0x07, 0x05, 0x02, 0x02, 0x40, 0x00, 0x00,

    /* Endpoint 3 IN (Bulk TX to Host A) */
    0x07, 0x05, 0x83, 0x02, 0x40, 0x00, 0x00,
};

const uint8_t USBD_StringLangID[USBD_SIZE_STRING_LANGID] = {
    USBD_SIZE_STRING_LANGID, USB_STRING_DESCRIPTOR_TYPE, 0x09, 0x04
};

const uint8_t USBD_StringVendor[USBD_SIZE_STRING_VENDOR] = {
    USBD_SIZE_STRING_VENDOR, USB_STRING_DESCRIPTOR_TYPE,
    'O',0,'m',0,'n',0,'i',0,'K',0,'V',0,'M',0
};

const uint8_t USBD_StringProduct[USBD_SIZE_STRING_PRODUCT] = {
    USBD_SIZE_STRING_PRODUCT, USB_STRING_DESCRIPTOR_TYPE,
    'O',0,'m',0,'n',0,'i',0,'K',0,'V',0,'M',0,'-',0,'O',0,'n',0,'e',0,
    ' ',0,'C',0,'o',0,'n',0,'t',0,'r',0,'o',0,'l',0
};

uint8_t USBD_StringSerial[USBD_SIZE_STRING_SERIAL] = {
    USBD_SIZE_STRING_SERIAL, USB_STRING_DESCRIPTOR_TYPE,
    'O',0,'M',0,'N',0,'I',0,'K',0,'V',0,'M',0,'-',0,'R',0,'4',0,'-',0,
    '0',0,'0',0,'1',0
};
