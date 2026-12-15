#include "usb_midi.h"
#include "board.h"
#include <string.h>

/* --------------------------------------------------------------------------
 * Nations N32G452 USB 2.0 FS Device Peripheral (STM32F1-compatible FSDEV)
 *   Register base : 0x40005C00
 *   PMA base      : 0x40006000 (512 B, 16-bit words at 32-bit CPU stride)
 *   D+ pull-up    : 0x40001820 bit 28
 * -------------------------------------------------------------------------- */

#define USB_REG_BASE    0x40005C00UL
#define USB_PMA_BASE    0x40006000UL

#define USB_EP_REG(n)   (*((volatile uint32_t *)(USB_REG_BASE + ((uint32_t)(n) * 4UL))))
#define USB_CNTR        (*((volatile uint32_t *)(USB_REG_BASE + 0x40UL)))
#define USB_ISTR        (*((volatile uint32_t *)(USB_REG_BASE + 0x44UL)))
#define USB_FNR         (*((volatile uint32_t *)(USB_REG_BASE + 0x48UL)))
#define USB_DADDR       (*((volatile uint32_t *)(USB_REG_BASE + 0x4CUL)))
#define USB_BTABLE      (*((volatile uint32_t *)(USB_REG_BASE + 0x50UL)))

/* USB_CNTR bits */
#define CNTR_FRES       (1U << 0)
#define CNTR_PDWN       (1U << 1)
#define CNTR_RESETM     (1U << 10)
#define CNTR_CTRM       (1U << 15)

/* USB_ISTR bits */
#define ISTR_EP_ID_MASK 0x000FU
#define ISTR_DIR        (1U << 4)
#define ISTR_RESET      (1U << 10)
#define ISTR_CTR        (1U << 15)

/* USB_DADDR bits */
#define DADDR_EF        (1U << 7)

/* USB_EPnR bits */
#define EP_EA_MASK      0x000FU
#define EP_STAT_TX_MASK 0x0030U
#define EP_STAT_TX_DIS  0x0000U
#define EP_STAT_TX_STL  0x0010U
#define EP_STAT_TX_NAK  0x0020U
#define EP_STAT_TX_VAL  0x0030U
#define EP_DTOG_TX      0x0040U
#define EP_CTR_TX       0x0080U
#define EP_KIND         0x0100U
#define EP_TYPE_BULK    0x0000U
#define EP_TYPE_CTRL    0x0200U
#define EP_STAT_RX_MASK 0x3000U
#define EP_STAT_RX_DIS  0x0000U
#define EP_STAT_RX_STL  0x1000U
#define EP_STAT_RX_NAK  0x2000U
#define EP_STAT_RX_VAL  0x3000U
#define EP_DTOG_RX      0x4000U
#define EP_CTR_RX       0x8000U
#define EP_SETUP        0x0800U
#define EP_RW_MASK      0x070FU

/* PMA layout (logical byte offsets inside 512-byte PMA) */
#define PMA_BTABLE_ADDR 0x0000U
#define PMA_EP0_TX_ADDR 0x0040U
#define PMA_EP0_RX_ADDR 0x0080U
#define PMA_EP1_TX_ADDR 0x00C0U
#define PMA_EP2_RX_ADDR 0x0100U

#define EP0_MAX_PKT     64U
#define MIDI_MAX_PKT    64U
/* COUNT_RX for 64 bytes: BL_SIZE=1 (32 B blocks), NUM_BLOCK=1 -> (1+1)*32 = 64 B */
#define RX_COUNT_64B    0x8400U

/* PMA BTABLE helpers (each endpoint entry is 4 x 16-bit logical words = 8 PMA bytes = 16 CPU bytes) */
static inline volatile uint32_t *pma_btable_ptr(uint8_t ep, uint8_t field)
{
    return (volatile uint32_t *)(USB_PMA_BASE + (((uint32_t)ep * 8UL + (uint32_t)field * 2UL) * 2UL));
}

static inline void pma_set_tx_addr(uint8_t ep, uint16_t addr)  { *pma_btable_ptr(ep, 0) = addr; }
static inline void pma_set_tx_count(uint8_t ep, uint16_t cnt)  { *pma_btable_ptr(ep, 1) = cnt; }
static inline void pma_set_rx_addr(uint8_t ep, uint16_t addr)  { *pma_btable_ptr(ep, 2) = addr; }
static inline void pma_set_rx_count(uint8_t ep, uint16_t cnt)  { *pma_btable_ptr(ep, 3) = cnt; }
static inline uint16_t pma_get_rx_count(uint8_t ep)            { return (uint16_t)(*pma_btable_ptr(ep, 3) & 0x03FFU); }

