#include "netstack_c3.h"

typedef struct netstack_ctx {
    bool                  initialized;
    netstack_link_state_t state;
    netstack_wifi_cfg_t   wifi;
    uint32_t              ip_be;
    uint32_t              mask_be;
    uint32_t              gw_be;
    uint32_t              dns_be;
    netstack_io_t         io;
} netstack_ctx_t;

static netstack_ctx_t g_net;

void netstack_fmt_ipv4(uint32_t ip_be, char out[NETSTACK_IP_STR]) {
    uint8_t a = (uint8_t)((ip_be >> 24) & 0xFFu);
    uint8_t b = (uint8_t)((ip_be >> 16) & 0xFFu);
    uint8_t c = (uint8_t)((ip_be >> 8) & 0xFFu);
    uint8_t d = (uint8_t)(ip_be & 0xFFu);
    elib_snprintf(out, NETSTACK_IP_STR, "%u.%u.%u.%u", a, b, c, d);
}

uint32_t netstack_parse_ipv4(const char *s) {
    uint32_t octets[4] = { 0u, 0u, 0u, 0u };
    int idx = 0;
    if (!s) {
        return 0u;
    }
    for (size_t i = 0u; s[i] != '\0'; i++) {
        char ch = s[i];
        if (ch >= '0' && ch <= '9') {
            octets[idx] = octets[idx] * 10u + (uint32_t)(ch - '0');
            if (octets[idx] > 255u) {
                return 0u;
            }
        } else if (ch == '.') {
            idx++;
            if (idx >= 4) {
                return 0u;
            }
        } else {
            return 0u;
        }
    }
    if (idx != 3) {
        return 0u;
    }
    return (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
}

void netstack_c3_init(const uint8_t mac[6], const netstack_io_t *io) {
    net_c3_backends_t net_be = {
        .wifi_tx_fn  = 0,
        .wifi_tx_arg = 0,
        .hci_tx_fn   = 0,
        .hci_tx_arg  = 0
    };
    elib_memset(&g_net, 0, sizeof(g_net));
    if (io) {
        g_net.io = *io;
    }
    net_c3_init(mac, &net_be);
    net_c3_wifi_set_power(true);
    net_c3_wifi_set_state(NET_WIFI_STATE_IDLE);
    g_net.state = NETSTACK_LINK_DOWN;
    g_net.initialized = true;
}

void netstack_c3_tick(void) {
    if (!g_net.initialized) {
        return;
    }
    net_c3_poll(0, 0);
}

int netstack_wifi_connect(const char *ssid, const char *psk, uint8_t channel) {
    if (!g_net.initialized || !ssid || ssid[0] == '\0') {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    elib_memset(&g_net.wifi, 0, sizeof(g_net.wifi));
    elib_strncpy(g_net.wifi.ssid, ssid, NETSTACK_SSID_MAX - 1u);
    if (psk) {
        elib_strncpy(g_net.wifi.psk, psk, NETSTACK_PASS_MAX - 1u);
    }
    g_net.wifi.channel = (channel == 0u) ? 1u : channel;
    g_net.wifi.dhcp = true;

    g_net.state = NETSTACK_LINK_CONNECTING;
    net_c3_wifi_set_state(NET_WIFI_STATE_SCANNING);

    if (g_net.io.wifi_connect) {
        int rc = g_net.io.wifi_connect(&g_net.wifi, g_net.io.ctx);
        if (rc != 0) {
            g_net.state = NETSTACK_LINK_DOWN;
            net_c3_wifi_set_state(NET_WIFI_STATE_IDLE);
            elib_set_errno(ELIB_EIO);
            return -1;
        }
    }

    g_net.state = NETSTACK_LINK_CONNECTED;
    net_c3_wifi_set_state(NET_WIFI_STATE_CONNECTED);
    return 0;
}

int netstack_wifi_disconnect(void) {
    if (g_net.io.wifi_disconnect) {
        (void)g_net.io.wifi_disconnect(g_net.io.ctx);
    }
    g_net.state = NETSTACK_LINK_DOWN;
    net_c3_wifi_set_state(NET_WIFI_STATE_IDLE);
    return 0;
}

void netstack_print_status(void) {
    uint8_t mac[NET_C3_MAC_LEN];
    char ip_s[NETSTACK_IP_STR], gw_s[NETSTACK_IP_STR], mask_s[NETSTACK_IP_STR];

    (void)net_c3_wifi_get_mac(mac);
    netstack_fmt_ipv4(g_net.ip_be, ip_s);
    netstack_fmt_ipv4(g_net.gw_be, gw_s);
    netstack_fmt_ipv4(g_net.mask_be, mask_s);

    const char *st_str = "DOWN";
    if (g_net.state == NETSTACK_LINK_CONNECTING) st_str = "CONNECTING";
    else if (g_net.state == NETSTACK_LINK_CONNECTED) st_str = "CONNECTED";

    elib_printf("iface: wlan0  state=%s  mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
                st_str, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    if (g_net.wifi.ssid[0] != '\0') {
        elib_printf("ssid:  %s  ch=%u\n", g_net.wifi.ssid, (unsigned)g_net.wifi.channel);
    }
    elib_printf("ipv4:  %s  mask=%s  gw=%s\n", ip_s, mask_s, gw_s);
}

int netstack_nslookup(const char *host, uint32_t *out_ip_be) {
    if (!host || !out_ip_be) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    uint32_t literal = netstack_parse_ipv4(host);
    if (literal != 0u) {
        *out_ip_be = literal;
        return 0;
    }
    if (!g_net.io.resolve_ipv4) {
        elib_set_errno(ELIB_EIO);
        return -1;
    }
    return g_net.io.resolve_ipv4(host, out_ip_be, g_net.io.ctx);
}

int netstack_ping_host(const char *host, int count) {
    uint32_t ip_be = 0u;
    char ip_s[NETSTACK_IP_STR];

    if (netstack_nslookup(host, &ip_be) != 0) {
        elib_printf("ping: cannot resolve %s\n", host);
        return -1;
    }
    if (!g_net.io.icmp_ping) {
        elib_puts("ping: no ICMP transport hook registered in netstack_io_t\n");
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    netstack_fmt_ipv4(ip_be, ip_s);
    elib_printf("PING %s (%s)\n", host, ip_s);

    int ok_count = 0;
    for (int seq = 1; seq <= count; seq++) {
        uint32_t rtt_us = 0u;
        if (g_net.io.icmp_ping(ip_be, 1000u, &rtt_us, g_net.io.ctx) == 0) {
            elib_printf("reply from %s: seq=%d time=%u.%03u ms\n",
                        ip_s, seq, (unsigned)(rtt_us / 1000u), (unsigned)(rtt_us % 1000u));
            ok_count++;
        } else {
            elib_printf("request timeout: seq=%d\n", seq);
        }
        elib_delay_ms(200u);
    }
    return (ok_count > 0) ? 0 : -1;
}

static int parse_http_url(const char *url, bool *out_https, char *host, size_t host_sz,
                          uint16_t *out_port, char *path, size_t path_sz) {
    const char *p = url;
    bool https = false;
    uint16_t port = 80u;

    if (!url) {
        return -1;
    }
    if (elib_strncmp(p, "https://", 8u) == 0) {
        https = true;
        port = 443u;
        p += 8;
    } else if (elib_strncmp(p, "http://", 7u) == 0) {
        https = false;
        port = 80u;
        p += 7;
    } else {
        return -1;
    }

    size_t hlen = 0u;
    while (*p != '\0' && *p != '/' && *p != ':') {
        if (hlen + 1u >= host_sz) {
            return -1;
        }
        host[hlen++] = *p++;
    }
    host[hlen] = '\0';
    if (hlen == 0u) {
        return -1;
    }

    if (*p == ':') {
        p++;
        uint32_t parsed_port = 0u;
        while (*p >= '0' && *p <= '9') {
            parsed_port = parsed_port * 10u + (uint32_t)(*p - '0');
            p++;
        }
        if (parsed_port > 0u && parsed_port <= 65535u) {
            port = (uint16_t)parsed_port;
        }
    }

    if (*p == '\0') {
        elib_strncpy(path, "/", path_sz - 1u);
        path[path_sz - 1u] = '\0';
    } else {
        elib_strncpy(path, p, path_sz - 1u);
        path[path_sz - 1u] = '\0';
    }

    *out_https = https;
    *out_port  = port;
    return 0;
}

int netstack_curl(rawfs_c3_t *fs, const netstack_curl_opts_t *opts) {
    bool use_tls = false;
    char host[96];
    char path[160];
    uint16_t port = 80u;
    uint32_t ip_be = 0u;

    if (!opts || !opts->url) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (parse_http_url(opts->url, &use_tls, host, sizeof(host), &port, path, sizeof(path)) != 0) {
        elib_puts("curl: unsupported or malformed URL (use http:// or https://)\n");
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (!g_net.io.tcp_connect || !g_net.io.tcp_send || !g_net.io.tcp_recv || !g_net.io.tcp_close) {
        elib_puts("curl: no TCP/TLS transport backend registered in netstack_io_t\n");
        elib_set_errno(ELIB_EIO);
        return -1;
    }
    if (netstack_nslookup(host, &ip_be) != 0) {
        elib_printf("curl: could not resolve host '%s'\n", host);
        return -1;
    }

    int sock = g_net.io.tcp_connect(ip_be, port, use_tls, host, g_net.io.ctx);
    if (sock < 0) {
        elib_printf("curl: failed to connect to %s:%u\n", host, (unsigned)port);
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    const char *method = opts->method ? opts->method : "GET";
    size_t body_len = opts->post_data ? elib_strlen(opts->post_data) : 0u;
    char req[512];
    int req_len;

    if (body_len > 0u) {
        req_len = elib_snprintf(req, sizeof(req),
                                "%s %s HTTP/1.1\r\n"
                                "Host: %s\r\n"
                                "User-Agent: elib-c3/1.0\r\n"
                                "Content-Length: %u\r\n"
                                "Connection: close\r\n\r\n",
                                method, path, host, (unsigned)body_len);
    } else {
        req_len = elib_snprintf(req, sizeof(req),
                                "%s %s HTTP/1.1\r\n"
                                "Host: %s\r\n"
                                "User-Agent: elib-c3/1.0\r\n"
                                "Connection: close\r\n\r\n",
                                method, path, host);
    }

    if (req_len <= 0 || g_net.io.tcp_send(sock, req, (size_t)req_len, g_net.io.ctx) < 0) {
        elib_puts("curl: failed sending request headers\n");
        g_net.io.tcp_close(sock, g_net.io.ctx);
        return -1;
    }
    if (body_len > 0u && g_net.io.tcp_send(sock, opts->post_data, body_len, g_net.io.ctx) < 0) {
        elib_puts("curl: failed sending request body\n");
        g_net.io.tcp_close(sock, g_net.io.ctx);
        return -1;
    }

    int out_fd = -1;
    rawfs_c3_file_t file_h;
    if (opts->out_file && fs && fs->mounted) {
        out_fd = rawfs_c3_open(fs, &file_h, opts->out_file,
                               ELIB_O_CREAT | ELIB_O_WRONLY | ELIB_O_TRUNC);
        if (out_fd < 0) {
            elib_printf("curl: cannot open output file '%s'\n", opts->out_file);
            g_net.io.tcp_close(sock, g_net.io.ctx);
            return -1;
        }
    }

    char rx[512];
    uint32_t to = (opts->timeout_ms > 0u) ? opts->timeout_ms : 3000u;
    for (;;) {
        int n = g_net.io.tcp_recv(sock, rx, sizeof(rx) - 1u, to, g_net.io.ctx);
        if (n <= 0) {
            break;
        }
        if (out_fd >= 0) {
            (void)elib_write(out_fd, rx, (size_t)n);
        } else {
            for (int i = 0; i < n; i++) {
                elib_putc(rx[i]);
            }
        }
    }

    if (out_fd >= 0) {
        (void)elib_close(out_fd);
        elib_printf("curl: saved response to %s\n", opts->out_file);
    }
    g_net.io.tcp_close(sock, g_net.io.ctx);
    return 0;
}
