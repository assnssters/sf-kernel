#pragma once
#include <stdint.h>

/* Private interface shared by kernel32 and the SF NT subsystem. */
enum SfPathOp { SF_CWD, SF_CHDIR, SF_FULL, SF_INFO, SF_MKDIR, SF_RMDIR, SF_DELETE, SF_MODE, SF_TIMES, SF_MOVE, SF_LINK, SF_REALPATH, SF_SYMLINK, SF_BINARY, SF_SEARCH };
enum SfConsoleOp { SF_CONSOLE_GET_MODE, SF_CONSOLE_SET_MODE, SF_CONSOLE_SIZE, SF_CONSOLE_HANDLER,
                   SF_CONSOLE_FLUSH, SF_CONSOLE_CHECK_OUTPUT, SF_CONSOLE_CHECK_INPUT,
                   SF_CONSOLE_ATTACH, SF_CONSOLE_FREE, SF_CONSOLE_PROCESSES, SF_CONSOLE_PENDING };
enum SfKeyOp { SF_ENUM_VALUE, SF_ENUM_KEY, SF_DELETE_VALUE, SF_DELETE_KEY, SF_CLEAR_TREE, SF_DELETE_TREE };
enum SfWindowOp { SF_WINDOW_PEEK, SF_WINDOW_POP, SF_WINDOW_NEXT, SF_WINDOW_QUERY, SF_WINDOW_CLOSE };
typedef struct { uint32_t serial,pid,tid,handle; } SfWindowId;
typedef struct {
    uint64_t pages,free,ticks,disk,available;
    uint32_t session,pid,processes,threads,handles;
} SfStatsInfo;
#define SF_VOLUME "Volume{00000000-0000-0000-0000-000000000001}"
enum { SF_SNAP_CREATE, SF_PROCESS_FIRST, SF_PROCESS_NEXT, SF_THREAD_FIRST, SF_THREAD_NEXT };
typedef struct { uint32_t pid,parent,threads; char name[192]; } SfProcessEntry;
typedef struct { uint32_t tid,pid; } SfThreadEntry;
/* Native x64 VM_COUNTERS_EX. The base structure ends before private_bytes. */
typedef struct {
    uint64_t peak_virtual,virtual_size;
    uint32_t faults,pad;
    uint64_t peak_working,working,peak_paged,paged,peak_nonpaged,nonpaged,commit,peak_commit,private_bytes;
} SfVmCounters;
enum { SF_NIC_VIRTIO, SF_NIC_E1000, SF_NIC_RTL8139 };
typedef struct {
    uint64_t rx,tx;
    uint32_t address,mask,gateway,dns;
    uint8_t mac[6],driver,index;
    uint64_t rx_packets,tx_packets,rx_group,tx_group,rx_dropped,tx_dropped;
    uint32_t mtu;
} SfNic;
enum { SF_SOCKET_POLL=0x100, SF_SOCKET_RESOLVE=0x101, SF_SOCKET_MIB };
enum { SF_TCP_TABLE, SF_UDP_TABLE, SF_TCP_STATS, SF_UDP_STATS };
/* RFC 1213 state numbers. Both addresses and ports are in network order. */
typedef struct { uint32_t state,local,port,remote,peer_port; } SfTcpRow;
typedef struct { uint32_t local,port; } SfUdpRow;
typedef struct {
    uint32_t algorithm,rto_min,rto_max,max_conn,active,passive,failed,resets,established;
    uint32_t received,sent,retransmits,errors,out_resets,count;
} SfTcpStats;
typedef struct { uint32_t received,unbound,errors,sent,count; } SfUdpStats;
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
enum { SF_SPAWN_SUSPENDED=1, SF_SPAWN_DETACHED=2, SF_SPAWN_EXPLICIT_STDIO=4 };
typedef struct {
    uint64_t path,cwd,argv,env,stdio[3];
    uint32_t flags,inherit;
} SfSpawnInfo;