static void pma_write(uint16_t pma_addr, const uint8_t *src, uint16_t len)
{
    volatile uint32_t *dst = (volatile uint32_t *)(USB_PMA_BASE + ((uint32_t)pma_addr * 2UL));
    uint16_t words = (uint16_t)((len + 1U) >> 1);
    for (uint16_t i = 0; i < words; i++) {
        uint16_t lo = src[i * 2U];
        uint16_t hi = ((uint16_t)(i * 2U + 1U) < len) ? src[i * 2U + 1U] : 0U;
        dst[i] = (uint32_t)lo | ((uint32_t)hi << 8);
    }
}

static void pma_read(uint16_t pma_addr, uint8_t *dst, uint16_t len)
{
    volatile uint32_t *src = (volatile uint32_t *)(USB_PMA_BASE + ((uint32_t)pma_addr * 2UL));
    uint16_t words = (uint16_t)((len + 1U) >> 1);
    for (uint16_t i = 0; i < words; i++) {
        uint16_t w = (uint16_t)src[i];
        dst[i * 2U] = (uint8_t)(w & 0xFFU);
        if ((uint16_t)(i * 2U + 1U) < len) {
            dst[i * 2U + 1U] = (uint8_t)(w >> 8);
        }
    }
}

static inline void ep_clear_ctr_rx(uint8_t ep)
{
    uint32_t v = USB_EP_REG(ep) & EP_RW_MASK;
    USB_EP_REG(ep) = (v | EP_CTR_TX) & ~EP_CTR_RX;
}

static inline void ep_clear_ctr_tx(uint8_t ep)
{
    uint32_t v = USB_EP_REG(ep) & EP_RW_MASK;
    USB_EP_REG(ep) = (v | EP_CTR_RX) & ~EP_CTR_TX;
}

static inline void ep_set_stat_tx(uint8_t ep, uint16_t stat)
{
    uint32_t cur = USB_EP_REG(ep);
    uint32_t toggle = (cur ^ stat) & EP_STAT_TX_MASK;
    USB_EP_REG(ep) = (cur & EP_RW_MASK) | EP_CTR_RX | EP_CTR_TX | toggle;
}

static inline void ep_set_stat_rx(uint8_t ep, uint16_t stat)
{
    uint32_t cur = USB_EP_REG(ep);
    uint32_t toggle = (cur ^ stat) & EP_STAT_RX_MASK;
    USB_EP_REG(ep) = (cur & EP_RW_MASK) | EP_CTR_RX | EP_CTR_TX | toggle;
}

static void ep_init(uint8_t ep, uint16_t type, uint16_t stat_tx, uint16_t stat_rx)
{
    uint32_t cur = USB_EP_REG(ep);
    /* Clear DTOG_TX and DTOG_RX, set desired STAT_TX/STAT_RX, type, and address */
    uint32_t toggle = (cur & (EP_DTOG_TX | EP_DTOG_RX))
                    | ((cur ^ stat_tx) & EP_STAT_TX_MASK)
                    | ((cur ^ stat_rx) & EP_STAT_RX_MASK);
    USB_EP_REG(ep) = (uint32_t)(type | (ep & EP_EA_MASK)) | toggle;
}

/* --------------------------------------------------------------------------
 * USB 2.0 Audio / MIDIStreaming 1.0 Descriptors
 *   VID = 0x1209 (pid.codes open-source test range), PID = 0xE160
 * -------------------------------------------------------------------------- */

static const uint8_t s_dev_desc[18] = {
    18,         /* bLength */
    0x01,       /* bDescriptorType: DEVICE */
    0x00, 0x02, /* bcdUSB: 2.00 */
    0x00,       /* bDeviceClass: per-interface */
    0x00,       /* bDeviceSubClass */
    0x00,       /* bDeviceProtocol */
    EP0_MAX_PKT,/* bMaxPacketSize0 */
    0x09, 0x12, /* idVendor: 0x1209 */
    0x60, 0xE1, /* idProduct: 0xE160 */
    0x00, 0x01, /* bcdDevice: 1.00 */
    1,          /* iManufacturer */
    2,          /* iProduct */
    3,          /* iSerialNumber */
    1           /* bNumConfigurations */
};

