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

## Reproducing the check

```sh
make -j8 test-winmng WINMNG=/path/to/winmng.exe SFOS_FS=../sfos/build/sfos.ext4
```

The test creates a disposable volume, checks PE imports, launches `--help` and runs the application from Bash. A fresh first run uses random test input. The host requests the redirect and three complete login pages over independent TCP connections. The test then interrupts the program, shuts down the guest and checks ext4. It boots the same volume again and checks that setup does not repeat and the SHA-256 of `config.json` stays the same. See `build/winmng.log` and `build/winmng-reboot.log`.

SFOS maps `C:\Users\root` to `/root`, so WinMNG can reuse `/root/.winmng` on existing volumes. The system DLLs are available at `C:\Windows\System32` and the legacy `C:\System32`. Both paths resolve to `/Windows/System32`. `C:\Program Files`, `C:\ProgramData` and the profile's `AppData` directories are writable on the guest volume.

The WinMNG 2 release with SHA-256 `20fa0afd3e33a04e25c29b0e46a9f999cccbfe59cf6a610ca3ce301da09eca25` resolved 288 of 288 distinct imports. The first request returned 303 and all three login pages returned 200 with 1,816 bytes each. These checks cover startup and serving the login page. They do not exercise every imported API, authenticated operations, remote desktop or sound capture.
