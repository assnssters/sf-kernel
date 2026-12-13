#pragma once
#include <stdint.h>

/* Private interface shared by kernel32 and the SF NT subsystem. */
enum SfPathOp { SF_CWD, SF_CHDIR, SF_FULL, SF_INFO, SF_MKDIR, SF_RMDIR, SF_DELETE, SF_MODE, SF_TIMES, SF_MOVE, SF_LINK, SF_REALPATH };
typedef struct { uint64_t pages,free,ticks,disk,available; uint32_t session,pid; } SfStatsInfo;
enum { SF_NIC_VIRTIO, SF_NIC_E1000, SF_NIC_RTL8139 };
typedef struct {
    uint64_t rx,tx;
    uint32_t address,mask,gateway,dns;
    uint8_t mac[6],driver,index;
    uint64_t rx_packets,tx_packets,rx_group,tx_group,rx_dropped,tx_dropped;
    uint32_t mtu;
} SfNic;
enum { SF_SOCKET_POLL=0x100, SF_SOCKET_RESOLVE=0x101 };
enum { SF_FIONREAD=0x541b, SF_FIONBIO=0x5421 };
typedef struct { uint64_t handle; uint16_t events,revents; uint32_t reserved; } SfPoll;
/* SfSocket sendmsg/recvmsg use the LP64 Linux layouts. */
typedef struct { uint64_t base,len; } SfIoVec;
typedef struct {
    uint64_t name;
    uint32_t namelen,pad;
    uint64_t iov,count,control,clen;
    uint32_t flags,pad2;
} SfSocketMessage;
typedef struct {
    uint64_t bytes, position;
    uint32_t attributes, type, inode, links, access, modified;
} SfInfo;
typedef struct {
    uint64_t offset;
    char name[256];
} SfDir;
typedef struct {
    uint64_t path,cwd,argv,env,stdio[3];
    uint32_t suspended,inherit;
} SfSpawnInfo;
