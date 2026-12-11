#ifndef NETIF_C3_H
#define NETIF_C3_H

#include "elib.h"
#include "lwip/netif.h"

#define NETIF_C3_MAX_FRAME_LEN 1536u

typedef struct netif_c3_state {
    struct netif       *netif;
    net_c3_backends_t   backends;
    uint8_t             tx_buf[NETIF_C3_MAX_FRAME_LEN];
    net_wifi_dma_desc_t tx_desc;
    bool                last_link_up;
} netif_c3_state_t;

/* lwIP netif_add init callback: netif_add(&nif, &ip, &mask, &gw, &st, netif_c3_init, ethernet_input) */
err_t netif_c3_init(struct netif *netif);

/* Configure optional TX/RX backend hooks for netif_c3_state_t */
void netif_c3_set_backends(netif_c3_state_t *st, const net_c3_backends_t *backends);

/* Poll network_c3 RX frames, feed lwIP netif->input(), and sync link state */
void netif_c3_poll(netif_c3_state_t *st);

#endif /* NETIF_C3_H */
