#include "netstack_io_lwip.h"

/* Add these fields to lwip_sock_slot_t: */
typedef struct lwip_sock_slot_tls_ext {
    bool  use_tls;
    bool  insecure_tls;
    void *tls_session;
} lwip_sock_slot_tls_ext_t;

/* Static TLS client hook table registered by caller */
static netstack_tls_client_t g_tls_client;
static bool                  g_tls_enabled;

void netstack_io_lwip_set_tls(const netstack_tls_client_t *tls) {
    if (!tls) {
        elib_memset(&g_tls_client, 0, sizeof(g_tls_client));
        g_tls_enabled = false;
        return;
    }
    g_tls_client = *tls;
    g_tls_enabled = (g_tls_client.open_and_handshake != 0 &&
                     g_tls_client.write_plain != 0 &&
                     g_tls_client.read_plain != 0 &&
                     g_tls_client.close_session != 0);
}

/*
 * Inside io_tcp_connect(ip_be, port, use_tls, sni, ctx):
 * 1. Establish plain TCP connection up to `s->connected = true`.
 * 2. If `use_tls` is true:
 */
static int attach_tls_if_needed(int slot_idx, bool use_tls, const char *sni,
                                 bool insecure, void (*close_fn)(int, void *), void *io_ctx) {
    if (!use_tls) {
        return 0;
    }
    if (!g_tls_enabled) {
        elib_puts("tls: no TLS client backend registered (call netstack_io_lwip_set_tls)\n");
        close_fn(slot_idx, io_ctx);
        return -1;
    }
    void *sess = g_tls_client.open_and_handshake(slot_idx, sni, insecure, g_tls_client.tls_ctx);
    if (!sess) {
        elib_puts("tls: handshake failed\n");
        close_fn(slot_idx, io_ctx);
        return -1;
    }
    /* Store `sess` and `use_tls = true` on `g_lio.socks[slot_idx]` */
    (void)sess;
    return 0;
}

/*
 * Inside io_tcp_send(sock, data, len, ctx):
 * If socket has `use_tls && tls_session != NULL`, delegate plaintext write to TLS:
 */
static int tls_aware_send(int sock, bool use_tls, void *tls_session,
                          const void *data, size_t len, void *ctx,
                          int (*raw_send)(int, const void *, size_t, void *)) {
    if (use_tls && tls_session != NULL) {
        return g_tls_client.write_plain(tls_session, data, len, g_tls_client.tls_ctx);
    }
    return raw_send(sock, data, len, ctx);
}

/*
 * Inside io_tcp_recv(sock, buf, len, timeout_ms, ctx):
 * If socket has `use_tls && tls_session != NULL`, read decrypted bytes from TLS:
 */
static int tls_aware_recv(int sock, bool use_tls, void *tls_session,
                          void *buf, size_t len, uint32_t timeout_ms, void *ctx,
                          int (*raw_recv)(int, void *, size_t, uint32_t, void *)) {
    if (use_tls && tls_session != NULL) {
        return g_tls_client.read_plain(tls_session, buf, len, timeout_ms, g_tls_client.tls_ctx);
    }
    return raw_recv(sock, buf, len, timeout_ms, ctx);
}

/*
 * Inside io_tcp_close(sock, ctx):
 * Tear down TLS session before closing the underlying TCP PCB:
 */
static void tls_aware_close(int sock, bool use_tls, void **tls_session, void *ctx,
                            void (*raw_close)(int, void *)) {
    if (use_tls && tls_session != NULL && *tls_session != NULL) {
        if (g_tls_client.close_session) {
            g_tls_client.close_session(*tls_session, sock, g_tls_client.tls_ctx);
        }
        *tls_session = NULL;
    }
    raw_close(sock, ctx);
}
