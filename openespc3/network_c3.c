#include "network_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

#define WIFI_MAC_BASE_ADDR        0x60033000u
#define WIFI_MAC_ADDR_LOW_REG     REG32(WIFI_MAC_BASE_ADDR + 0x0000u)
#define WIFI_MAC_ADDR_HIGH_REG    REG32(WIFI_MAC_BASE_ADDR + 0x0004u)
#define WIFI_MAC_RX_CTRL_REG      REG32(WIFI_MAC_BASE_ADDR + 0x0084u)
#define WIFI_MAC_RX_DMA_ADDR_REG  REG32(WIFI_MAC_BASE_ADDR + 0x0088u)
#define WIFI_MAC_IRQ_ST_REG       REG32(WIFI_MAC_BASE_ADDR + 0x0C3Cu)
#define WIFI_MAC_IRQ_CLR_REG      REG32(WIFI_MAC_BASE_ADDR + 0x0C40u)
#define WIFI_MAC_PWR_CTRL_REG     REG32(WIFI_MAC_BASE_ADDR + 0x0CA0u)
#define WIFI_MAC_TX_CLR_REG       REG32(WIFI_MAC_BASE_ADDR + 0x0CACu)
#define WIFI_MAC_TX_DMA_TRIG_REG  REG32(WIFI_MAC_BASE_ADDR + 0x0D08u)

#define WIFI_RX_ENABLE_BIT        (1u << 31)
#define WIFI_PWR_UP_BIT           (1u << 0)

#define HCI_RING_CAP              16u
#define HCI_RING_MASK             (HCI_RING_CAP - 1u)

typedef enum {
    HCI_PARSE_TYPE = 0,
    HCI_PARSE_HDR_0,
    HCI_PARSE_HDR_1,
    HCI_PARSE_HDR_2,
    HCI_PARSE_PAYLOAD
} hci_parse_state_t;

static uint8_t s_mac[NET_C3_MAC_LEN];
static net_wifi_state_t s_wifi_state = NET_WIFI_STATE_DOWN;
static net_c3_backends_t s_backends;

/* Outbound HCI TX ring (host -> controller transport) */
static net_hci_frame_t s_hci_tx_q[HCI_RING_CAP];
static volatile uint32_t s_hci_tx_head = 0u;
static volatile uint32_t s_hci_tx_tail = 0u;

/* Inbound HCI Event ring (controller -> host consumer) */
static net_hci_frame_t s_hci_evt_q[HCI_RING_CAP];
static volatile uint32_t s_hci_evt_head = 0u;
static volatile uint32_t s_hci_evt_tail = 0u;

/* Streaming H4 byte parser state */
static hci_parse_state_t s_rx_state = HCI_PARSE_TYPE;
static net_hci_frame_t   s_rx_acc;
static uint8_t           s_rx_idx = 0u;

static bool ring_push(net_hci_frame_t *q,
                      volatile uint32_t *head,
                      volatile uint32_t *tail,
                      const net_hci_frame_t *item) {
    uint32_t next = (*head + 1u) & HCI_RING_MASK;
    if (next == *tail) {
        return false;
    }
    q[*head] = *item;
    *head = next;
    return true;
}

static bool ring_pop(const net_hci_frame_t *q,
                     volatile uint32_t *head,
                     volatile uint32_t *tail,
                     net_hci_frame_t *out) {
    if (*head == *tail || out == 0) {
        return false;
    }
    *out = q[*tail];
    *tail = (*tail + 1u) & HCI_RING_MASK;
    return true;
}

static void write_mac_regs(const uint8_t mac[NET_C3_MAC_LEN]) {
    uint32_t low = ((uint32_t)mac[0])
                 | ((uint32_t)mac[1] << 8)
                 | ((uint32_t)mac[2] << 16)
                 | ((uint32_t)mac[3] << 24);
    uint32_t high = ((uint32_t)mac[4])
                  | ((uint32_t)mac[5] << 8);

    WIFI_MAC_ADDR_LOW_REG  = low;
    WIFI_MAC_ADDR_HIGH_REG = high;
}

void net_c3_wifi_set_mac(const uint8_t mac[NET_C3_MAC_LEN]) {
    if (mac == 0) {
        return;
    }
    for (size_t i = 0u; i < NET_C3_MAC_LEN; i++) {
        s_mac[i] = mac[i];
    }
    write_mac_regs(s_mac);
}

