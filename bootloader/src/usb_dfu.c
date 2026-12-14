#include "usb_dfu.h"
#include "emp16_boot.h"
#include "flash_ops.h"
#include "n32g45x.h"
#include <string.h>

/* --------------------------------------------------------------------------
 * Nations N32G452 USB 2.0 FS Device Peripheral (EP0-only USB DFU 1.1)
 * -------------------------------------------------------------------------- */

#define USB_REG_BASE      0x40005C00UL
#define USB_PMA_BASE      0x40006000UL
#define N32_USB_DP_CTRL   (*((volatile uint32_t *)0x40001820UL))
#define N32_USB_DP_PULLUP (1UL << 28)

#define USB_EP_REG(n)     (*((volatile uint32_t *)(USB_REG_BASE + ((uint32_t)(n) * 4UL))))
#define USB_CNTR          (*((volatile uint32_t *)(USB_REG_BASE + 0x40UL)))
#define USB_ISTR          (*((volatile uint32_t *)(USB_REG_BASE + 0x44UL)))
#define USB_DADDR         (*((volatile uint32_t *)(USB_REG_BASE + 0x4CUL)))
#define USB_BTABLE        (*((volatile uint32_t *)(USB_REG_BASE + 0x50UL)))

#define CNTR_FRES         (1U << 0)
#define CNTR_PDWN         (1U << 1)
#define CNTR_RESETM       (1U << 10)
#define CNTR_CTRM         (1U << 15)

#define ISTR_EP_ID_MASK   0x000FU
#define ISTR_RESET        (1U << 10)
#define ISTR_CTR          (1U << 15)
#define DADDR_EF          (1U << 7)

#define EP_EA_MASK        0x000FU
#define EP_STAT_TX_MASK   0x0030U
#define EP_STAT_TX_STL    0x0010U
#define EP_STAT_TX_NAK    0x0020U
#define EP_STAT_TX_VAL    0x0030U
#define EP_DTOG_TX        0x0040U
#define EP_CTR_TX         0x0080U
#define EP_TYPE_CTRL      0x0200U
#define EP_SETUP          0x0800U
#define EP_STAT_RX_MASK   0x3000U
#define EP_STAT_RX_STL    0x1000U
#define EP_STAT_RX_NAK    0x2000U
#define EP_STAT_RX_VAL    0x3000U
#define EP_DTOG_RX        0x4000U
#define EP_CTR_RX         0x8000U
#define EP_RW_MASK        0x070FU

#define PMA_BTABLE_ADDR   0x0000U
#define PMA_EP0_TX_ADDR   0x0040U
#define PMA_EP0_RX_ADDR   0x0080U
#define EP0_MAX_PKT       64U
#define RX_COUNT_64B      0x8400U

/* DFU 1.1 requests */
#define DFU_DETACH        0x00U
#define DFU_DNLOAD        0x01U
#define DFU_UPLOAD        0x02U
#define DFU_GETSTATUS     0x03U
#define DFU_CLRSTATUS     0x04U
#define DFU_GETSTATE      0x05U
#define DFU_ABORT         0x06U

/* DFU 1.1 states */
#define DFU_STATE_IDLE          2U
#define DFU_STATE_DNLOAD_SYNC   3U
#define DFU_STATE_DNBUSY        4U
#define DFU_STATE_DNLOAD_IDLE   5U
#define DFU_STATE_MANIFEST_SYNC 6U
#define DFU_STATE_MANIFEST      7U
#define DFU_STATE_MANIFEST_WAIT 8U
#define DFU_STATE_UPLOAD_IDLE   9U
#define DFU_STATE_ERROR         10U

/* DFU 1.1 status codes */
#define DFU_STATUS_OK           0x00U
#define DFU_STATUS_ERR_WRITE    0x03U
#define DFU_STATUS_ERR_ADDRESS  0x08U
#define DFU_STATUS_ERR_STALLEDPKT 0x0FU

#define MSFT_VENDOR_CODE        0x20U

extern void boot_delay_ms(uint32_t ms);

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

/* --------------------------------------------------------------------------
 * USB DFU 1.1 Descriptors + Microsoft OS 1.0 WCID (driverless WinUSB)
 * -------------------------------------------------------------------------- */

static const uint8_t s_dev_desc[18] = {
    18, 0x01,
    0x00, 0x02, /* bcdUSB: 2.00 */
    0x00, 0x00, 0x00,
    EP0_MAX_PKT,
    0x09, 0x12, /* idVendor:  0x1209 */
    0x6F, 0xE1, /* idProduct: 0xE16F (EMP16 DFU Bootloader) */
    0x00, 0x01, /* bcdDevice: 1.00 */
    1, 2, 3,    /* iManufacturer, iProduct, iSerialNumber */
    1
};

