# Networking on SF

`make boot`, `make sfos`, `./run.sh sfos` and `./run.sh exe` connect a virtio network adapter to QEMU user networking. The Linux and NT interfaces use the same lwIP instance. QEMU normally supplies address `10.0.2.15`, gateway `10.0.2.2` and resolver `10.0.2.3` via DHCP. The small shell and regression images boot offline.

`SF_DNS=IPv4` overrides the DHCP resolver when packing an external boot disk. An optional `:port` selects the destination UDP port for the in-kernel Winsock resolver. Linux `/etc/resolv.conf` uses the address with the standard DNS port. Set `SF_FORWARD=host_port:guest_port` on `./run.sh sfos` or `./run.sh exe` to forward one TCP port on host loopback. See [WinMNG](winmng.md) for a working server example.

Winsock supports IPv4 stream and datagram sockets, nonblocking I/O, `select`, `WSAPoll`, single-address DNS A lookups, `getaddrinfo` and `GetAddrInfoW`. `GetAdaptersAddresses` exposes the DHCP prefix, gateway and resolver. The raw IPv4 interface accepts protocol numbers 1 through 254. The stack supplies the IPv4 header on send and includes it on receive. Payloads are limited to 1,480 bytes. IPv6, `IP_HDRINCL` and IP fragmentation are unsupported. QEMU user networking also limits which protocols can leave the guest.

Winsock can restart a TCP listener while connections from its previous run are in `TIME_WAIT`. A second default socket still gets `WSAEADDRINUSE` (10048) if a live listener owns the address. `SO_REUSEADDR` remains off by default. SF also checks for a matching connection before connecting a bound socket.

## Verification

Run `make -j8 test-winsock` for a MinGW program on a temporary volume. It checks DNS, a missing name, raw IPv4 on guest loopback, conflicting TCP listeners and a restart after FIN. It then downloads a fresh response from a host HTTP server. `make test-net` runs the Linux tests with Alpine, including ICMP echo. `make test-tls` runs Linux curl against an ephemeral HTTPS origin and checks certificate rejection. The local servers bind to `127.0.0.1` and use ephemeral ports.