void net_c3_wifi_get_mac(uint8_t out_mac[NET_C3_MAC_LEN]) {
    if (out_mac == 0) {
        return;
    }
    for (size_t i = 0u; i < NET_C3_MAC_LEN; i++) {
        out_mac[i] = s_mac[i];
    }
}

void net_c3_wifi_set_power(bool powered_up) {
    uint32_t pwr = WIFI_MAC_PWR_CTRL_REG;
    if (powered_up) {
        pwr |= WIFI_PWR_UP_BIT;
        if (s_wifi_state == NET_WIFI_STATE_DOWN) {
            s_wifi_state = NET_WIFI_STATE_STANDBY;
        }
    } else {
        pwr &= ~WIFI_PWR_UP_BIT;
        s_wifi_state = NET_WIFI_STATE_DOWN;
    }
    WIFI_MAC_PWR_CTRL_REG = pwr;
}

void net_c3_wifi_set_rx_dma(const net_wifi_dma_desc_t *rx_ring_head, bool enable) {
    WIFI_MAC_RX_DMA_ADDR_REG = (uint32_t)(uintptr_t)rx_ring_head;
    uint32_t ctrl = WIFI_MAC_RX_CTRL_REG;
    if (enable && rx_ring_head != 0) {
        ctrl |= WIFI_RX_ENABLE_BIT;
    } else {
        ctrl &= ~WIFI_RX_ENABLE_BIT;
    }
    WIFI_MAC_RX_CTRL_REG = ctrl;
}

int net_c3_wifi_send_desc(const net_wifi_dma_desc_t *tx_desc) {
    if (tx_desc == 0 || tx_desc->len == 0u) {
        return -1;
    }
    if (s_backends.wifi_tx_fn != 0) {
        return s_backends.wifi_tx_fn(tx_desc, s_backends.wifi_tx_arg);
    }
    WIFI_MAC_TX_CLR_REG = 1u;
    WIFI_MAC_TX_DMA_TRIG_REG = (uint32_t)(uintptr_t)tx_desc;
    return 0;
}

void net_c3_wifi_set_state(net_wifi_state_t state) {
    s_wifi_state = state;
}

net_wifi_state_t net_c3_wifi_get_state(void) {
    return s_wifi_state;
}

size_t net_c3_ble_encode_h4(const net_hci_frame_t *frame, uint8_t *out_buf, size_t out_cap) {
    if (frame == 0 || out_buf == 0 || frame->len > NET_C3_HCI_MAX_PAYLOAD) {
        return 0u;
    }

    size_t hdr_len = (frame->pkt_type == NET_HCI_PKT_CMD) ? 4u :
                     (frame->pkt_type == NET_HCI_PKT_ACL) ? 5u : 0u;
    if (hdr_len == 0u) {
        return 0u;
    }

    size_t total = hdr_len + (size_t)frame->len;
    if (out_cap < total) {
        return 0u;
    }

    out_buf[0] = frame->pkt_type;
    out_buf[1] = (uint8_t)(frame->opcode_or_handle & 0xFFu);
    out_buf[2] = (uint8_t)((frame->opcode_or_handle >> 8) & 0xFFu);
    if (frame->pkt_type == NET_HCI_PKT_CMD) {
        out_buf[3] = frame->len;
    } else {
        /* Minimal 2-byte ACL length field split across bytes 3..4 */
        out_buf[3] = frame->len;
        out_buf[4] = 0u;
    }

    for (uint8_t i = 0u; i < frame->len; i++) {
        out_buf[hdr_len + i] = frame->payload[i];
    }
    return total;
}

bool net_c3_ble_queue_cmd(uint16_t opcode, const uint8_t *params, uint8_t param_len) {
    if (param_len > NET_C3_HCI_MAX_PAYLOAD || (param_len > 0u && params == 0)) {
        return false;
    }
    net_hci_frame_t f = {
        .pkt_type = NET_HCI_PKT_CMD,
        .opcode_or_handle = opcode,
        .len = param_len
    };
    for (uint8_t i = 0u; i < param_len; i++) {
        f.payload[i] = params[i];
    }
    return ring_push(s_hci_tx_q, &s_hci_tx_head, &s_hci_tx_tail, &f);
}