static const uint8_t s_cfg_desc[27] = {
    /* Configuration Descriptor (9) */
    9, 0x02, 27, 0, 1, 1, 0, 0x80, 100,

    /* Interface 0: DFU Mode (9) */
    9, 0x04, 0, 0, 0, 0xFE, 0x01, 0x02, 4,

    /* DFU Functional Descriptor (9):
     * bmAttributes = 0x03 (bitCanDnload | bitCanUpload; resets on manifestation)
     * wDetachTimeout = 255 ms
     * wTransferSize = 2048 (0x0800 = 1 N32G452 Flash page)
     * bcdDFUVersion = 1.10 (0x0110)
     */
    9, 0x21, 0x03, 0xFF, 0x00, 0x00, 0x08, 0x10, 0x01
};

static const uint8_t s_str_lang[4] = { 4, 0x03, 0x09, 0x04 };
static const uint8_t s_str_mfg[] = {
    26, 0x03,
    'E',0,'M',0,'P',0,'1',0,'6',0,' ',0,'O',0,'p',0,'e',0,'n',0,'F',0,'W',0
};
static const uint8_t s_str_prod[] = {
    42, 0x03,
    'E',0,'M',0,'P',0,'1',0,'6',0,' ',0,'D',0,'F',0,'U',0,' ',0,
    'B',0,'o',0,'o',0,'t',0,'l',0,'o',0,'a',0,'d',0,'e',0,'r',0
};
static const uint8_t s_str_ser[] = {
    20, 0x03,
    'E',0,'M',0,'P',0,'1',0,'6',0,'-',0,'D',0,'F',0,'U',0
};
static const uint8_t s_str_alt0[] = {
    46, 0x03,
    'A',0,'p',0,'p',0,' ',0,'F',0,'l',0,'a',0,'s',0,'h',0,' ',0,
    '(',0,'0',0,'x',0,'0',0,'8',0,'0',0,'0',0,'4',0,'0',0,'0',0,'0',0,')',0
};

/* Microsoft OS 1.0 String Descriptor (index 0xEE) */
static const uint8_t s_str_msft[18] = {
    18, 0x03,
    'M',0,'S',0,'F',0,'T',0,'1',0,'0',0,'0',0,
    MSFT_VENDOR_CODE, 0x00
};

/* Microsoft Extended Compat ID Feature Descriptor (binds WINUSB to Interface 0) */
static const uint8_t s_msft_compat_id[40] = {
    40, 0, 0, 0,          /* dwLength = 40 */
    0x00, 0x01,           /* bcdVersion = 1.00 */
    0x04, 0x00,           /* wIndex = 0x0004 (Extended Compat ID) */
    1,                    /* bCount = 1 function */
    0, 0, 0, 0, 0, 0, 0,  /* Reserved (7) */
    0,                    /* bFirstInterfaceNumber = 0 */
    1,                    /* Reserved = 1 */
    'W','I','N','U','S','B',0,0, /* compatibleID */
    0, 0, 0, 0, 0, 0, 0, 0,      /* subCompatibleID */
    0, 0, 0, 0, 0, 0             /* Reserved (6) */
};

/* --------------------------------------------------------------------------
 * EP0 & DFU State
 * -------------------------------------------------------------------------- */

static volatile uint8_t s_configured = 0;
static volatile uint8_t s_pending_addr = 0;

static const uint8_t *s_ep0_tx_ptr = NULL;
static uint16_t s_ep0_tx_rem = 0;
static bool s_ep0_tx_zlp = false;

static uint8_t s_page_buf[EMP16_FLASH_PAGE_SIZE];
static uint16_t s_ep0_rx_len = 0;
static uint16_t s_ep0_rx_pos = 0;
static uint16_t s_rx_block   = 0;

static volatile uint8_t s_dfu_state  = DFU_STATE_IDLE;
static volatile uint8_t s_dfu_status = DFU_STATUS_OK;

static volatile uint16_t s_write_block = 0;
static volatile uint16_t s_write_len   = 0;
static volatile bool s_arm_write_after_tx  = false;
static volatile bool s_exec_write_now      = false;
static volatile bool s_arm_reboot_after_tx = false;
static volatile bool s_exec_reboot_now     = false;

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

