#include "netstack_io_lwip.h"

/*
 * Standard lwIP NO_SYS=1 headers (ensure LWIP_NETCONN=0, LWIP_SOCKET=0, NO_SYS=1
 * in your lwipopts.h for bare-metal single-thread polling).
 */
#include "lwip/init.h"
#include "lwip/timeouts.h"
#include "lwip/netif.h"
#include "lwip/ip_addr.h"
#include "lwip/dns.h"
#include "lwip/tcp.h"
#include "lwip/raw.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"

#define LWIP_IO_MAX_SOCKS 4
#define LWIP_IO_RX_CAP    1024

typedef struct lwip_sock_slot {
    bool        in_use;
    bool        connected;
    bool        closed_by_remote;
    struct tcp_pcb *pcb;
    uint8_t     rx_buf[LWIP_IO_RX_CAP];
    size_t      rx_head;
    size_t      rx_tail;
    size_t      rx_count;
} lwip_sock_slot_t;

typedef struct lwip_ping_state {
    volatile bool     got_reply;
    volatile uint16_t expected_seq;
    volatile uint32_t sent_ms;
    volatile uint32_t rtt_us;
} lwip_ping_state_t;

typedef struct lwip_dns_wait {
    volatile bool     done;
    volatile bool     ok;
    volatile uint32_t ip_be;
} lwip_dns_wait_t;

typedef struct lwip_io_state {
    bool               lwip_ready;
    netstack_wifi_hw_t wifi_hw;
    lwip_sock_slot_t   socks[LWIP_IO_MAX_SOCKS];
    lwip_ping_state_t  ping;
    struct raw_pcb    *icmp_pcb;
    uint16_t           ping_seq;
} lwip_io_state_t;

static lwip_io_state_t g_lio;

static uint32_t htonl_u32(uint32_t x) {
    return ((x & 0x000000FFu) << 24) |
           ((x & 0x0000FF00u) << 8)  |
           ((x & 0x00FF0000u) >> 8)  |
           ((x & 0xFF000000u) >> 24);
}

static uint32_t be_to_lwip_host_u32(uint32_t ip_be) {
    /* lwIP ip4_addr_set_u32 expects network byte order in memory */
    return htonl_u32(ip_be);
}

static uint32_t lwip_addr_to_be(const ip_addr_t *addr) {
    uint32_t net_u32 = ip4_addr_get_u32(ip_2_ip4(addr));
    return htonl_u32(net_u32);
}

static void pump_stack(uint32_t ms) {
    uint32_t start = (uint32_t)elib_millis();
    do {
        if (g_lio.wifi_hw.poll) {
            g_lio.wifi_hw.poll(g_lio.wifi_hw.hw_ctx);
        }
        sys_check_timeouts();
        elib_delay_ms(2u);
    } while (((uint32_t)elib_millis() - start) < ms);
}

/* --- TCP callbacks --- */

static err_t on_tcp_connected(void *arg, struct tcp_pcb *tpcb, err_t err) {
    lwip_sock_slot_t *s = (lwip_sock_slot_t *)arg;
    (void)tpcb;
    if (!s) {
        return ERR_ARG;
    }
    if (err == ERR_OK) {
        s->connected = true;
    } else {
        s->closed_by_remote = true;
    }
    return ERR_OK;
}