static const uint8_t s_cfg_desc[101] = {
    /* Configuration Descriptor (9) */
    9, 0x02, 101, 0, 2, 1, 0, 0x80, 100, /* 200 mA bus-powered */

    /* Interface 0: Audio Control (9) */
    9, 0x04, 0, 0, 0, 0x01, 0x01, 0x00, 0,
    /* Class-Specific AC Interface Header (9) */
    9, 0x24, 0x01, 0x00, 0x01, 9, 0, 1, 1,

    /* Interface 1: MIDIStreaming (9) */
    9, 0x04, 1, 0, 2, 0x01, 0x03, 0x00, 0,
    /* Class-Specific MS Interface Header (7, total MS CS = 65) */
    7, 0x24, 0x01, 0x00, 0x01, 65, 0,

    /* MIDI IN Jack 1 (Embedded) (6) */
    6, 0x24, 0x02, 0x01, 1, 0,
    /* MIDI IN Jack 2 (External) (6) */
    6, 0x24, 0x02, 0x02, 2, 0,
    /* MIDI OUT Jack 3 (Embedded, src=Jack 2) (9) */
    9, 0x24, 0x03, 0x01, 3, 1, 2, 1, 0,
    /* MIDI OUT Jack 4 (External, src=Jack 1) (9) */
    9, 0x24, 0x03, 0x02, 4, 1, 1, 1, 0,

    /* Bulk OUT Endpoint 0x02 (Host -> EMP16) (9) */
    9, 0x05, 0x02, 0x02, MIDI_MAX_PKT, 0, 0, 0, 0,
    /* CS Bulk OUT Endpoint (5, assoc=Embedded IN Jack 1) */
    5, 0x25, 0x01, 1, 1,

    /* Bulk IN Endpoint 0x81 (EMP16 -> Host) (9) */
    9, 0x05, 0x81, 0x02, MIDI_MAX_PKT, 0, 0, 0, 0,
    /* CS Bulk IN Endpoint (5, assoc=Embedded OUT Jack 3) */
    5, 0x25, 0x01, 1, 3,
};

static const uint8_t s_str_lang[4] = { 4, 0x03, 0x09, 0x04 };
static const uint8_t s_str_mfg[] = {
    26, 0x03,
    'E',0,'M',0,'P',0,'1',0,'6',0,' ',0,'O',0,'p',0,'e',0,'n',0,'F',0,'W',0
};
static const uint8_t s_str_prod[] = {
    36, 0x03,
    'E',0,'M',0,'P',0,'1',0,'6',0,' ',0,'C',0,'u',0,'s',0,'t',0,'o',0,'m',0,' ',0,'M',0,'I',0,'D',0,'I',0
};
static const uint8_t s_str_ser[] = {
    18, 0x03,
    'E',0,'M',0,'P',0,'1',0,'6',0,'-',0,'0',0,'1',0
};

/* --------------------------------------------------------------------------
 * Driver State & MIDI Packet Ring Buffers
 * -------------------------------------------------------------------------- */

#define MIDI_RING_CAP 64U /* power of 2 */

static volatile uint8_t s_configured = 0;
static volatile uint8_t s_pending_addr = 0;

static const uint8_t *s_ep0_tx_ptr = NULL;
static uint16_t s_ep0_tx_rem = 0;
static bool s_ep0_tx_zlp = false;

static uint8_t s_rx_ring[MIDI_RING_CAP][4];
static volatile uint8_t s_rx_head = 0;
static volatile uint8_t s_rx_tail = 0;

static uint8_t s_tx_ring[MIDI_RING_CAP][4];
static volatile uint8_t s_tx_head = 0;
static volatile uint8_t s_tx_tail = 0;
static volatile bool s_tx_busy = false;

static void ep0_send_chunk(void)
{
    uint16_t n = (s_ep0_tx_rem > EP0_MAX_PKT) ? EP0_MAX_PKT : s_ep0_tx_rem;
    if (n > 0U && s_ep0_tx_ptr != NULL) {
        pma_write(PMA_EP0_TX_ADDR, s_ep0_tx_ptr, n);
        s_ep0_tx_ptr += n;
        s_ep0_tx_rem = (uint16_t)(s_ep0_tx_rem - n);
    }
    pma_set_tx_count(0, n);
    ep_set_stat_tx(0, EP_STAT_TX_VAL);
    if (n < EP0_MAX_PKT) {
        s_ep0_tx_zlp = false;
    }
}