static void handle_dfu_request(uint8_t bRequest, uint16_t wValue, uint16_t wLength)
{
    static uint8_t status_resp[6];
    static uint8_t state_resp;

    switch (bRequest) {
    case DFU_DETACH:
        ep0_send_zlp();
        ep_set_stat_rx(0, EP_STAT_RX_VAL);
        return;

    case DFU_DNLOAD:
        if (wLength == 0U) {
            /* End of download -> manifest */
            s_dfu_state  = DFU_STATE_MANIFEST_SYNC;
            s_dfu_status = DFU_STATUS_OK;
            ep0_send_zlp();
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;
        }
        if (wLength > EMP16_FLASH_PAGE_SIZE) {
            s_dfu_status = DFU_STATUS_ERR_STALLEDPKT;
            s_dfu_state  = DFU_STATE_ERROR;
            ep0_stall();
            return;
        }
        {
            uint32_t addr = EMP16_APP_BASE + ((uint32_t)wValue * EMP16_FLASH_PAGE_SIZE);
            if ((addr + EMP16_FLASH_PAGE_SIZE) > EMP16_APP_END) {
                s_dfu_status = DFU_STATUS_ERR_ADDRESS;
                s_dfu_state  = DFU_STATE_ERROR;
                ep0_stall();
                return;
            }
        }
        /* Receive wLength bytes over EP0 OUT DATA packets */
        s_rx_block   = wValue;
        s_ep0_rx_len = wLength;
        s_ep0_rx_pos = 0;
        pma_set_rx_count(0, RX_COUNT_64B);
        ep_set_stat_rx(0, EP_STAT_RX_VAL);
        return;

    case DFU_UPLOAD:
    {
        uint32_t addr = EMP16_APP_BASE + ((uint32_t)wValue * EMP16_FLASH_PAGE_SIZE);
        if (addr >= EMP16_APP_END) {
            /* Signal end of upload with ZLP */
            s_dfu_state = DFU_STATE_IDLE;
            ep0_send_zlp();
            ep_set_stat_rx(0, EP_STAT_RX_VAL);
            return;
        }
        uint32_t avail = EMP16_APP_END - addr;
        uint16_t send_len = (wLength < avail) ? wLength : (uint16_t)avail;
        s_dfu_state = DFU_STATE_UPLOAD_IDLE;
        ep0_start_in((const uint8_t *)addr, send_len, wLength);
        ep_set_stat_rx(0, EP_STAT_RX_VAL);
        return;
    }

    case DFU_GETSTATUS:
    {
        uint32_t poll_ms = 0;
        if (s_dfu_state == DFU_STATE_DNLOAD_SYNC) {
            s_dfu_state = DFU_STATE_DNBUSY;
            poll_ms = 40U;
            s_arm_write_after_tx = true;
        } else if (s_dfu_state == DFU_STATE_DNBUSY) {
            poll_ms = 20U;
        } else if (s_dfu_state == DFU_STATE_MANIFEST_SYNC) {
            s_dfu_state = DFU_STATE_MANIFEST_WAIT;
            poll_ms = 10U;
            s_arm_reboot_after_tx = true;
        }
        status_resp[0] = s_dfu_status;
        status_resp[1] = (uint8_t)(poll_ms & 0xFFU);
        status_resp[2] = (uint8_t)((poll_ms >> 8) & 0xFFU);
        status_resp[3] = (uint8_t)((poll_ms >> 16) & 0xFFU);
        status_resp[4] = s_dfu_state;
        status_resp[5] = 0;
        ep0_start_in(status_resp, 6, wLength);
        ep_set_stat_rx(0, EP_STAT_RX_VAL);
        return;
    }

    case DFU_CLRSTATUS:
        s_dfu_status = DFU_STATUS_OK;
        s_dfu_state  = DFU_STATE_IDLE;
        ep0_send_zlp();
        ep_set_stat_rx(0, EP_STAT_RX_VAL);
        return;

    case DFU_GETSTATE:
        state_resp = s_dfu_state;
        ep0_start_in(&state_resp, 1, wLength);
        ep_set_stat_rx(0, EP_STAT_RX_VAL);
        return;

    case DFU_ABORT:
        s_ep0_rx_len = 0;
        s_ep0_rx_pos = 0;
        s_dfu_status = DFU_STATUS_OK;
        s_dfu_state  = DFU_STATE_IDLE;
        ep0_send_zlp();
        ep_set_stat_rx(0, EP_STAT_RX_VAL);
        return;

    default:
        ep0_stall();
        return;
    }
}