static err_t on_tcp_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) {
    lwip_sock_slot_t *s = (lwip_sock_slot_t *)arg;
    if (!s) {
        if (p) pbuf_free(p);
        return ERR_ARG;
    }
    if (p == NULL) {
        s->closed_by_remote = true;
        return ERR_OK;
    }
    if (err != ERR_OK) {
        pbuf_free(p);
        return err;
    }

    for (struct pbuf *cur = p; cur != NULL; cur = cur->next) {
        const uint8_t *src = (const uint8_t *)cur->payload;
        for (u16_t i = 0; i < cur->len; i++) {
            if (s->rx_count < LWIP_IO_RX_CAP) {
                s->rx_buf[s->rx_tail] = src[i];
                s->rx_tail = (s->rx_tail + 1u) % LWIP_IO_RX_CAP;
                s->rx_count++;
            }
        }
    }
    tcp_recved(tpcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void on_tcp_err(void *arg, err_t err) {
    lwip_sock_slot_t *s = (lwip_sock_slot_t *)arg;
    (void)err;
    if (!s) {
        return;
    }
    s->pcb = NULL;
    s->connected = false;
    s->closed_by_remote = true;
}

/* --- ICMP ping callback --- */

static u8_t on_icmp_recv(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *addr) {
    lwip_io_state_t *st = (lwip_io_state_t *)arg;
    (void)pcb;
    (void)addr;
    if (!st || !p) {
        return 0;
    }

    struct ip_hdr *iphdr = (struct ip_hdr *)p->payload;
    u16_t ip_hlen = (u16_t)(IPH_HL(iphdr) * 4u);
    if (p->len >= (u16_t)(ip_hlen + sizeof(struct icmp_echo_hdr))) {
        struct icmp_echo_hdr *iecho = (struct icmp_echo_hdr *)((uint8_t *)p->payload + ip_hlen);
        if (iecho->type == ICMP_ER &&
            lwip_htons(iecho->seqno) == st->ping.expected_seq) {
            uint32_t now_ms = (uint32_t)elib_millis();
            st->ping.rtt_us = (now_ms >= st->ping.sent_ms) ? ((now_ms - st->ping.sent_ms) * 1000u) : 0u;
            st->ping.got_reply = true;
            pbuf_free(p);
            return 1;
        }
    }
    return 0;
}

static void ensure_lwip_init(void) {
    if (g_lio.lwip_ready) {
        return;
    }
    lwip_init();
    dns_init();

    g_lio.icmp_pcb = raw_new(IP_PROTO_ICMP);
    if (g_lio.icmp_pcb != NULL) {
        raw_recv(g_lio.icmp_pcb, on_icmp_recv, &g_lio);
        raw_bind(g_lio.icmp_pcb, IP_ADDR_ANY);
    }
    g_lio.lwip_ready = true;
}

/* --- netstack_io_t implementations --- */

static int io_wifi_connect(const netstack_wifi_cfg_t *cfg, void *ctx) {
    (void)ctx;
    ensure_lwip_init();
    if (!cfg || cfg->ssid[0] == '\0') {
        return -1;
    }
    if (g_lio.wifi_hw.connect_sta) {
        return g_lio.wifi_hw.connect_sta(cfg->ssid, cfg->psk, cfg->channel, g_lio.wifi_hw.hw_ctx);
    }
    /* Without a live 802.11/WPA2 driver hook, fail explicitly rather than faking link up */
    elib_puts("wifi: no station driver hook (connect_sta) registered\n");
    return -1;
}

static int io_wifi_disconnect(void *ctx) {
    (void)ctx;
    if (g_lio.wifi_hw.disconnect_sta) {
        return g_lio.wifi_hw.disconnect_sta(g_lio.wifi_hw.hw_ctx);
    }
    return 0;
}

static void on_dns_found(const char *name, const ip_addr_t *ipaddr, void *callback_arg) {
    lwip_dns_wait_t *w = (lwip_dns_wait_t *)callback_arg;
    (void)name;
    if (!w) {
        return;
    }
    if (ipaddr != NULL) {
        w->ip_be = lwip_addr_to_be(ipaddr);
        w->ok = true;
    } else {
        w->ok = false;
    }
    w->done = true;
}

static int io_resolve_ipv4(const char *host, uint32_t *out_ip_be, void *ctx) {
    (void)ctx;
    ip_addr_t addr;
    lwip_dns_wait_t wait;

    if (!host || !out_ip_be) {
        return -1;
    }
    ensure_lwip_init();

    elib_memset(&wait, 0, sizeof(wait));
    err_t err = dns_gethostbyname(host, &addr, on_dns_found, &wait);
    if (err == ERR_OK) {
        *out_ip_be = lwip_addr_to_be(&addr);
        return 0;
    }
    if (err != ERR_INPROGRESS) {
        return -1;
    }

    uint32_t start = (uint32_t)elib_millis();
    while (!wait.done && ((uint32_t)elib_millis() - start) < 4000u) {
        pump_stack(20u);
    }
    if (!wait.done || !wait.ok) {
        return -1;
    }
    *out_ip_be = wait.ip_be;
    return 0;
}

static int io_tcp_connect(uint32_t ip_be, uint16_t port, bool use_tls, const char *sni, void *ctx) {
    (void)sni;
    (void)ctx;
    if (use_tls) {
        /* Plain TCP is wired here; wrap with mbedTLS/BearSSL if HTTPS is needed */
        elib_puts("tcp_connect: https:// requires TLS wrapper around TCP socket\n");
        return -1;
    }
    ensure_lwip_init();

    int slot_idx = -1;
    for (int i = 0; i < LWIP_IO_MAX_SOCKS; i++) {
        if (!g_lio.socks[i].in_use) {
            slot_idx = i;
            break;
        }
    }
    if (slot_idx < 0) {
        return -1;
    }

    lwip_sock_slot_t *s = &g_lio.socks[slot_idx];
    elib_memset(s, 0, sizeof(*s));
    s->in_use = true;
    s->pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (s->pcb == NULL) {
        s->in_use = false;
        return -1;
    }

    tcp_arg(s->pcb, s);
    tcp_recv(s->pcb, on_tcp_recv);
    tcp_err(s->pcb, on_tcp_err);

    ip_addr_t remote;
    ip4_addr_set_u32(ip_2_ip4(&remote), be_to_lwip_host_u32(ip_be));

    if (tcp_connect(s->pcb, &remote, port, on_tcp_connected) != ERR_OK) {
        tcp_abort(s->pcb);
        s->pcb = NULL;
        s->in_use = false;
        return -1;
    }

    uint32_t start = (uint32_t)elib_millis();
    while (!s->connected && !s->closed_by_remote && ((uint32_t)elib_millis() - start) < 4000u) {
        pump_stack(20u);
    }
    if (!s->connected) {
        if (s->pcb != NULL) {
            tcp_abort(s->pcb);
            s->pcb = NULL;
        }
        s->in_use = false;
        return -1;
    }
    return slot_idx;
}

static int io_tcp_send(int sock, const void *data, size_t len, void *ctx) {
    (void)ctx;
    if (sock < 0 || sock >= LWIP_IO_MAX_SOCKS || !data) {
        return -1;
    }
    lwip_sock_slot_t *s = &g_lio.socks[sock];
    if (!s->in_use || !s->connected || s->pcb == NULL) {
        return -1;
    }

    const uint8_t *p = (const uint8_t *)data;
    size_t sent = 0u;
    uint32_t start = (uint32_t)elib_millis();

    while (sent < len) {
        u16_t snd_avail = tcp_sndbuf(s->pcb);
        if (snd_avail > 0u) {
            size_t rem = len - sent;
            u16_t chunk = (rem < (size_t)snd_avail) ? (u16_t)rem : snd_avail;
            err_t err = tcp_write(s->pcb, p + sent, chunk, TCP_WRITE_FLAG_COPY);
            if (err == ERR_OK) {
                (void)tcp_output(s->pcb);
                sent += (size_t)chunk;
                start = (uint32_t)elib_millis();
                continue;
            }
        }
        if (s->closed_by_remote || ((uint32_t)elib_millis() - start) > 3000u) {
            return -1;
        }
        pump_stack(10u);
    }
    return (int)sent;
}

static int io_tcp_recv(int sock, void *buf, size_t len, uint32_t timeout_ms, void *ctx) {
    (void)ctx;
    if (sock < 0 || sock >= LWIP_IO_MAX_SOCKS || !buf || len == 0u) {
        return -1;
    }
    lwip_sock_slot_t *s = &g_lio.socks[sock];
    if (!s->in_use) {
        return -1;
    }

    uint32_t start = (uint32_t)elib_millis();
    while (s->rx_count == 0u) {
        if (s->closed_by_remote) {
            return 0;
        }
        if (((uint32_t)elib_millis() - start) >= timeout_ms) {
            return 0;
        }
        pump_stack(10u);
    }

    uint8_t *out = (uint8_t *)buf;
    size_t copied = 0u;
    while (copied < len && s->rx_count > 0u) {
        out[copied++] = s->rx_buf[s->rx_head];
        s->rx_head = (s->rx_head + 1u) % LWIP_IO_RX_CAP;
        s->rx_count--;
    }
    return (int)copied;
}

static void io_tcp_close(int sock, void *ctx) {
    (void)ctx;
    if (sock < 0 || sock >= LWIP_IO_MAX_SOCKS) {
        return;
    }
    lwip_sock_slot_t *s = &g_lio.socks[sock];
    if (!s->in_use) {
        return;
    }
    if (s->pcb != NULL) {
        tcp_arg(s->pcb, NULL);
        tcp_recv(s->pcb, NULL);
        tcp_err(s->pcb, NULL);
        if (tcp_close(s->pcb) != ERR_OK) {
            tcp_abort(s->pcb);
        }
        s->pcb = NULL;
    }
    s->in_use = false;
    s->connected = false;
}

static int io_icmp_ping(uint32_t ip_be, uint32_t timeout_ms, uint32_t *out_rtt_us, void *ctx) {
    (void)ctx;
    ensure_lwip_init();
    if (g_lio.icmp_pcb == NULL) {
        return -1;
    }

    const u16_t payload_len = 24u;
    const u16_t total_len = (u16_t)(sizeof(struct icmp_echo_hdr) + payload_len);
    struct pbuf *p = pbuf_alloc(PBUF_IP, total_len, PBUF_RAM);
    if (p == NULL) {
        return -1;
    }

    struct icmp_echo_hdr *iecho = (struct icmp_echo_hdr *)p->payload;
    ICMPH_TYPE_SET(iecho, ICMP_ECHO);
    ICMPH_CODE_SET(iecho, 0);
    iecho->chksum = 0;
    iecho->id = lwip_htons(0xC301u);
    g_lio.ping_seq++;
    iecho->seqno = lwip_htons(g_lio.ping_seq);

    uint8_t *pay = (uint8_t *)iecho + sizeof(struct icmp_echo_hdr);
    for (u16_t i = 0; i < payload_len; i++) {
        pay[i] = (uint8_t)('a' + (i % 26));
    }
    iecho->chksum = inet_chksum(iecho, total_len);

    g_lio.ping.got_reply = false;
    g_lio.ping.expected_seq = g_lio.ping_seq;
    g_lio.ping.sent_ms = (uint32_t)elib_millis();
    g_lio.ping.rtt_us = 0u;

    ip_addr_t dst;
    ip4_addr_set_u32(ip_2_ip4(&dst), be_to_lwip_host_u32(ip_be));
    err_t err = raw_sendto(g_lio.icmp_pcb, p, &dst);
    pbuf_free(p);
    if (err != ERR_OK) {
        return -1;
    }

    uint32_t start = (uint32_t)elib_millis();
    while (!g_lio.ping.got_reply && ((uint32_t)elib_millis() - start) < timeout_ms) {
        pump_stack(10u);
    }

    if (!g_lio.ping.got_reply) {
        return -1;
    }
    if (out_rtt_us) {
        *out_rtt_us = g_lio.ping.rtt_us;
    }
    return 0;
}

void netstack_io_lwip_bind(netstack_io_t *out_io, const netstack_wifi_hw_t *wifi_hw) {
    if (!out_io) {
        return;
    }
    elib_memset(&g_lio, 0, sizeof(g_lio));
    if (wifi_hw) {
        g_lio.wifi_hw = *wifi_hw;
    }
    out_io->wifi_connect    = io_wifi_connect;
    out_io->wifi_disconnect = io_wifi_disconnect;
    out_io->resolve_ipv4    = io_resolve_ipv4;
    out_io->tcp_connect     = io_tcp_connect;
    out_io->tcp_send        = io_tcp_send;
    out_io->tcp_recv        = io_tcp_recv;
    out_io->tcp_close       = io_tcp_close;
    out_io->icmp_ping       = io_icmp_ping;
    out_io->ctx             = &g_lio;
}

void netstack_io_lwip_step(void) {
    if (!g_lio.lwip_ready) {
        return;
    }
    if (g_lio.wifi_hw.poll) {
        g_lio.wifi_hw.poll(g_lio.wifi_hw.hw_ctx);
    }
    sys_check_timeouts();
}
