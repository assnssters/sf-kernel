# Networking on SF

`make boot`, `make sfos`, `./run.sh sfos` and `./run.sh exe` connect one adapter to QEMU user networking. On x86-64, `SF_NIC` selects the emulated device at launch. All three drivers are built into the same kernel.

| `SF_NIC` | Driver | Windows adapter description |
| --- | --- | --- |
| `virtio` (default) | [VirtIO PCI](../kernel/virtio_net.c) | VirtIO Ethernet |
| `e1000` | [Intel 82540EM](../arch/x86_64/e1000.c) | Intel 82540EM |
| `rtl8139` | [Realtek RTL8139](../arch/x86_64/rtl8139.c) | Realtek RTL8139 |

```sh
SF_NIC=e1000 SF_FORWARD=8765:8765 ./run.sh sfos
make boot ROOTFS=alpine.tar.gz SF_NIC=rtl8139
```

Linux and Windows share one lwIP instance and the `sf0` Ethernet interface. `GetAdaptersAddresses` and `GetIfTable2` report the selected device and its MAC address. If several adapters are present, SF selects the first supported model in the table's order. The PCI probe covers bus 0, function 0 on QEMU `pc`. ARM64 `virt` uses VirtIO MMIO. The small shell and regression images boot offline.

QEMU normally supplies address `10.0.2.15`, gateway `10.0.2.2` and resolver `10.0.2.3` via DHCP. Look for `[net] sf0` and `[net] DHCP` in the serial log. With a card present, SF waits up to three seconds for the initial lease and continues DHCP in the background if needed.

`SF_DNS=IPv4` overrides the DHCP resolver when packing an external boot disk. An optional `:port` selects the destination UDP port for the in-kernel Winsock resolver. Linux `/etc/resolv.conf` uses the address with the standard DNS port. Set `SF_FORWARD=host_port:guest_port` on `./run.sh sfos` or `./run.sh exe` to forward one TCP port on host loopback. See [WinMNG](winmng.md) for a working server example.

Winsock supports IPv4 stream and datagram sockets, nonblocking I/O, `select`, `WSAPoll`, single-address DNS A lookups, `getaddrinfo` and `GetAddrInfoW`. `GetAdaptersAddresses` exposes the DHCP prefix, gateway and resolver. The raw IPv4 interface accepts protocol numbers 1 through 254. The stack supplies the IPv4 header on send and includes it on receive. Payloads are limited to 1,480 bytes. IPv6, `IP_HDRINCL` and IP fragmentation are unsupported. QEMU user networking also limits which protocols can leave the guest.

Winsock can restart a TCP listener while connections from its previous run are in `TIME_WAIT`. A second default socket still gets `WSAEADDRINUSE` (10048) if a live listener owns the address. `SO_REUSEADDR` remains off by default. SF also checks for a matching connection before connecting a bound socket.

## Inspect the guest network

In Alpine, run `busybox ifconfig -a` and `busybox route -n`. The [Linux interface queries](../kernel/ifconfig.c) expose `lo` (index 1) and the active `sf0` (index 2). Socket ioctls support `SIOCGIFCONF`, name and index conversion, flags, IPv4 address, netmask, broadcast address, MTU and MAC. `/proc/net/dev` reports packet and byte counts. `/proc/net/route` lists the connected subnet and default gateway after DHCP. An offline boot has only `lo` and no Ethernet routes.

The read-only [NETLINK_ROUTE implementation](../kernel/rtnetlink.c) handles link, address and IPv4 route queries from BusyBox, iproute2 and `getifaddrs()`. In SFOS, try `ip a` and `ip route`. Installing `iproute2` puts the distribution's `ip` ahead of the `/.sfbin` fallback in `PATH`. View device attributes under `/sys/class/net/sf0`.

On Windows, `GetAdaptersAddresses` and `GetIfTable2` share the Ethernet index, description, MAC, MTU and link rate. E1000 reports 1 Gbit/s and RTL8139 reports 100 Mbit/s. Legacy VirtIO has no negotiated speed and uses the NDIS unknown-rate value. `GetIfTable2` includes the connection state, byte counts, unicast and non-unicast packet counts and discards. The Windows tables currently report only the physical adapter.

## Socket I/O

Linux `ioctl`, Winsock `ioctlsocket` and synchronous `WSAIoctl` support `FIONBIO` and `FIONREAD`. `FIONREAD` returns the queued stream bytes. For datagrams Linux returns the first message size and Winsock returns the total queued bytes. Use `poll` or `WSAPoll` to distinguish an empty message from an empty queue.

`sendmsg`, `recvmsg`, `writev` and `readv` preserve datagram boundaries across buffers. Windows supports synchronous `WSASend`, `WSASendTo`, `WSARecv` and `WSARecvFrom`. An undersized buffer sets Linux `MSG_TRUNC` or returns Winsock `WSAEMSGSIZE`. UDP payloads are limited to 1,472 bytes.

Linux Unix-domain sockets support streams and datagrams, `socketpair`, abstract and pathname addresses, and `SCM_RIGHTS` for up to eight files, pipes, memfds or eventfds. Names are held in memory and released when the last reference to the bound socket closes. Local datagrams can carry up to 64 KiB each. Datagram receive queues hold at most 128 messages or 128 KiB of payload.

## Verification

`make -j8 test-nics` boots Alpine and a MinGW client on each of the three x86-64 adapters. Both download a fresh HTTP response with 256 KiB of test data to exercise ring reuse. Alpine verifies SHA-256 and Winsock checks every byte and the adapter counters. Logs are in `build/network*.log` and `build/winsock*.log`.

For a single adapter use `make test-net SF_NIC=e1000` or `make test-winsock SF_NIC=rtl8139`. Both tests check scatter/gather UDP, empty datagrams and truncation. The Linux test also runs `ifconfig`, `route`, DNS and ICMP echo. The Windows test includes DNS, a missing name, raw IPv4 on guest loopback, conflicting TCP listeners and a restart after FIN. `make test-tls` runs Linux curl against an ephemeral HTTPS origin and checks certificate rejection. The local servers bind to `127.0.0.1` and use ephemeral ports.