static void ep0_start_in(const uint8_t *data, uint16_t len, uint16_t req_len)
{
    uint16_t send_len = (len < req_len) ? len : req_len;
    s_ep0_tx_ptr = data;
    s_ep0_tx_rem = send_len;
    /* Need trailing ZLP if transfer is shorter than host requested AND an exact multiple of 64 */
    s_ep0_tx_zlp = (send_len < req_len) && ((send_len % EP0_MAX_PKT) == 0U);
    ep0_send_chunk();
}

static void ep0_send_zlp(void)
{
    s_ep0_tx_ptr = NULL;
    s_ep0_tx_rem = 0;
    s_ep0_tx_zlp = false;
    pma_set_tx_count(0, 0);
    ep_set_stat_tx(0, EP_STAT_TX_VAL);
}

static void ep0_stall(void)
{
    ep_set_stat_tx(0, EP_STAT_TX_STL);
    ep_set_stat_rx(0, EP_STAT_RX_STL);
}

static void ep1_kick_tx(void)
{
    if (s_tx_busy || s_configured == 0U || s_tx_head == s_tx_tail) {
        return;
    }
    uint8_t buf[MIDI_MAX_PKT];
    uint16_t len = 0;
    while (s_tx_head != s_tx_tail && (len + 4U) <= MIDI_MAX_PKT) {
        memcpy(&buf[len], s_tx_ring[s_tx_tail], 4U);
        s_tx_tail = (uint8_t)((s_tx_tail + 1U) & (MIDI_RING_CAP - 1U));
        len = (uint16_t)(len + 4U);
    }
    if (len > 0U) {
        s_tx_busy = true;
        pma_write(PMA_EP1_TX_ADDR, buf, len);
        pma_set_tx_count(1, len);
        ep_set_stat_tx(1, EP_STAT_TX_VAL);
    }
}

static void handle_setup(void)
{
    uint8_t req[8];
    pma_read(PMA_EP0_RX_ADDR, req, 8);

    uint8_t bmReqType = req[0];
    uint8_t bRequest  = req[1];
    uint16_t wValue   = (uint16_t)req[2] | ((uint16_t)req[3] << 8);
    uint16_t wLength  = (uint16_t)req[6] | ((uint16_t)req[7] << 8);

    static const uint8_t zero2[2] = { 0, 0 };
    static uint8_t cfg_val;

    /* Standard requests (bmReqType bits 6:5 == 0) */
    if ((bmReqType & 0x60U) == 0x00U) {
        switch (bRequest) {
        case 0x00: /* GET_STATUS */
            ep0_start_in(zero2, 2, wLength);
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;

        case 0x01: /* CLEAR_FEATURE */
        case 0x03: /* SET_FEATURE */
            ep0_send_zlp();
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;

        case 0x05: /* SET_ADDRESS */
            s_pending_addr = (uint8_t)(wValue & 0x7FU);
            ep0_send_zlp();
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;

        case 0x06: /* GET_DESCRIPTOR */
        {
            uint8_t dtype = (uint8_t)(wValue >> 8);
            uint8_t didx  = (uint8_t)(wValue & 0xFFU);
            if (dtype == 0x01U) {
                ep0_start_in(s_dev_desc, sizeof(s_dev_desc), wLength);
                ep_set_stat_rx(0, EP_STAT_RX_VAL);
                return;
            }
            if (dtype == 0x02U) {
                ep0_start_in(s_cfg_desc, sizeof(s_cfg_desc), wLength);
                ep_set_stat_rx(0, EP_STAT_RX_VAL);
                return;
            }
            if (dtype == 0x03U) {
                if (didx == 0U) {
                    ep0_start_in(s_str_lang, sizeof(s_str_lang), wLength);
                    ep_set_stat_rx(0, EP_STAT_RX_VAL);
                    return;
                }
                if (didx == 1U) {
                    ep0_start_in(s_str_mfg, sizeof(s_str_mfg), wLength);
                    ep_set_stat_rx(0, EP_STAT_RX_VAL);
                    return;
                }
                if (didx == 2U) {
                    ep0_start_in(s_str_prod, sizeof(s_str_prod), wLength);
                    ep_set_stat_rx(0, EP_STAT_RX_VAL);
                    return;
                }
                if (didx == 3U) {
                    ep0_start_in(s_str_ser, sizeof(s_str_ser), wLength);
                    ep_set_stat_rx(0, EP_STAT_RX_VAL);
                    return;
                }
            }
            ep0_stall();
            return;
        }

        case 0x08: /* GET_CONFIGURATION */
            cfg_val = s_configured;
            ep0_start_in(&cfg_val, 1, wLength);
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;

        case 0x09: /* SET_CONFIGURATION */
            s_configured = (uint8_t)(wValue & 0xFFU);
            s_tx_busy = false;
            if (s_configured != 0U) {
                /* Open EP1 IN (Bulk) and EP2 OUT (Bulk) */
                pma_set_tx_addr(1, PMA_EP1_TX_ADDR);
                pma_set_tx_count(1, 0);
                ep_init(1, EP_TYPE_BULK, EP_STAT_TX_NAK, EP_STAT_RX_DIS);

                pma_set_rx_addr(2, PMA_EP2_RX_ADDR);
                pma_set_rx_count(2, RX_COUNT_64B);
                ep_init(2, EP_TYPE_BULK, EP_STAT_TX_DIS, EP_STAT_RX_VAL);
            }
            ep0_send_zlp();
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;

        case 0x0A: /* GET_INTERFACE */
            ep0_start_in(zero2, 1, wLength);
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;

        case 0x0B: /* SET_INTERFACE */
            ep0_send_zlp();
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;

        default:
            break;
        }
    }

    ep0_stall();
}

