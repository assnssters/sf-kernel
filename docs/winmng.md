# Running WinMNG on SFOS

Use the Windows AMD64 executable and a fresh SFOS 1.1 volume. From the kernel checkout run

```sh
make -j8 build/sfos/boot.img
SF_FORWARD=8765:8765 WIN_APPS=./winmng.exe ./run.sh sfos
```

In the guest, run

```sh
cd /Windows/Apps
./winmng.exe
```

Follow the first-run prompts, then open `http://127.0.0.1:8765/` on the host. `SF_FORWARD` maps one host TCP port on loopback to the guest port. Without it, the guest can still use the network and access its own server. Ctrl+C returns to Bash. Use `exit` on tty1 to flush the volume and shut down.

For an existing installation with WinMNG on the volume, omit `WIN_APPS`. `SFOS_DIR` selects the directory containing `rootfs.ext4`. `SFOS_FS` selects the initial image for new volumes. The supplied program and guest data stay outside the repository.

## Run WinMNG as a Windows service

Complete the first run in Bash, then stop the console instance with Ctrl+C to release port 8765. Register the service once, from the guest. Keep the space after `binPath=` and the single quotes around the Windows command line.

```sh
sc.exe create WinMNG binPath= 'C:\Apps\winmng.exe --windows-service --root C:\Users\root\.winmng'
sc.exe qc WinMNG
sc.exe start WinMNG
sc.exe interrogate WinMNG
sc.exe query WinMNG
```

`4 RUNNING` and a nonzero PID indicate that WinMNG reported readiness. Open `http://127.0.0.1:8765/` on the host. The service runs in a separate process with its own process group, `C:\Windows\System32` as the working directory and standard streams connected to `/dev/null`. See `/root/.winmng/winmng.log` for application errors. A second live listener on the same port can cause Winsock error 10048.

```sh
sc.exe stop WinMNG
sc.exe start WinMNG
sc.exe query
sc.exe config WinMNG start= auto
sc.exe qc WinMNG
exit
```

`stop` waits for `1 STOPPED` with PID 0. The next `start` gets a fresh PID and can reuse the port immediately. `config` changes the startup setting for the next boot. You can also add `start= auto` to the original `create` command. Check `qc` for `START_TYPE: 2`. SFOS stores definitions in `/Windows/System32/config/SFServices` on the guest volume.

On the next `./run.sh sfos`, use the same volume and port forwarding. Pass `WIN_APPS` again if it supplied the EXE. In the guest, run `sc.exe query WinMNG` and wait for `4 RUNNING` before opening the URL. Automatic services start alongside the terminal sessions. A missing executable leaves its service stopped with error 2. Direct `./run.sh exe` launches and boots with a `CMD` other than `/.sfinit` skip automatic startup.

Use `sc.exe config WinMNG start= disabled` to block starts and `sc.exe config WinMNG start= demand` to return to manual startup, the default. `sc.exe delete WinMNG` removes the registration. Stop the service first so that you can reuse its name once the last open handle closes. Deleting a registration preserves the application's files and profile.

Exiting tty1 sends `SERVICE_CONTROL_SHUTDOWN` to services that accept it, including WinMNG. Services that only accept `SERVICE_CONTROL_STOP` receive that instead. The kernel gives all services a shared five-second grace period, terminates any remaining service processes, then flushes the volume. Look for `[scm] shutdown WinMNG exit=0` on the serial console.

The [local service manager](../kernel/scm.c) supports up to 16 `SERVICE_WIN32_OWN_PROCESS` definitions. It accepts eight additional arguments through `StartService`, independent of the arguments in `binPath`. The dispatcher must connect within 30 seconds. A new checkpoint extends a pending start or stop by 30 seconds. One control can be in flight per service, with a 30-second reply deadline. `pause` and `continue` require support from the service. WinMNG accepts `stop` and `interrogate`. Dependencies, shared processes, custom accounts, driver services and remote management are unsupported.

## Reproducing the check

```sh
make -j8 test-services
make -j8 test-winmng WINMNG=/path/to/winmng.exe SFOS_FS=../sfos/build/sfos.ext4
```

`test-services` uses a [MinGW service and controller](../tests/services.c) and a temporary ext4 volume. The `core` CI job runs it without WinMNG. Six boots cover access rights, ANSI and Unicode calls, enumeration, control delivery, abnormal exits, timeouts, [policy inheritance](policy.md) and deletion. The automatic startup test fills all 16 registrations, checks shutdown and stop notifications, and reads back a file written by the shutdown handler after unmount. Logs are in `build/services-*.log`.

`test-winmng` uses a disposable SFOS volume and the executable you supply. It checks imports and `--help`, runs `./winmng.exe` in Bash and supplies random input for initial setup. Both boots exercise the console listener, Ctrl+C, service restarts, HTTP responses and PIDs. The first shutdown leaves WinMNG running to test the shutdown notification. After reboot the host checks HTTP before any manual start. It verifies that setup does not repeat, the SHA-256 of `config.json` stays the same and `e2fsck -fn` succeeds after each shutdown. The last query after deletion must return 1060. See `build/winmng.log` and `build/winmng-reboot.log`.

SFOS maps `C:\Users\root` to `/root`, so WinMNG can reuse `/root/.winmng` on existing volumes. The system DLLs are available at `C:\Windows\System32` and the legacy `C:\System32`. Both paths resolve to `/Windows/System32`. `C:\Program Files`, `C:\ProgramData` and the profile's `AppData` directories are writable on the guest volume.

The WinMNG 2 release with SHA-256 `20fa0afd3e33a04e25c29b0e46a9f999cccbfe59cf6a610ca3ce301da09eca25` resolved 288 of 288 distinct imports. Requests to `/` returned 303 to `/login`. All eleven login pages returned 200 with 1,816 bytes each. These checks cover startup, service control and serving the login page. They do not exercise every imported API, authenticated operations, remote desktop or sound capture.
