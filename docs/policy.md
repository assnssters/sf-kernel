# SF process policy

Set `SF_POLICY` to the path of a JSON file on the host when building an external boot disk. The boot archive carries the rules. A guest file in the writable volume cannot select a different policy. The default configuration allows all operations covered here.

```json
{
  "mode": "enforce",
  "deny": {
    "*": ["raw", "wx"],
    "/Windows/Apps/example.exe": ["disk-write", "registry-write"],
    "/usr/bin/example": ["network", "mount"]
  }
}
```

```sh
SF_POLICY=policy.json ./run.sh sfos
SF_POLICY=policy.json ./run.sh exe ./example.exe
make test-policy
```

Use `audit` for serial log entries without blocking operations. Use `enforce` for denials with the process ID and image path. Labels match the resolved, case-sensitive guest VFS path at exec. The wildcard applies to all processes. Children inherit the accumulated denials across fork, threads, script interpreters, `CreateProcess` and further execs. Failed execs restore the previous set.

| Permission | Operation restricted |
| --- | --- |
| `disk-write` | Writable opens and changes to the persistent filesystem, including writes through inherited descriptors. Scratch storage on tmpfs stays writable. |
| `network` | IPv4 sockets, socket I/O and the kernel DNS resolver. Local socket pairs stay available. |
| `raw` | Raw IP sockets, including ICMP. |
| `wx` | Simultaneous write and execute access on ELF or PE sections and application memory pages. |
| `mount` | Mounting and unmounting tmpfs. |
| `registry-write` | Creating registry keys and setting values. |

The checks run in SF's kernel. The host `sfrun` backends use Linux permissions. SF currently implements these specific process restrictions. It has no SELinux policy binary support, inode labels, or complete confinement of interprocess communication. A copy of a binary under a new name has a different path label. Use `*` for restrictions that need to cover every executable.
