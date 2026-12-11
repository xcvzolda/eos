#include "netif_c3.h"
#include "lwip/pbuf.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"

static void on_wifi_rx_frame(const uint8_t *frame, size_t len, void *arg) {
    struct netif *netif = (struct netif *)arg;
    if (!netif || !frame || len == 0u || len > NETIF_C3_MAX_FRAME_LEN) {
        return;
    }

    struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)len, PBUF_POOL);
    if (p == NULL) {
        LINK_STATS_INC(link.memerr);
        LINK_STATS_INC(link.drop);
        return;
    }

    if (pbuf_take(p, frame, (u16_t)len) != ERR_OK) {
        pbuf_free(p);
        LINK_STATS_INC(link.drop);
        return;
    }

    if (netif->input(p, netif) != ERR_OK) {
        pbuf_free(p);
    }
    LINK_STATS_INC(link.recv);
}

static err_t netif_c3_link_output(struct netif *netif, struct pbuf *p) {
    netif_c3_state_t *st = (netif_c3_state_t *)netif->state;
    if (!st || !p) {
        return ERR_ARG;
    }

    if (p->tot_len == 0u || p->tot_len > NETIF_C3_MAX_FRAME_LEN) {
        LINK_STATS_INC(link.lenerr);
        return ERR_BUF;
    }

    u16_t copied = pbuf_copy_partial(p, st->tx_buf, p->tot_len, 0);
    if (copied != p->tot_len) {
        LINK_STATS_INC(link.lenerr);
        return ERR_BUF;
    }

    int sent = -1;
    if (st->backends.wifi_tx_fn != 0) {
        sent = st->backends.wifi_tx_fn(st->tx_buf, (size_t)copied, st->backends.wifi_tx_arg);
    } else {
        elib_memset(&st->tx_desc, 0, sizeof(st->tx_desc));
        st->tx_desc.buf_addr = (uintptr_t)st->tx_buf;
        st->tx_desc.length   = (uint16_t)copied;
        st->tx_desc.size     = (uint16_t)NETIF_C3_MAX_FRAME_LEN;
        st->tx_desc.flags    = NET_WIFI_DMA_DESC_FLAG_OWN | NET_WIFI_DMA_DESC_FLAG_EOF;
        sent = net_c3_wifi_send_desc(&st->tx_desc);
    }

    if (sent < 0) {
        LINK_STATS_INC(link.err);
        return ERR_IF;
    }

    LINK_STATS_INC(link.xmit);
    return ERR_OK;
}

err_t netif_c3_init(struct netif *netif) {
    netif_c3_state_t *st;
    uint8_t mac[NET_C3_MAC_LEN];

    if (netif == NULL || netif->state == NULL) {
        return ERR_ARG;
    }

    st = (netif_c3_state_t *)netif->state;
    st->netif = netif;

    netif->name[0] = 'w';
    netif->name[1] = 'l';
    netif->hwaddr_len = ETHARP_HWADDR_LEN;

    if (net_c3_wifi_get_mac(mac) == 0) {
        elib_memcpy(netif->hwaddr, mac, ETHARP_HWADDR_LEN);
    } else {
        netif->hwaddr[0] = 0x02u;
        netif->hwaddr[1] = 0x00u;
        netif->hwaddr[2] = 0x00u;
        netif->hwaddr[3] = 0x11u;
        netif->hwaddr[4] = 0x22u;
        netif->hwaddr[5] = 0x33u;
    }

    netif->mtu = 1500u;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;

#if LWIP_IPV4
    netif->output = etharp_output;
#endif
    netif->linkoutput = netif_c3_link_output;

    st->last_link_up = (net_c3_wifi_get_state() == NET_WIFI_STATE_CONNECTED);
    if (st->last_link_up) {
        netif_set_link_up(netif);
    } else {
        netif_set_link_down(netif);
    }

    return ERR_OK;
}

void netif_c3_set_backends(netif_c3_state_t *st, const net_c3_backends_t *backends) {
    if (!st) {
        return;
    }
    if (backends) {
        st->backends = *backends;
    } else {
        elib_memset(&st->backends, 0, sizeof(st->backends));
    }
}

void netif_c3_poll(netif_c3_state_t *st) {
    if (!st || !st->netif) {
        return;
    }

    bool link_up = (net_c3_wifi_get_state() == NET_WIFI_STATE_CONNECTED);
    if (link_up != st->last_link_up) {
        st->last_link_up = link_up;
        if (link_up) {
            netif_set_link_up(st->netif);
        } else {
            netif_set_link_down(st->netif);
        }
    }

    net_c3_poll(on_wifi_rx_frame, st->netif);
}
