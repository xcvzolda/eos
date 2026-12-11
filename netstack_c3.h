#ifndef NETSTACK_C3_H
#define NETSTACK_C3_H

#include "elib.h"

#define NETSTACK_SSID_MAX 33u
#define NETSTACK_PASS_MAX 65u
#define NETSTACK_IP_STR   16u

typedef enum netstack_link_state {
    NETSTACK_LINK_DOWN = 0,
    NETSTACK_LINK_SCANNING,
    NETSTACK_LINK_CONNECTING,
    NETSTACK_LINK_CONNECTED
} netstack_link_state_t;

typedef struct netstack_wifi_cfg {
    char     ssid[NETSTACK_SSID_MAX];
    char     psk[NETSTACK_PASS_MAX];
    uint8_t  channel;
    bool     dhcp;
    uint32_t ip_be;
    uint32_t mask_be;
    uint32_t gw_be;
    uint32_t dns_be;
} netstack_wifi_cfg_t;

/* Pluggable TCP/UDP/DNS transport hooks for bare-metal or ROM/lwIP stacks */
typedef struct netstack_io {
    int  (*wifi_connect)(const netstack_wifi_cfg_t *cfg, void *ctx);
    int  (*wifi_disconnect)(void *ctx);
    int  (*resolve_ipv4)(const char *host, uint32_t *out_ip_be, void *ctx);
    int  (*tcp_connect)(uint32_t ip_be, uint16_t port, bool use_tls, const char *sni, void *ctx);
    int  (*tcp_send)(int sock, const void *data, size_t len, void *ctx);
    int  (*tcp_recv)(int sock, void *buf, size_t len, uint32_t timeout_ms, void *ctx);
    void (*tcp_close)(int sock, void *ctx);
    int  (*icmp_ping)(uint32_t ip_be, uint32_t timeout_ms, uint32_t *out_rtt_us, void *ctx);
    void *ctx;
} netstack_io_t;

typedef struct netstack_curl_opts {
    const char *url;
    const char *method;       /* "GET", "POST", "HEAD" */
    const char *post_data;    /* Optional request body */
    const char *out_file;     /* Optional rawfs path to save response body */
    bool        insecure_tls; /* Skip cert verify if TLS backend supports it */
    uint32_t    timeout_ms;
} netstack_curl_opts_t;

void     netstack_c3_init(const uint8_t mac[6], const netstack_io_t *io);
void     netstack_c3_tick(void);
int      netstack_wifi_connect(const char *ssid, const char *psk, uint8_t channel);
int      netstack_wifi_disconnect(void);
void     netstack_print_status(void);
int      netstack_ping_host(const char *host, int count);
int      netstack_nslookup(const char *host, uint32_t *out_ip_be);
int      netstack_curl(rawfs_c3_t *fs, const netstack_curl_opts_t *opts);

void     netstack_fmt_ipv4(uint32_t ip_be, char out[NETSTACK_IP_STR]);
uint32_t netstack_parse_ipv4(const char *s);

#endif /* NETSTACK_C3_H */
