# HoRNDIS Userspace

<p align="center">
  <a href="README.md">English</a> |
  <a href="README.zh-CN.md">简体中文</a>
</p>

HoRNDIS runs the Android USB tethering data path in user space rather than the kernel, so it works on modern macOS without disabling System Integrity Protection (SIP).

[User guide](docs/USER_GUIDE.md) · [Report a bug](docs/BUG_REPORTING.md) · [Privilege model](docs/PRIVILEGE_MODEL.md) · [Known limitations](docs/LIMITATIONS.md) · [Menu UI contract](docs/MENU_UI_GUIDELINES.md)

> **Preview:** HoRNDIS provides RNDIS support and has been tested with a Pixel 4 XL.
>
> Some newer Android phones use CDC-NCM or CDC-ECM for USB tethering. macOS supports both protocols natively, so you don’t need to install HoRNDIS for those phones.

Current reference test: Apple Silicon Mac running macOS 27.0, Pixel 4 XL running Android 13, RNDIS interfaces 0/1 alongside ADB interface 2. USB initialization, DHCP, ARP, aggregated RNDIS frames, ICMP, and bidirectional TCP payloads are covered by local or device tests.

## Install

### Homebrew

```sh
brew install --cask noahhhi/tap/horndis
```

### Package installer

1. Download the universal `.pkg` from [GitHub Releases](https://github.com/noahhhi/HoRNDIS-Userspace/releases).
2. Try to open the downloaded `.pkg`.
3. If macOS blocks it, open **System Settings → Privacy & Security**.
4. Click **Open Anyway** for the HoRNDIS package.
5. Enter an administrator password when prompted, then complete the installation.

> [!IMPORTANT]
> This project currently uses a free Apple Developer account, which cannot provide the paid Developer ID certificate required to sign and notarize the installer for public distribution. macOS may therefore block the first launch until you approve it with **Open Anyway**. You do not need to disable SIP or reduce system security.

The installer recreates `/Library/PrivilegedHelperTools` with the standard
root-owned permissions if that system directory is missing; no manual directory
preparation is required.

Enable **USB tethering** on Android, then verify:

```sh
horndis probe
horndis status
curl https://ifconfig.me
```

The launch daemon waits when no phone is connected and reconnects automatically after USB hot-plug or tethering mode changes. Its log is `/var/log/horndis.log`.

The native menu keeps its summary to three rows: connection state, Android device plus duration, and session TX/RX totals. Authorization stays out of the normal summary and appears only when installation or repair is required. **USB Tethering** and **Launch at Login** use the system checkmark without a second leading icon; **Details** uses its native submenu arrow, and Quit uses its keyboard shortcut. If the privileged service is missing, an **Authorize and Install…** row invokes the standard macOS administrator authentication dialog for the fixed bundled installer command. Visible values refresh every second. Open the native **Details** side submenu for the IP address, interface, device MAC, service PID, service log, a privacy-preserving diagnostic-report generator, and the required-log bug-report flow. Normal checked commands talk only to a local Unix socket and never ask for an administrator password. The UI uses AppKit `NSStatusItem`, `NSMenu`, `NSMenuItem.state`, native submenus, SF Symbols, and system-owned geometry/dynamic colors on macOS 11 and later; its implementation and visual acceptance rules are documented in the [menu UI contract](docs/MENU_UI_GUIDELINES.md).

The menu bar app follows the macOS system or per-app language setting through standard bundle localization. It includes English, Simplified Chinese, Traditional Chinese, Japanese, Korean, French, German, Spanish, Brazilian Portuguese, Italian, and Russian. On supported macOS releases, choose a different language for **HoRNDIS Status** in **System Settings → General → Language & Region → Applications**, then reopen the app.

The traffic row uses its leading SF Symbol as the upload arrow, then places the transmitted total and explicit `↓` received marker in the title. This removes the duplicated upload symbol and shifts the remaining traffic content left without changing other rows.

To remove it:

```sh
horndis uninstall
brew uninstall --cask horndis
brew untap noahhhi/tap
```

Universal manual ZIP archives are also attached to GitHub Releases for advanced use.

## Why this exists

The original [HoRNDIS](https://github.com/jwise/HoRNDIS) is a kernel extension. Current macOS releases require reduced security or disabled SIP to load legacy, unnotarized kernel code. HoRNDIS Userspace instead keeps the RNDIS data path outside the kernel, so it can run on modern macOS without reducing boot security or disabling SIP.

HoRNDIS Userspace uses APIs already shipped by macOS:

```text
Android RNDIS control + bulk endpoints
             ↕
        IOUSBHost.framework
             ↕
     user-space RNDIS transport
             ↕
       BPF ↔ feth peer pair
             ↕
 SystemConfiguration / DHCP adapter
             ↕
       macOS TCP/IP stack

unprivileged data agent
             ↕
  read-only status + local control socket
             ↕
      AppKit menu bar status
```

- `IOUSBHost` claims only the RNDIS control and data interfaces. ADB stays on its separate USB interface.
- The data agent queues four USB reads and up to eight writes. If the phone supports multipacket transfers, a write can carry up to four frames from one BPF read. A single frame goes out immediately.
- A paired `feth` device gives macOS a normal Ethernet interface while BPF exchanges raw frames with the daemon. HoRNDIS exclusively creates an unused pair, preferring `feth99`/`feth98` and scanning downward if another application already owns either name.
- The network adapter first uses public `SystemConfiguration`. Current macOS does not expose dynamically cloned feth devices there, so it falls back to the system `ipconfig` DHCP client and recreates that temporary service on every connection.
- The RNDIS implementation runs in user space rather than as a kernel extension, so no recovery-mode change or SIP change is required.
- The root supervisor configures the interfaces and passes one open BPF descriptor to a data agent running as the current console user. The agent can request a DHCP refresh or network suspension. Switching users ends the previous session.
- USB discovery, RNDIS parsing, packet forwarding, runtime status, and menu control all execute in that unprivileged data agent. The root supervisor does not parse device-controlled traffic.
- The optional menu bar process is also unprivileged and isolated from the data path. Quitting it cannot disconnect the USB network.

Administrator authorization is required only to install, upgrade, or remove the root-owned LaunchDaemon. It can be requested with `horndis install` in a terminal or from **Authorize and Install…** in the menu bar. At each boot the privileged setup lasts only long enough to create the network capability; reboot, login, sleep/wake, USB reconnect, and normal menu use require no further authorization. See the [privilege model](docs/PRIVILEGE_MODEL.md).

## Commands

```text
horndis install               authorize once and install/start both components
horndis uninstall             remove both persistent components
horndis start|stop|restart    control only the menu bar app
horndis status                show network, connection, and menu status
horndis diagnostics [FILE]    create a privacy-preserving diagnostic report
horndis probe                 list RNDIS/CDC USB networking functions
horndis usb-test              initialize RNDIS without creating a network interface
sudo horndis run              run in the foreground
sudo horndis service install  install and start the launch daemon
sudo horndis service uninstall
horndis --version
horndis help [command]
man horndis
```

The bridge automatically selects two absent `feth<number>` names, preferring `feth99` for macOS and `feth98` for the daemon, then `feth97`/`feth96`, and so on. It never adopts an existing interface. Root launch environments can override the pair with `HORNDIS_HOST_INTERFACE` and `HORNDIS_TRANSPORT_INTERFACE`; both variables must be set together to distinct names that do not already exist. `horndis status` and menu Details show the selected macOS-facing interface.

## Development

Requirements: macOS 11 or later, Xcode Command Line Tools or Xcode, and GNU Make. macOS 11–14 and Intel builds are best-effort compatibility targets; the current hardware validation is listed at the top of this document.

End-user Homebrew and Release installations use the prebuilt universal `.pkg`; the following commands are only for developing or testing the project from source.

```sh
make
make test
./build/horndis probe
./build/horndis usb-test
sudo ./build/horndis run
```

Run the full local check with a recent Xcode. It tests the native build and
verifies the universal PKG and ZIP without installing them.

```sh
Scripts/build-release --check
```

GitHub Actions checks pull requests from forks. Maintainers [build and publish releases locally](CONTRIBUTING.md#preparing-a-release).

## Compatibility and long-term design

The project deliberately separates four concerns: USB discovery, network protocol framing, the macOS Ethernet backend, and service installation. RNDIS framing has portable unit tests; USB access is isolated in `USBTransport.mm`; the feth/BPF backend is isolated in `VirtualEthernet.cpp`.

That boundary makes the likely future paths incremental:

1. Add a `utun` layer-3 backend if Apple ever removes the feth cloner; ARP/DHCP adaptation would live only in that backend.
2. Replace the current feth DHCP compatibility path with the `utun` backend or a small built-in DHCP adapter.
3. Add an optional libusb transport if IOUSBHost behavior diverges on a future macOS release.

RNDIS currently supports Android gadget layouts `e0/01/03`, `02/02/ff`, and `ef/04/01`, paired with a CDC data interface. Reports for other Android vendors are welcome.

## Troubleshooting

Before opening a bug, reproduce it and create a fresh report with **HoRNDIS → Details → Save Diagnostic Report…** or `horndis diagnostics FILE`. The GitHub bug form requires that report as a `.txt`, `.log`, or `.zip` upload, and blank external issues are disabled. See [Reporting a bug](docs/BUG_REPORTING.md).

- `cannot claim ... interface`: stop another RNDIS driver or application that owns interfaces 0/1. ADB on interface 2 is compatible.
- Menu stuck at **Configuring DHCP** after the device appears: current builds automatically raise the selected feth interface and restart DHCP on every connection. With an older build, run `sudo ifconfig feth99 up` followed by `sudo ipconfig set feth99 DHCP`, toggle Android USB tethering off/on, then upgrade or reinstall HoRNDIS for the permanent fix. If a current build still fails, use the interface printed by `horndis status` with `ipconfig getsummary <interface>` and inspect `/var/log/horndis.log` for the explicit DHCP-refresh error.
- Another application already uses `feth98` or `feth99`: current builds skip the occupied pair automatically and report the selected interface in status/Details. HoRNDIS never reconfigures or removes the pre-existing interfaces.
- `cannot copy the privileged helper: No such file or directory`: upgrade to v0.3.8 or later and retry. Current installers securely recreate a missing `/Library/PrivilegedHelperTools` directory before copying the helper.
- The Homebrew Cask and release `.pkg` update the privileged helper and menu LaunchAgent as part of package installation; no local compiler is used.
- To keep Wi-Fi active while testing the phone path, bind the socket with `ping -b <interface> 8.8.8.8`, replacing `<interface>` with the value printed by `horndis status`.
- Android VPN apps normally do not share their tunnel through native USB tethering. If the phone's underlying Wi-Fi cannot access a destination without its VPN, that destination will also be unavailable to the Mac.
- On rooted Android builds where DHCP and ICMP work but TCP stalls, inspect `dumpsys tethering` for conntrack/BPF errors. The Android BPF offload can be disabled for diagnosis with `device_config put connectivity override_tether_enable_bpf_offload false`; delete that property to restore the device default.

## License

This release is distributed under the [MIT + NO CLAUDE License (MITNC-1.0)](LICENSE), a custom source-available license, not the MIT License. It excludes Anthropic and the other parties defined in Section 2, including for use, training, and evaluation.

This change does not alter the licenses for older releases (including [v0.3.11](https://github.com/noahhhi/HoRNDIS-Userspace/blob/v0.3.11/LICENSE)) or for the separate [original HoRNDIS project](https://github.com/jwise/HoRNDIS).