static void handle_usb_reset(void)
{
    s_configured   = 0;
    s_pending_addr = 0;
    s_ep0_tx_ptr   = NULL;
    s_ep0_tx_rem   = 0;
    s_ep0_tx_zlp   = false;
    s_tx_busy      = false;

    USB_BTABLE = PMA_BTABLE_ADDR;

    /* EP0 Control */
    pma_set_tx_addr(0, PMA_EP0_TX_ADDR);
    pma_set_tx_count(0, 0);
    pma_set_rx_addr(0, PMA_EP0_RX_ADDR);
    pma_set_rx_count(0, RX_COUNT_64B);
    ep_init(0, EP_TYPE_CTRL, EP_STAT_TX_NAK, EP_STAT_RX_VAL);

    /* Disable EP1/EP2 until SET_CONFIGURATION */
    ep_init(1, EP_TYPE_BULK, EP_STAT_TX_DIS, EP_STAT_RX_DIS);
    ep_init(2, EP_TYPE_BULK, EP_STAT_TX_DIS, EP_STAT_RX_DIS);

    USB_DADDR = DADDR_EF;
}

void USB_LP_CAN1_RX0_IRQHandler(void)
{
    uint32_t istr = USB_ISTR;

    if ((istr & ISTR_RESET) != 0U) {
        USB_ISTR = ~ISTR_RESET;
        handle_usb_reset();
    }

    while ((USB_ISTR & ISTR_CTR) != 0U) {
        uint32_t cur_istr = USB_ISTR;
        uint8_t ep = (uint8_t)(cur_istr & ISTR_EP_ID_MASK);
        uint32_t ep_val = USB_EP_REG(ep);

        if (ep == 0U) {
            if ((ep_val & EP_CTR_RX) != 0U) {
                bool is_setup = ((ep_val & EP_SETUP) != 0U);
                ep_clear_ctr_rx(0);
                if (is_setup) {
                    handle_setup();
                } else {
                    /* Status OUT or data OUT on EP0: re-arm RX */
                    pma_set_rx_count(0, RX_COUNT_64B);
                    ep_set_stat_rx(0, EP_STAT_RX_VAL);
                }
            }
            if ((ep_val & EP_CTR_TX) != 0U) {
                ep_clear_ctr_tx(0);
                if (s_pending_addr != 0U) {
                    USB_DADDR = DADDR_EF | s_pending_addr;
                    s_pending_addr = 0;
                } else if (s_ep0_tx_rem > 0U || s_ep0_tx_zlp) {
                    ep0_send_chunk();
                }
            }
        } else if (ep == 1U) {
            /* Bulk IN complete */
            if ((ep_val & EP_CTR_TX) != 0U) {
                ep_clear_ctr_tx(1);
                s_tx_busy = false;
                ep1_kick_tx();
            }
        } else if (ep == 2U) {
            /* Bulk OUT received (4-byte USB-MIDI Event Packets) */
            if ((ep_val & EP_CTR_RX) != 0U) {
                uint16_t cnt = pma_get_rx_count(2);
                uint8_t buf[MIDI_MAX_PKT];
                if (cnt > MIDI_MAX_PKT) {
                    cnt = MIDI_MAX_PKT;
                }
                if (cnt > 0U) {
                    pma_read(PMA_EP2_RX_ADDR, buf, cnt);
                }
                ep_clear_ctr_rx(2);
                pma_set_rx_count(2, RX_COUNT_64B);
                ep_set_stat_rx(2, EP_STAT_RX_VAL);

                for (uint16_t off = 0; (off + 4U) <= cnt; off = (uint16_t)(off + 4U)) {
                    uint8_t next = (uint8_t)((s_rx_head + 1U) & (MIDI_RING_CAP - 1U));
                    if (next != s_rx_tail) {
                        memcpy(s_rx_ring[s_rx_head], &buf[off], 4U);
                        s_rx_head = next;
                    }
                }
            }
        } else {
            if ((ep_val & EP_CTR_RX) != 0U) {
                ep_clear_ctr_rx(ep);
            }
            if ((ep_val & EP_CTR_TX) != 0U) {
                ep_clear_ctr_tx(ep);
            }
        }
    }
}

