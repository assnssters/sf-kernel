#pragma once
#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_NETCONN 0
#define LWIP_SOCKET 0
#define LWIP_STATS 1
#define MIB2_STATS 1
/* Only collect MIB-II counters, not lwIP's per-protocol debug statistics. */
#define LINK_STATS 0
#define ETHARP_STATS 0
#define IP_STATS 0
#define ICMP_STATS 0
#define TCP_STATS 0
#define UDP_STATS 0
#define MEM_STATS 0
#define MEMP_STATS 0
#define MEM_ALIGNMENT 8
#define MEM_LIBC_MALLOC 1
#define MEMP_MEM_MALLOC 1
#define IP_REASSEMBLY 0
#define IP_FRAG 0
#define LWIP_RAW 1
#define LWIP_DHCP 1
#define LWIP_DNS 1
extern unsigned short sf_dns_port;
#define DNS_SERVER_PORT sf_dns_port
#define LWIP_DHCP_DOES_ACD_CHECK 0
#define LWIP_NETIF_LOOPBACK 1
#define LWIP_HAVE_LOOPIF 1
struct netif;
int sf_ip_input(const struct netif *,unsigned);
#define LWIP_HOOK_IP4_INPUT(p,dev) sf_ip_input(dev,(p)->tot_len)
#define LWIP_NETIF_STATUS_CALLBACK 1
#define TCP_MSS 1460
#define TCP_WND 32768
#define TCP_SND_BUF 32768
#define TCP_LISTEN_BACKLOG 1
#define SO_REUSE 1
/* SF Winsock permits listener restarts without sharing active bindings. */
#define SOF_REUSE_TIMEWAIT 0x40U
