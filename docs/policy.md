# SF process policy

Set `SF_POLICY` to the path of a JSON file on the host when building an external boot disk. The boot archive carries the rules. A guest file in the writable volume cannot select a different policy. The default configuration allows all operations covered here.

```json
{
  "mode": "enforce",
  "deny": {
    "*": ["raw", "wx"],
    "/Windows/Apps/example.exe": ["disk-write", "registry-write", "service-control"],
    "/usr/bin/example": ["network", "mount"]
  }
}
```

```sh
SF_POLICY=policy.json ./run.sh sfos
SF_POLICY=policy.json ./run.sh exe ./example.exe
make test-policy
make test-services
```

Use `audit` for serial log entries without blocking operations. Use `enforce` for denials with the process ID and image path. Labels match the resolved, case-sensitive guest VFS path at exec. The wildcard applies to all processes. Children inherit the accumulated denials across fork, threads, script interpreters, `CreateProcess` and further execs. Failed execs restore the previous set.

| Permission | Operation restricted |
| --- | --- |
| `disk-write` | Writable opens and changes to the persistent filesystem, including writes through inherited descriptors and Windows shared mappings. Scratch storage on tmpfs stays writable. |
| `network` | IPv4 sockets, socket I/O and the kernel DNS resolver. Local socket pairs stay available. |
| `raw` | Raw IP sockets, including ICMP. |
| `wx` | Simultaneous write and execute access on ELF or PE sections and application memory pages. |
| `mount` | Mounting and unmounting tmpfs. |
| `registry-write` | Creating registry keys, setting values and changing service definitions. |
| `service-control` | Creating, reconfiguring, deleting, starting or sending controls to Windows services. Listing and querying services remain available with the corresponding handle rights. |

For a Windows section backed by persistent storage, the kernel checks `disk-write` when creating or opening it for shared writes, mapping a writable view and writing changes back. A child that inherits a writable handle still needs permission to map shared writes. `VirtualProtect` cannot upgrade a read-only view to shared write access. `FILE_MAP_COPY` keeps changes private. Pagefile-backed RAM and tmpfs mappings remain writable. `make test-policy` verifies both modes by reading the backing file from the unmounted volume.

The [Windows service manager](winmng.md#run-winmng-as-a-windows-service) checks the calling process even when it has a full-access handle. Creating, changing or deleting a service also requires `registry-write` and, on an external volume, `disk-write`. Only the manager writes the service database. A service can report its own state through its registered dispatcher.

The manager stores the accumulated restrictions of the processes that created and reconfigured each service. They survive a reboot on the same volume. Each start combines that set with the launcher's restrictions and the current rules for the service executable. The current boot's `audit` or `enforce` mode governs these checks.

For automatic starts the launcher is `/.sfinit` (PID 1). Denying it `service-control` in enforce mode leaves automatic services stopped with Win32 error 5. Its shell sessions inherit that restriction too. `make test-services` checks this case, persistence of a network restriction and inheritance of the launcher's `wx` restriction. Only the kernel can issue the system shutdown notification.

The checks run in SF's kernel. The host `sfrun` backends use Linux permissions. SF currently implements these specific process restrictions. It has no SELinux policy binary support, inode labels, or complete confinement of interprocess communication. A copy of a binary under a new name has a different path label. Use `*` for restrictions that need to cover every executable.
