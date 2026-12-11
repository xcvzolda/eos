#ifndef NETSTACK_IO_LWIP_H
#define NETSTACK_IO_LWIP_H

#include "netstack_c3.h"

/* Optional link/Wi-Fi driver hooks provided by your board/Wi-Fi bring-up layer */
typedef struct netstack_wifi_hw {
    int  (*connect_sta)(const char *ssid, const char *psk, uint8_t channel, void *hw_ctx);
    int  (*disconnect_sta)(void *hw_ctx);
    void (*poll)(void *hw_ctx);
    void *hw_ctx;
} netstack_wifi_hw_t;

/* Fills `out_io` with live callbacks backed by lwIP (NO_SYS=1) + optional Wi-Fi HW hook */
void netstack_io_lwip_bind(netstack_io_t *out_io, const netstack_wifi_hw_t *wifi_hw);

/* Call periodically from your main / shell loop to drive lwIP & DNS/TCP timers */
void netstack_io_lwip_step(void);

#endif /* NETSTACK_IO_LWIP_H */