void usb_midi_init(void)
{
    /* Detach D+ pull-up cleanly so host re-enumerates after reset */
    N32_USB_DP_CTRL &= ~N32_USB_DP_PULLUP;

    /* PA11/PA12 = ANALOG for USB PHY */
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPAEN;
    gpio_config_pin(GPIOA, 11, GPIO_CFG_ANALOG);
    gpio_config_pin(GPIOA, 12, GPIO_CFG_ANALOG);

    /* USB clock = PLL (144 MHz) / 3 = 48 MHz (RCC_CFG.USBPRES = 0b11) */
    RCC->CFG = (RCC->CFG & ~(0x3UL << 22)) | (0x3UL << 22);
    RCC->APB1PCLKEN |= RCC_APB1PCLKEN_USBEN;

    /* Power up USB analog transceiver */
    USB_CNTR = CNTR_FRES | CNTR_PDWN;
    delay_ms(20);
    USB_CNTR = CNTR_FRES;
    delay_ms(2);
    USB_CNTR = 0;
    USB_ISTR = 0;

    /* Enable CTR and RESET interrupts */
    USB_CNTR = CNTR_CTRM | CNTR_RESETM;

    NVIC_SetPriority(USB_LP_CAN1_RX0_IRQn, 2);
    NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);

    /* Assert internal 1.5k D+ pull-up to signal Full-Speed attach to host */
    N32_USB_DP_CTRL |= N32_USB_DP_PULLUP;
}

bool usb_midi_configured(void)
{
    return s_configured != 0U;
}

bool usb_midi_read_packet(uint8_t pkt[4])
{
    if (s_rx_head == s_rx_tail) {
        return false;
    }
    memcpy(pkt, s_rx_ring[s_rx_tail], 4U);
    s_rx_tail = (uint8_t)((s_rx_tail + 1U) & (MIDI_RING_CAP - 1U));
    return true;
}

bool usb_midi_send_packet(const uint8_t pkt[4])
{
    if (s_configured == 0U) {
        return false;
    }
    __disable_irq();
    uint8_t next = (uint8_t)((s_tx_head + 1U) & (MIDI_RING_CAP - 1U));
    if (next == s_tx_tail) {
        __enable_irq();
        return false;
    }
    memcpy(s_tx_ring[s_tx_head], pkt, 4U);
    s_tx_head = next;
    ep1_kick_tx();
    __enable_irq();
    return true;
}

bool usb_midi_send_msg3(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint8_t cin = (uint8_t)((status >> 4) & 0x0FU);
    uint8_t pkt[4] = { cin, status, (uint8_t)(d1 & 0x7FU), (uint8_t)(d2 & 0x7FU) };
    return usb_midi_send_packet(pkt);
}

bool usb_midi_send_sysex(const uint8_t *data, uint16_t len)
{
    if (s_configured == 0U || len < 2U) {
        return false;
    }
    uint16_t pos = 0;
    while (pos < len) {
        uint16_t rem = (uint16_t)(len - pos);
        uint8_t pkt[4] = { 0, 0, 0, 0 };
        if (rem > 3U) {
            pkt[0] = 0x04U; /* SysEx start / continue (3 bytes) */
            pkt[1] = data[pos];
            pkt[2] = data[pos + 1U];
            pkt[3] = data[pos + 2U];
            pos = (uint16_t)(pos + 3U);
        } else {
            pkt[0] = (uint8_t)(0x04U + rem); /* 1->0x05, 2->0x06, 3->0x07 */
            for (uint16_t i = 0; i < rem; i++) {
                pkt[1U + i] = data[pos + i];
            }
            pos = len;
        }
        if (!usb_midi_send_packet(pkt)) {
            return false;
        }
    }
    return true;
}
