#ifndef CSOS_USB_UHCI_H
#define CSOS_USB_UHCI_H

#include <stdint.h>


#define UHCI_USBCMD 0x00
#define UHCI_USBSTS 0x02
#define UHCI_USBINTR 0x04
#define UHCI_FRNUM 0x06
#define UHCI_FLBASEADD 0x08
#define UHCI_SOF 0x0C
#define UHCI_PORTSC1 0x10
#define UHCI_PORTSC2 0x12

#define UHCI_CMD_RS 0x0001
#define UHCI_CMD_HCRESET 0x0002
#define UHCI_CMD_GRESET 0x0004
#define UHCI_CMD_CF 0x0040
#define UHCI_CMD_MAXP 0x0080

#define UHCI_STS_HCHALTED 0x0020

#define UHCI_PORT_CONNECT 0x0001
#define UHCI_PORT_CSC 0x0002
#define UHCI_PORT_ENABLE 0x0004
#define UHCI_PORT_EN_CHG 0x0008
#define UHCI_PORT_LSDA 0x0100
#define UHCI_PORT_RESET 0x0200

#define UHCI_TD_SPD (1u << 29)
#define UHCI_TD_CERR (3u << 27)
#define UHCI_TD_LS (1u << 26)
#define UHCI_TD_ACTIVE (1u << 23)
#define UHCI_TD_STALL (1u << 22)
#define UHCI_TD_DBUF (1u << 21)
#define UHCI_TD_BABBLE (1u << 20)
#define UHCI_TD_NAK (1u << 19)
#define UHCI_TD_CRC (1u << 18)
#define UHCI_TD_BITSTUFF (1u << 17)
#define UHCI_TD_ACTLEN 0x7FFu
#define UHCI_TD_ERRBITS                                                    \
    (UHCI_TD_STALL | UHCI_TD_DBUF | UHCI_TD_BABBLE | UHCI_TD_CRC | \
     UHCI_TD_BITSTUFF)

#define UHCI_TD_TOGGLE (1u << 19)
#define UHCI_TD_MAXLEN_SHIFT 21
#define UHCI_TD_MAXLEN_MASK 0x7FFu
#define UHCI_TD_EP_SHIFT 15
#define UHCI_TD_DEV_SHIFT 8

#define UHCI_PID_SETUP 0x2D
#define UHCI_PID_IN 0x69
#define UHCI_PID_OUT 0xE1

#define UHCI_PTR_TERM (1u << 0)
#define UHCI_PTR_QH (1u << 1)
#define UHCI_PTR_VF (1u << 2)

#define USB_REQ_GET_STATUS 0
#define USB_REQ_SET_ADDRESS 5
#define USB_REQ_GET_DESCRIPTOR 6
#define USB_REQ_SET_CONFIGURATION 9
#define USB_DESC_DEVICE 1
#define USB_DESC_CONFIG 2
#define USB_DESC_STRING 3
#define USB_DESC_INTERFACE 4
#define USB_DESC_ENDPOINT 5
#define USB_REQTYPE_IN_STD_DEV 0x80
#define USB_REQTYPE_OUT_STD_DEV 0x00
#define USB_REQTYPE_OUT_CLASS_IFACE 0x21

#define USB_HID_SET_IDLE 0x0A
#define USB_HID_SET_PROTOCOL 0x0B
#define USB_HID_PROTOCOL_BOOT 0
#define USB_HID_PROTOCOL_REPORT 1

typedef struct __attribute__((packed)) usb_desc_device
{
    uint8_t len;
    uint8_t type;
    uint16_t usb_ver;
    uint8_t dev_class;
    uint8_t dev_subclass;
    uint8_t dev_proto;
    uint8_t max_packet0;
    uint16_t vendor;
    uint16_t product;
    uint16_t dev_ver;
    uint8_t manuf_idx;
    uint8_t prod_idx;
    uint8_t serial_idx;
    uint8_t num_configs;
} usb_desc_device_t;

/* 内核 USB 任务入口（USB 控制器初始化 + 枚举 + 轮询） */
void usb_bootstrap(void);

#endif
