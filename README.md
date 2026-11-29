# Quark-cli

**Quark-cli** is a terminal-based, C99 "port" of [Quark.NET](https://github.com/DefenderOfHyrule/Quark.NET), which is itself a rewrite of the [Java-based Quark by XorTroll](https://github.com/XorTroll/Goldleaf). Quark-cli is Leaflet's (and Goldleaf's) USB and network host client/dedicated server software for people who would rather stay at the command line than use a GUI.

It replaces the desktop window with a TUI (or no UI at all, with `--daemon`) and ships as a single native executable.

## Downloading Quark-cli

You can download the latest release of Quark-cli for your operating system from the [releases](https://github.com/DefenderOfHyrule/Quark.NET-cli/releases/latest) page, refer to the table below for the platform-specific release naming scheme.

| Platform             | Release name                      |
|----------------------|-----------------------------------|
| Windows x64          | `quark-cli-windows-x86_64.exe`    |
| Windows arm64        | `quark-cli-windows-arm64.exe`     |
| Linux x64            | `quark-cli-linux-x86_64`          |
| Linux arm64          | `quark-cli-linux-aarch64`         |
| Linux (x64, arm64)   | `quark-cli-linux-universal`       |
| macOS (x64, arm64)   | `quark-cli-osx-universal`         |
| FreeBSD x64          | `quark-cli-freebsd-x86_64`        |
| FreeBSD arm64        | `quark-cli-freebsd-aarch64`       |
| FreeBSD (x64, arm64) | `quark-cli-freebsd-universal`     |
| NetBSD x64           | `quark-cli-netbsd-x86_64`         |
| NetBSD arm64         | `quark-cli-netbsd-aarch64`        |
| NetBSD (x64, arm64)  | `quark-cli-netbsd-universal`      |
| OpenBSD x64          | `quark-cli-openbsd-x86_64`        |
| OpenBSD arm64        | `quark-cli-openbsd-aarch64`       |
| OpenBSD (x64, arm64) | `quark-cli-openbsd-universal`       |

> [!NOTE]
> Each Linux, FreeBSD, NetBSD and OpenBSD build also has a `-universal` variant that picks the right architecture for you at launch.

## Using Quark-cli

Follow the [Platform-specific setup](#platform-specific-setup) below for your operating system. Once done, follow the instructions below:

1. Launch Quark-cli from a terminal with `./quark-cli`.
1. Press `A` to add the folder(s) containing your game dumps as **content paths** so the Switch can browse these folders on your PC later.
1. Launch [Leaflet](https://github.com/DefenderOfHyrule/Leaflet) on your Switch.
1. Navigate to `Install from Quark` from Leaflet's main menu and select `USB` or `Wireless (LAN)`, depending on which method you want to use to browse content on your PC.

> [!NOTE]
> Please make sure you've plugged in your Switch *before* pressing `USB`, and make sure you add a new host with your PC's IP address (displayed in Quark-cli) if you want to connect to Quark-cli wirelessly.

| Key       | Action                                                          |
|-----------|-----------------------------------------------------------------|
| `A`       | Add a content path                                              |
| `D`       | Remove the selected content path                                |
| `Up/Down` | Move the content path selection                                 |
| `S`       | Open Settings                                                   |
| `X`       | Install the USB access rule (only shown if it is still needed)  |
| `L`       | Clear the log                                                   |
| `?`       | About                                                           |
| `Q`       | Quit                                                            |

Run `./quark-cli --daemon` instead if you want a headless host with no UI. See [Running headless](#running-headless) below.

## Platform-specific setup

### Windows (x64 & arm64)

For Windows, you will need to install a USB driver for USB functionality to work. To do this, follow the instructions below:

1. Plug your Switch (running Leaflet) into your PC via USB,
1. Open a terminal window and run `quark-cli-windows-x86_64.exe` or `quark-cli-windows-arm64.exe` (depending on your computer's architecture),
    > If you get a SmartScreen popup, click `More info` and click `Run anyway`. This popup happens because the app is unsigned.
1. Press `X` in the Quark-cli window (or run it with `--install-perms` instead),
1. Press `Yes` on the UAC (admin) prompt that appears.

The x64 build installs [libusbK](https://github.com/mcuee/libusbk), the arm64 build installs [WinUSB](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/winusb) instead, which comes with every Windows install.

Once you've done this, you can continue with [Using Quark-cli](#using-quark-cli).

> [!NOTE]
> **Allowing Quark-cli through the Windows Defender firewall**
>
> **Network:** Regarding network functionality, you will just need to allow Quark-cli through Windows Defender firewall when Windows prompts you to either allow or deny it from having network access when you run it for the first time.

### Linux (x64 & arm64)

For Linux,

1. Plug your Switch (running Leaflet) into your PC via USB,
1. Open a terminal window and run `quark-cli-linux-(architecture)`,
    > You'll need to make the executable executable first. To do this, enter the following command: `chmod +x /path/to/quark-cli-linux-(architecture)` (replacing /path/to with the actual path to the executable).
1. Press `X` in the Quark-cli window,
1. Fill in your sudo (or root) password when asked,
1. Unplug and replug your Switch to pick up the new rule.

Once you've done this, you can continue with [Using Quark-cli](#using-quark-cli). If relevant, you may also need the firewall rule below.

> [!NOTE]
> **Manual alternative:** if you'd rather set up the udev rule yourself instead of using the `X` key, enter the following commands in a terminal window from the root of the repository:
>
> ```
> sudo cp 99-quark-cli.rules /etc/udev/rules.d/
> sudo groupadd -f quark
> sudo usermod -aG quark $USER
> sudo udevadm control --reload-rules && sudo udevadm trigger
> ```
>
> The rule also uses `uaccess`, so on most systemd distributions you won't need to log out and back in. If it still doesn't work, do so. You can also skip all of this and run Quark-cli as root.

> [!NOTE]
> **Setting up the firewall rule to allow network access**
>
> **Network:** Some distributions (notably EndeavourOS) require port 2313 to be open in the firewall. With firewalld this is done by running the following commands:
>
> ```
> sudo firewall-cmd --add-port=2313/tcp --permanent
> sudo firewall-cmd --reload
> ```
>
> If you use UFW, you'd run the following commands:
>
> ```
> sudo ufw allow 2313/tcp
> sudo ufw reload
> ```
>
> Do note that Fedora and Ubuntu-based distributions typically do not require this.

### macOS (x64 & arm64)

For macOS,

1. Plug your Switch (running Leaflet) into your mac via USB,
1. Open a terminal window and run `quark-cli-osx-universal` (run `chmod +x` on it first if needed).

Once you've done this, you can continue with [Using Quark-cli](#using-quark-cli).

Regarding network functionality, you typically do not need to change anything.

### FreeBSD, NetBSD & OpenBSD (x64 & arm64)

For the BSDs,

1. Plug your Switch (running Leaflet) into your PC via USB,
1. Open a terminal window and run the `quark-cli-(os)-(architecture)` release (run `chmod +x` on it first if needed),
1. Press `X` in the Quark-cli window to install the access rule for your OS (or run it with `--install-perms` instead),
1. Unplug and replug your Switch to pick up the new rule.

Once you've done this, you can continue with [Using Quark-cli](#using-quark-cli). You can also skip the access rule and run Quark-cli as root.

> [!NOTE]
> FreeBSD uses a devd rule, NetBSD a devpubd hook and OpenBSD a hotplugd hook. All of them are generated for you.

## Running headless

```sh
./quark-cli --daemon
```

This runs the same USB and network host with no TUI. Turning on `Launch on boot` in Settings makes Quark-cli start itself in this mode every time you log in.

> [!NOTE]
> `Launch on boot` is available on Linux, macOS and Windows. It is not available on the BSDs.

On Windows, `Launch on boot` registers a scheduled task (one UAC prompt) that starts the daemon at every login with no console window. A tray icon shows it is running: double-click it, or right-click and choose **Open Quark-cli**, to open the TUI in its own window. The daemon releases the USB device and the TCP port while the TUI is open and takes them back when you close it. **Quit** stops the daemon.

## Other commands

| Command                | What it does                                                           |
|------------------------|------------------------------------------------------------------------|
| `--install-perms`      | Installs the USB access rule or driver without opening the TUI         |
| `--test-usb`           | Initializes libusb and scans for devices, no Switch needed             |
| `--about`, `--version` | Prints version information                                             |
| `--help`               | Prints the list of commands                                            |

## Building from source

On Linux you need libusb's development files first (`sudo apt install libusb-1.0-0-dev` on Debian/Ubuntu). Then run the command below in a terminal window from the root of the repository:

```sh
make
```

On FreeBSD, NetBSD and OpenBSD use `gmake` instead, since the Makefile uses a few GNU Make extensions.

| OS                | Packages to install first                                |
|-------------------|----------------------------------------------------------|
| FreeBSD           | `pkg install gmake`                                      |
| NetBSD            | `pkg_add gmake libusb1`                                  |
| OpenBSD           | `pkg_add gmake libusb1--`                                |

macOS needs nothing extra, libusb is embedded into the binary at link time. Windows has no Makefile, it is only built through the release script below.

To build every release at once, run:

```sh
bash build-releases.sh
```

Releases will be written to the `releases` folder in the root of the repository. Pass `--only=linux`, `--only=macos`, `--only=freebsd` or `--only=windows` to build just one of them, and set `QUARK_CLI_VERSION` to stamp a version number:

```sh
QUARK_CLI_VERSION=1.2.0 bash build-releases.sh
```

| Target                 | Needs                                                         |
|------------------------|---------------------------------------------------------------|
| Linux x64/arm64        | libusb-1.0-0-dev, aarch64-linux-gnu-gcc                       |
| macOS universal        | `bash fetch-macos-sdk.sh` once                                |
| FreeBSD x64/arm64      | clang + lld                                                   |
| Windows x64            | `gcc-mingw-w64-x86-64-posix`                                  |
| Windows arm64          | [llvm-mingw](https://github.com/mstorsjo/llvm-mingw)          |

> [!NOTE]
> NetBSD and OpenBSD are not built by `build-releases.sh`. The CI and release workflows build them natively inside a VM of each OS.

> [!NOTE]
> The Windows arm64 build compiles and links, but has not been tested on real hardware.

Code signing the macOS build is optional, set any of these variables to enable it:

| Variable                     | What it does                          |
|------------------------------|---------------------------------------|
| `APPLE_SIGN_ID`              | codesign identity, on a real Mac      |
| `APPLE_P12`/`APPLE_P12_PW`   | sign from any host via rcodesign      |
| `APPLE_NOTARY_KEY`           | notarize after signing                |
| `APPLE_NOTARY_PROFILE`       | notarytool profile, on a real Mac     |

<details>
<summary><b>Rebuilding the prebuilt Windows libraries</b></summary>

`libs/windows/{x64,arm64}/libwdi.a` and `libs/windows/{x64,arm64}/libusb-1.0.a` are prebuilt and checked in, the same way `libs/macos/libusb-quark.dylib` is. To rebuild them:

```sh
curl -sfL -o libusbK-bin.7z \
  https://github.com/mcuee/libusbk/releases/download/V3.1.0.0/libusbK-3.1.0.0-bin.7z
7z x -olibusbK-bin libusbK-bin.7z
LIBUSBK_BIN="$PWD/libusbK-bin/libusbK-3.1.0.0-bin/bin"
for arch in amd64 x86; do
  cp "$LIBUSBK_BIN/sys/$arch/WdfCoInstaller01009.dll" \
     "$LIBUSBK_BIN/sys/$arch/WdfCoInstaller1009.dll"
done

git clone --depth 1 https://github.com/pbatard/libwdi
cd libwdi && bash bootstrap.sh
./configure --host=x86_64-w64-mingw32 --disable-32bit --with-wdfver=1009 \
  --with-libusbk="$LIBUSBK_BIN" CC=x86_64-w64-mingw32-gcc-posix
make -j"$(nproc)"
cp libwdi/.libs/libwdi.a <this repo>/libs/windows/x64/libwdi.a
cp libwdi/libwdi.h <this repo>/libs/include/libwdi/libwdi.h

mkdir -p /tmp/empty && cd libwdi && make distclean
./configure --host=aarch64-w64-mingw32 --disable-32bit --with-wdfver=1009 \
  --with-userdir=/tmp/empty CC=aarch64-w64-mingw32-clang
sed -i 's/-Wl,--add-stdcall-alias //' Makefile libwdi/Makefile
make -C libwdi libwdi.la -j"$(nproc)"
cp libwdi/.libs/libwdi.a <this repo>/libs/windows/arm64/libwdi.a

curl -sfL -o libusb.tar.bz2 \
  https://github.com/libusb/libusb/releases/download/v1.0.27/libusb-1.0.27.tar.bz2
tar xf libusb.tar.bz2 && cd libusb-1.0.27
./configure --host=x86_64-w64-mingw32 CC=x86_64-w64-mingw32-gcc-posix \
  --disable-shared --enable-static --prefix="$PWD/install-x64"
make -j"$(nproc)" && make install
cp install-x64/lib/libusb-1.0.a <this repo>/libs/windows/x64/libusb-1.0.a

make distclean
./configure --host=aarch64-w64-mingw32 CC=aarch64-w64-mingw32-clang \
  --disable-shared --enable-static --prefix="$PWD/install-arm64"
make -j"$(nproc)" && make install
cp install-arm64/lib/libusb-1.0.a <this repo>/libs/windows/arm64/libusb-1.0.a
```

Use the `-posix` variant of the x64 MinGW compiler (`gcc-mingw-w64-x86-64-posix` on Debian/Ubuntu), it is the only one with a real `-lpthread`. GCC has no Windows/arm64 target, which is why the arm64 build uses llvm-mingw. Put its `bin/` on your `PATH` (or under `~/.local/share/llvm-mingw`, which `build-releases.sh` also checks).

</details>

## Config file

Content paths and preferences are stored as JSON in `quark-cli-config.json` at:

| Platform    | Path                                                                   |
|-------------|------------------------------------------------------------------------|
| Linux/BSD   | `$XDG_CONFIG_HOME/quark-cli` (usually `~/.config/quark-cli`)           |
| macOS       | `~/Library/Application Support/quark-cli`                              |
| Windows     | `%APPDATA%\quark-cli`                                                  |

## Known limitations

- Selecting a single file (`SelectFile`) is not supported. The desktop app opens a native file dialog for this, which a terminal has no equivalent of, so Quark-cli answers with "cancelled" instead.
- `Launch on boot` is not available on the BSDs.

## Protocol

Quark-cli implements the same GLCI/GLCO 4 KB block protocol as Quark.NET:
- **USB**: VID `0x057E` / PID `0x3000`, bulk EP `0x01` (out) / EP `0x81` (in)
- **TCP**: port `2313`, same command framing

All 18 command IDs supported (drive listing, stat, file read/write, special paths, file picker, console ID). See `include/cf.h` and `include/cmdblock.h` for the details.

## Credits

Based on [Quark.NET](https://github.com/DefenderOfHyrule/Quark.NET) (desktop ap) by DefenderOfHyrule and the original Java [Quark](https://github.com/XorTroll/Goldleaf) by XorTroll. Project layout and build system come from [OmniRCM-cli](https://github.com/DefenderOfHyrule/OmniRCM-cli).
