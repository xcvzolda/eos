#ifndef NETSTACK_IO_LWIP_H
#define NETSTACK_IO_LWIP_H

#include "netstack_c3.h"

typedef struct netstack_wifi_hw {
    int  (*connect_sta)(const char *ssid, const char *psk, uint8_t channel, void *hw_ctx);
    int  (*disconnect_sta)(void *hw_ctx);
    void (*poll)(void *hw_ctx);
    void *hw_ctx;
} netstack_wifi_hw_t;

/* Pluggable TLS client hooks over an established plain TCP socket slot */
typedef struct netstack_tls_client {
    void *(*open_and_handshake)(int raw_sock, const char *sni, bool insecure, void *tls_ctx);
    int   (*write_plain)(void *session, const void *plain, size_t len, void *tls_ctx);
    int   (*read_plain)(void *session, void *plain, size_t len, uint32_t timeout_ms, void *tls_ctx);
    void  (*close_session)(void *session, int raw_sock, void *tls_ctx);
    void  *tls_ctx;
} netstack_tls_client_t;

void netstack_io_lwip_bind(netstack_io_t *out_io, const netstack_wifi_hw_t *wifi_hw);
void netstack_io_lwip_set_tls(const netstack_tls_client_t *tls);
void netstack_io_lwip_step(void);

#endif /* NETSTACK_IO_LWIP_H */
