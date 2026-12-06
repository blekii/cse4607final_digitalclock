#ifndef CLOCK_LWIPOPTS_H
#define CLOCK_LWIPOPTS_H

// lwip runs without an os and uses callbacks instead of sockets
#define NO_SYS 1
#define LWIP_SOCKET 0
#define LWIP_NETCONN 0
// network heap size in bytes and its alignment on the pico
#define MEM_ALIGNMENT 4
#define MEM_SIZE 8192
// dhcp gets our ip address; dns looks up the weather server
#define LWIP_DHCP 1
#define LWIP_DNS 1

#endif
