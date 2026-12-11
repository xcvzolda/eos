#ifndef NETWORK_C3_H
#define NETWORK_C3_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define NET_C3_MAC_LEN         6u
#define NET_C3_HCI_MAX_PAYLOAD 255u
#define NET_C3_HCI_H4_MAX_LEN  (1u + 3u + NET_C3_HCI_MAX_PAYLOAD)

typedef enum {
    NET_WIFI_STATE_DOWN      = 0,
    NET_WIFI_STATE_STANDBY   = 1,
    NET_WIFI_STATE_ASSOCIATED = 2
} net_wifi_state_t;

typedef enum {
    NET_HCI_PKT_CMD   = 0x01u,
    NET_HCI_PKT_ACL   = 0x02u,
    NET_HCI_PKT_SCO   = 0x03u,
    NET_HCI_PKT_EVENT = 0x04u
} net_hci_pkt_type_t;

typedef struct {
    uintptr_t desc_addr;
    uint32_t  len;
    uint32_t  flags;
    uintptr_t next_desc;
} net_wifi_dma_desc_t;

typedef struct {
    uint8_t  pkt_type;         /* net_hci_pkt_type_t */
    uint16_t opcode_or_handle; /* 16-bit LE HCI opcode (CMD) or 12-bit handle (ACL) */
    uint8_t  len;              /* Payload length in bytes */
    uint8_t  payload[NET_C3_HCI_MAX_PAYLOAD];
} net_hci_frame_t;

typedef void (*net_wifi_rx_cb_t)(const uint8_t *frame, size_t len, void *arg);
typedef int  (*net_wifi_tx_backend_fn)(const net_wifi_dma_desc_t *tx_desc, void *arg);
typedef int  (*net_hci_tx_backend_fn)(const uint8_t *h4_bytes, size_t h4_len, void *arg);

typedef struct {
    net_wifi_tx_backend_fn wifi_tx_fn;
    void                  *wifi_tx_arg;
    net_hci_tx_backend_fn  hci_tx_fn;
    void                  *hci_tx_arg;
} net_c3_backends_t;

/* Unified initialization & polling */
void net_c3_init(const uint8_t mac[NET_C3_MAC_LEN], const net_c3_backends_t *backends);
void net_c3_poll(net_wifi_rx_cb_t on_wifi_rx, void *wifi_rx_arg);

/* Wi-Fi MAC / DMA / state API */
void net_c3_wifi_set_power(bool powered_up);
void net_c3_wifi_set_mac(const uint8_t mac[NET_C3_MAC_LEN]);
void net_c3_wifi_get_mac(uint8_t out_mac[NET_C3_MAC_LEN]);
void net_c3_wifi_set_rx_dma(const net_wifi_dma_desc_t *rx_ring_head, bool enable);
int  net_c3_wifi_send_desc(const net_wifi_dma_desc_t *tx_desc);
void net_c3_wifi_set_state(net_wifi_state_t state);
net_wifi_state_t net_c3_wifi_get_state(void);

/* BLE HCI framing, ring queue & RX injection API */
bool   net_c3_ble_queue_cmd(uint16_t opcode, const uint8_t *params, uint8_t param_len);
bool   net_c3_ble_queue_acl(uint16_t handle_flags, const uint8_t *data, uint8_t data_len);
bool   net_c3_ble_pop_event(net_hci_frame_t *out_evt);
void   net_c3_ble_feed_rx_byte(uint8_t byte);
size_t net_c3_ble_encode_h4(const net_hci_frame_t *frame, uint8_t *out_buf, size_t out_cap);

#endif
