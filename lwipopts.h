#ifndef LWIPOPTS_H
#define LWIPOPTS_H

/* Bare-metal single-threaded polling mode (no OS / RTOS) */
#define NO_SYS                      1
#define LWIP_SOCKET                 0
#define LWIP_NETCONN                0
#define SYS_LIGHTWEIGHT_PROT        0

/* Core protocols: IPv4, DHCP, DNS, TCP, ICMP */
#define LWIP_IPV4                   1
#define LWIP_IPV6                   0
#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_DHCP                   1
#define LWIP_DNS                    1
#define LWIP_TCP                    1
#define LWIP_UDP                    1
#define LWIP_RAW                    1
#define LWIP_ICMP                   1

/* Low-SRAM tuning for ESP32-C3 */
#define MEM_ALIGNMENT               4
#define MEM_SIZE                    (12 * 1024)

#define MEMP_NUM_PBUF               8
#define MEMP_NUM_UDP_PCB            4
#define MEMP_NUM_TCP_PCB            4
#define MEMP_NUM_TCP_PCB_LISTEN     1
#define MEMP_NUM_TCP_SEG            12
#define MEMP_NUM_RAW_PCB            2
#define MEMP_NUM_SYS_TIMEOUT        6

#define PBUF_POOL_SIZE              8
#define PBUF_POOL_BUFSIZE           576

/* TCP window & segment sizing for compact SRAM */
#define TCP_MSS                     536
#define TCP_SND_BUF                 (2 * TCP_MSS)
#define TCP_SND_QUEUELEN            8
#define TCP_WND                     (2 * TCP_MSS)
#define TCP_MAXRTX                  6
#define TCP_SYNMAXRTX               4

/* DNS & DHCP defaults */
#define DNS_MAX_SERVERS             2
#define DNS_TABLE_SIZE              4
#define LWIP_DHCP_CHECK_LINK_UP     1

/* Disable statistics and verbose debug strings to save flash & SRAM */
#define LWIP_STATS                  0
#define LWIP_DEBUG                  0

/* Provide freestanding / elib string & memory macros if needed */
#include "elib.h"
#define MEMCPY(dst, src, len)       elib_memcpy((dst), (src), (len))
#define SMEMCPY(dst, src, len)      elib_memcpy((dst), (src), (len))
#define MEMMOVE(dst, src, len)      elib_memmove((dst), (src), (len))
#define MEMSET(dst, val, len)       elib_memset((dst), (val), (len))
#define LWIP_RAND()                 ((u32_t)elib_micros())

#endif /* LWIPOPTS_H */
