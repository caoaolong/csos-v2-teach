#ifndef CSOS_USB_UHCI_H
#define CSOS_USB_UHCI_H

#include <stdint.h>

/* UHCI（USB 1.1）主机控制器驱动：复位启动 + 控制传输引擎 + 中断轮询。
 * 教学简化：单控制器、同步阻塞传输、轮询代替中断、无热插拔处理。
 * 后续 e1000/virtio 与这里无关；USB 内部演进（hub/批量/等时）
 * 在本文件内加，不碰 compositor 与内核其它部分。 */

/* I/O 寄存器偏移（BAR4 基址 + 偏移） */
#define UHCI_USBCMD 0x00
#define UHCI_USBSTS 0x02
#define UHCI_USBINTR 0x04
#define UHCI_FRNUM 0x06
#define UHCI_FLBASEADD 0x08
#define UHCI_SOF 0x0C
#define UHCI_PORTSC1 0x10
#define UHCI_PORTSC2 0x12

/* USBCMD */
#define UHCI_CMD_RS 0x0001      /* Run/Stop：1=跑调度 */
#define UHCI_CMD_HCRESET 0x0002 /* 主机控制器复位（自清） */
#define UHCI_CMD_GRESET 0x0004  /* 全局复位（软件清，需保持 ~50ms） */
#define UHCI_CMD_CF 0x0040      /* 配置标志：置 1 才执行调度 */
#define UHCI_CMD_MAXP 0x0080    /* 64 字节包（全速大包用；置 1 无害） */

/* USBSTS（读） */
#define UHCI_STS_HCHALTED 0x0020 /* 1=控制器停转 */

/* PORTSC（读写混合：bit1/3 写 1 清零，bit0/8 只读，bit2/9 读写） */
#define UHCI_PORT_CONNECT 0x0001 /* 有设备 */
#define UHCI_PORT_CSC 0x0002     /* 连接变化（写 1 清） */
#define UHCI_PORT_ENABLE 0x0004  /* 端口使能 */
#define UHCI_PORT_EN_CHG 0x0008 /* 使能变化（写 1 清） */
#define UHCI_PORT_LSDA 0x0100   /* 低速设备 */
#define UHCI_PORT_RESET 0x0200  /* 复位信令 */

/* TD 控制字（+0x04） */
#define UHCI_TD_SPD (1u << 29)     /* 短包检测 */
#define UHCI_TD_CERR (3u << 27)    /* 错误计数 3 */
#define UHCI_TD_LS (1u << 26)      /* 低速设备 */
#define UHCI_TD_ACTIVE (1u << 23)  /* 1=待执行 */
#define UHCI_TD_STALL (1u << 22)   /* STALL */
#define UHCI_TD_DBUF (1u << 21)    /* 数据缓冲错 */
#define UHCI_TD_BABBLE (1u << 20)  /* Babble */
#define UHCI_TD_NAK (1u << 19)     /* 收到 NAK（正常：暂无数据） */
#define UHCI_TD_CRC (1u << 18)     /* CRC/超时错 */
#define UHCI_TD_BITSTUFF (1u << 17) /* 位填充错 */
#define UHCI_TD_ACTLEN 0x7FFu      /* 实际长度（编码值+1） */
/* 硬错误（NAK 除外：NAK 只表示“暂无数据”，重试即可） */
#define UHCI_TD_ERRBITS                                                    \
    (UHCI_TD_STALL | UHCI_TD_DBUF | UHCI_TD_BABBLE | UHCI_TD_CRC | \
     UHCI_TD_BITSTUFF)

/* TD 令牌字（+0x08） */
#define UHCI_TD_TOGGLE (1u << 19) /* 数据翻转位 */
#define UHCI_TD_MAXLEN_SHIFT 21   /* 最大长度（值-1；0x7FF=零长度包） */
#define UHCI_TD_MAXLEN_MASK 0x7FFu
#define UHCI_TD_EP_SHIFT 15
#define UHCI_TD_DEV_SHIFT 8

/* PID */
#define UHCI_PID_SETUP 0x2D
#define UHCI_PID_IN 0x69
#define UHCI_PID_OUT 0xE1

/* 链接指针（帧条目/QH/垂指针通用格式） */
#define UHCI_PTR_TERM (1u << 0) /* 终止 */
#define UHCI_PTR_QH (1u << 1)   /* 指向 QH（否则指向 TD） */
#define UHCI_PTR_VF (1u << 2)   /* 深度优先：执行完 TD 跟此指针 */

/* USB 标准请求/描述符/方向 */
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

/* HID 类请求/协议 */
#define USB_HID_SET_IDLE 0x0A
#define USB_HID_SET_PROTOCOL 0x0B
#define USB_HID_PROTOCOL_BOOT 0
#define USB_HID_PROTOCOL_REPORT 1

/* USB 设备描述符（18 字节，SETUP data 小端直拷） */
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

#endif /* CSOS_USB_UHCI_H */