static void handle_setup(void)
{
    uint8_t req[8];
    pma_read(PMA_EP0_RX_ADDR, req, 8);

    uint8_t bmReqType = req[0];
    uint8_t bRequest  = req[1];
    uint16_t wValue   = (uint16_t)req[2] | ((uint16_t)req[3] << 8);
    uint16_t wIndex   = (uint16_t)req[4] | ((uint16_t)req[5] << 8);
    uint16_t wLength  = (uint16_t)req[6] | ((uint16_t)req[7] << 8);

    static const uint8_t zero2[2] = { 0, 0 };
    static uint8_t cfg_val;

    /* Reset any interrupted OUT phase */
    s_ep0_rx_len = 0;
    s_ep0_rx_pos = 0;

    uint8_t req_type = bmReqType & 0x60U;

    /* Class-specific DFU request */
    if (req_type == 0x20U) {
        handle_dfu_request(bRequest, wValue, wLength);
        return;
    }

    /* Vendor request: Microsoft OS 1.0 Extended Compat ID */
    if (req_type == 0x40U && bRequest == MSFT_VENDOR_CODE && wIndex == 0x0004U) {
        ep0_start_in(s_msft_compat_id, sizeof(s_msft_compat_id), wLength);
        ep_set_stat_rx(0, EP_STAT_RX_VAL);
        return;
    }

    /* Standard USB requests */
    if (req_type == 0x00U) {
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
                if (didx == 0U)    { ep0_start_in(s_str_lang, sizeof(s_str_lang), wLength); ep_set_stat_rx(0, EP_STAT_RX_VAL); return; }
                if (didx == 1U)    { ep0_start_in(s_str_mfg,  sizeof(s_str_mfg),  wLength); ep_set_stat_rx(0, EP_STAT_RX_VAL); return; }
                if (didx == 2U)    { ep0_start_in(s_str_prod, sizeof(s_str_prod), wLength); ep_set_stat_rx(0, EP_STAT_RX_VAL); return; }
                if (didx == 3U)    { ep0_start_in(s_str_ser,  sizeof(s_str_ser),  wLength); ep_set_stat_rx(0, EP_STAT_RX_VAL); return; }
                if (didx == 4U)    { ep0_start_in(s_str_alt0, sizeof(s_str_alt0), wLength); ep_set_stat_rx(0, EP_STAT_RX_VAL); return; }
                if (didx == 0xEEU) { ep0_start_in(s_str_msft, sizeof(s_str_msft), wLength); ep_set_stat_rx(0, EP_STAT_RX_VAL); return; }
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
    s_configured          = 0;
    s_pending_addr        = 0;
    s_ep0_tx_ptr          = NULL;
    s_ep0_tx_rem          = 0;
    s_ep0_tx_zlp          = false;
    s_ep0_rx_len          = 0;
    s_ep0_rx_pos          = 0;
    s_dfu_state           = DFU_STATE_IDLE;
    s_dfu_status          = DFU_STATUS_OK;
    s_arm_write_after_tx  = false;
    s_exec_write_now      = false;
    s_arm_reboot_after_tx = false;
    s_exec_reboot_now     = false;

    USB_BTABLE = PMA_BTABLE_ADDR;
    pma_set_tx_addr(0, PMA_EP0_TX_ADDR);
    pma_set_tx_count(0, 0);
    pma_set_rx_addr(0, PMA_EP0_RX_ADDR);
    pma_set_rx_count(0, RX_COUNT_64B);

    uint32_t cur = USB_EP_REG(0);
    uint32_t toggle = (cur & (EP_DTOG_TX | EP_DTOG_RX))
                    | ((cur ^ EP_STAT_TX_NAK) & EP_STAT_TX_MASK)
                    | ((cur ^ EP_STAT_RX_VAL) & EP_STAT_RX_MASK);
    USB_EP_REG(0) = EP_TYPE_CTRL | toggle;

    USB_DADDR = DADDR_EF;
}

void USB_LP_CAN1_RX0_IRQHandler(void)
{
    if ((USB_ISTR & ISTR_RESET) != 0U) {
        USB_ISTR = ~ISTR_RESET;
        if (s_dfu_state == DFU_STATE_MANIFEST_WAIT) {
            /* Host issued USB bus reset after dfuMANIFEST-WAIT-RESET -> boot new app */
            N32_USB_DP_CTRL &= ~N32_USB_DP_PULLUP;
            NVIC_SystemReset();
        }
        handle_usb_reset();
    }

    while ((USB_ISTR & ISTR_CTR) != 0U) {
        uint8_t ep = (uint8_t)(USB_ISTR & ISTR_EP_ID_MASK);
        uint32_t ep_val = USB_EP_REG(ep);

        if (ep != 0U) {
            if ((ep_val & EP_CTR_RX) != 0U) ep_clear_ctr_rx(ep);
            if ((ep_val & EP_CTR_TX) != 0U) ep_clear_ctr_tx(ep);
            continue;
        }

        if ((ep_val & EP_CTR_RX) != 0U) {
            bool is_setup = ((ep_val & EP_SETUP) != 0U);
            uint16_t cnt = pma_get_rx_count(0);
            ep_clear_ctr_rx(0);

            if (is_setup) {
                handle_setup();
            } else if (s_ep0_rx_len > 0U) {
                /* Multi-packet DFU_DNLOAD OUT payload */
                uint16_t rem = (uint16_t)(s_ep0_rx_len - s_ep0_rx_pos);
                uint16_t take = (cnt < rem) ? cnt : rem;
                if (take > 0U) {
                    pma_read(PMA_EP0_RX_ADDR, &s_page_buf[s_ep0_rx_pos], take);
                    s_ep0_rx_pos = (uint16_t)(s_ep0_rx_pos + take);
                }
                if (s_ep0_rx_pos >= s_ep0_rx_len) {
                    s_write_block = s_rx_block;
                    s_write_len   = s_ep0_rx_len;
                    s_ep0_rx_len  = 0;
                    s_ep0_rx_pos  = 0;
                    s_dfu_state   = DFU_STATE_DNLOAD_SYNC;
                    s_dfu_status  = DFU_STATUS_OK;
                    /* Complete DFU_DNLOAD status stage */
                    ep0_send_zlp();
                    pma_set_rx_count(0, RX_COUNT_64B);
                    ep_set_stat_rx(0, EP_STAT_RX_VAL);
                } else {
                    pma_set_rx_count(0, RX_COUNT_64B);
                    ep_set_stat_rx(0, EP_STAT_RX_VAL);
                }
            } else {
                /* Status OUT ZLP after an IN control transfer */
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
            } else {
                if (s_arm_write_after_tx) {
                    s_arm_write_after_tx = false;
                    s_exec_write_now = true;
                }
                if (s_arm_reboot_after_tx) {
                    s_arm_reboot_after_tx = false;
                    s_exec_reboot_now = true;
                }
            }
        }
    }
}

void usb_dfu_init(void)
{
    /* Detach D+ pull-up cleanly */
    N32_USB_DP_CTRL &= ~N32_USB_DP_PULLUP;

    /* PA11/PA12 = ANALOG for USB PHY */
    RCC->APB2PCLKEN |= RCC_APB2PCLKEN_IOPAEN;
    GPIOA->PH_CFG &= ~((0xFUL << 12) | (0xFUL << 16));

    /* USB clock = 144 MHz / 3 = 48 MHz */
    RCC->CFG = (RCC->CFG & ~(0x3UL << 22)) | (0x3UL << 22);
    RCC->APB1PCLKEN |= RCC_APB1PCLKEN_USBEN;

    USB_CNTR = CNTR_FRES | CNTR_PDWN;
    boot_delay_ms(20);
    USB_CNTR = CNTR_FRES;
    boot_delay_ms(2);
    USB_CNTR = 0;
    USB_ISTR = 0;
    USB_CNTR = CNTR_CTRM | CNTR_RESETM;

    NVIC_SetPriority(USB_LP_CAN1_RX0_IRQn, 2);
    NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);

    /* Attach D+ 1.5k pull-up */
    N32_USB_DP_CTRL |= N32_USB_DP_PULLUP;
}

bool usb_dfu_poll(void)
{
    if (s_exec_write_now) {
        s_exec_write_now = false;
        uint32_t addr = EMP16_APP_BASE + ((uint32_t)s_write_block * EMP16_FLASH_PAGE_SIZE);
        bool ok = boot_flash_write_page(addr, s_page_buf, s_write_len);
        if (ok) {
            s_dfu_status = DFU_STATUS_OK;
            s_dfu_state  = DFU_STATE_DNLOAD_IDLE;
        } else {
            s_dfu_status = DFU_STATUS_ERR_WRITE;
            s_dfu_state  = DFU_STATE_ERROR;
        }
        return true;
    }

    if (s_exec_reboot_now) {
        s_exec_reboot_now = false;
        /* Give dfu-util time to issue USB bus reset (handled in ISR); fallback reset after 300 ms */
        boot_delay_ms(300);
        N32_USB_DP_CTRL &= ~N32_USB_DP_PULLUP;
        boot_delay_ms(20);
        NVIC_SystemReset();
    }

    return (s_dfu_state == DFU_STATE_DNLOAD_SYNC || s_dfu_state == DFU_STATE_DNBUSY || s_dfu_state == DFU_STATE_DNLOAD_IDLE);
}