bool net_c3_ble_queue_acl(uint16_t handle_flags, const uint8_t *data, uint8_t data_len) {
    if (data_len > NET_C3_HCI_MAX_PAYLOAD || (data_len > 0u && data == 0)) {
        return false;
    }
    net_hci_frame_t f = {
        .pkt_type = NET_HCI_PKT_ACL,
        .opcode_or_handle = handle_flags,
        .len = data_len
    };
    for (uint8_t i = 0u; i < data_len; i++) {
        f.payload[i] = data[i];
    }
    return ring_push(s_hci_tx_q, &s_hci_tx_head, &s_hci_tx_tail, &f);
}

bool net_c3_ble_pop_event(net_hci_frame_t *out_evt) {
    return ring_pop(s_hci_evt_q, &s_hci_evt_head, &s_hci_evt_tail, out_evt);
}

void net_c3_ble_feed_rx_byte(uint8_t byte) {
    switch (s_rx_state) {
        case HCI_PARSE_TYPE:
            if (byte == NET_HCI_PKT_EVENT || byte == NET_HCI_PKT_ACL) {
                s_rx_acc.pkt_type = byte;
                s_rx_acc.opcode_or_handle = 0u;
                s_rx_acc.len = 0u;
                s_rx_idx = 0u;
                s_rx_state = HCI_PARSE_HDR_0;
            }
            break;

        case HCI_PARSE_HDR_0:
            s_rx_acc.opcode_or_handle = byte;
            s_rx_state = HCI_PARSE_HDR_1;
            break;

        case HCI_PARSE_HDR_1:
            s_rx_acc.opcode_or_handle |= ((uint16_t)byte << 8);
            s_rx_state = HCI_PARSE_HDR_2;
            break;

        case HCI_PARSE_HDR_2:
            s_rx_acc.len = byte;
            s_rx_idx = 0u;
            if (s_rx_acc.len == 0u) {
                if (s_rx_acc.pkt_type == NET_HCI_PKT_EVENT) {
                    (void)ring_push(s_hci_evt_q, &s_hci_evt_head, &s_hci_evt_tail, &s_rx_acc);
                }
                s_rx_state = HCI_PARSE_TYPE;
            } else {
                s_rx_state = HCI_PARSE_PAYLOAD;
            }
            break;

        case HCI_PARSE_PAYLOAD:
            s_rx_acc.payload[s_rx_idx++] = byte;
            if (s_rx_idx >= s_rx_acc.len) {
                if (s_rx_acc.pkt_type == NET_HCI_PKT_EVENT) {
                    (void)ring_push(s_hci_evt_q, &s_hci_evt_head, &s_hci_evt_tail, &s_rx_acc);
                }
                s_rx_state = HCI_PARSE_TYPE;
            }
            break;
    }
}

void net_c3_init(const uint8_t mac[NET_C3_MAC_LEN], const net_c3_backends_t *backends) {
    s_hci_tx_head = 0u;
    s_hci_tx_tail = 0u;
    s_hci_evt_head = 0u;
    s_hci_evt_tail = 0u;
    s_rx_state = HCI_PARSE_TYPE;

    if (backends != 0) {
        s_backends = *backends;
    } else {
        s_backends.wifi_tx_fn = 0;
        s_backends.wifi_tx_arg = 0;
        s_backends.hci_tx_fn = 0;
        s_backends.hci_tx_arg = 0;
    }

    if (mac != 0) {
        net_c3_wifi_set_mac(mac);
    }
}

void net_c3_poll(net_wifi_rx_cb_t on_wifi_rx, void *wifi_rx_arg) {
    /* 1. Service Wi-Fi MAC interrupt status register */
    uint32_t irq_st = WIFI_MAC_IRQ_ST_REG;
    if (irq_st != 0u) {
        (void)on_wifi_rx;
        (void)wifi_rx_arg;
        WIFI_MAC_IRQ_CLR_REG = irq_st;
    }

    /* 2. Flush queued HCI TX frames through bound transport */
    net_hci_frame_t cmd;
    uint8_t wire_buf[NET_C3_HCI_H4_MAX_LEN];
    while (ring_pop(s_hci_tx_q, &s_hci_tx_head, &s_hci_tx_tail, &cmd)) {
        size_t n = net_c3_ble_encode_h4(&cmd, wire_buf, sizeof(wire_buf));
        if (n > 0u && s_backends.hci_tx_fn != 0) {
            (void)s_backends.hci_tx_fn(wire_buf, n, s_backends.hci_tx_arg);
        }
    }
}
