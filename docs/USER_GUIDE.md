# HoRNDIS Userspace Guide

## Requirements

- macOS 11 or later on Apple silicon or Intel.
- An Android device that exposes a supported RNDIS USB control/data pair.

  Some newer phones use CDC-NCM or CDC-ECM for USB tethering. macOS supports both natively, so you don’t need to install HoRNDIS for those phones.
- A data-capable USB cable.
- Administrator authorization once when installing or upgrading the network service.

HoRNDIS runs in user space rather than as a kernel extension, so users do not need to reduce boot security or disable SIP.

## Install

```sh
brew install --cask noahhhi/tap/horndis
```

Or install the package directly:

1. Download the universal `.pkg` from [GitHub Releases](https://github.com/noahhhi/HoRNDIS-Userspace/releases).
2. Try to open the downloaded `.pkg`.
3. If macOS blocks it, open **System Settings → Privacy & Security**.
4. Click **Open Anyway** for the HoRNDIS package.
5. Enter an administrator password when prompted, then complete the installation.

> [!IMPORTANT]
> This project currently uses a free Apple Developer account, which cannot provide the paid Developer ID certificate required to sign and notarize the installer for public distribution. macOS may therefore block the first launch until you approve it with **Open Anyway**. You do not need to disable SIP or reduce system security.

If `/Library/PrivilegedHelperTools` is missing, the installer recreates it with
the standard root-owned permissions before installing the helper. No manual
directory preparation is required.

Enable **USB tethering** in Android settings. The service will discover the RNDIS interfaces automatically while leaving a separate ADB interface available.

## Menu bar

The app uses standard macOS bundle localization and follows the system or per-app language selection. Included languages are English, Simplified Chinese, Traditional Chinese, Japanese, Korean, French, German, Spanish, Brazilian Portuguese, Italian, and Russian. Change the per-app language in **System Settings → General → Language & Region → Applications**, then reopen HoRNDIS Status.

The status item uses Apple SF Symbols and is deliberately compact by default:

- connection state;
- connected Android device name and current duration on one row;
- Ethernet bytes successfully sent and received during this USB session;
- administrator authorization only when installation or repair is required;
- a checked USB Tethering menu command;
- a checked Launch at Login menu command;
- a Details item that opens a system submenu at the side.

Opening Details shows a native side submenu containing the DHCP address, feth interface, device MAC, service process ID, last service detail, service-log access, a diagnostic-report save action, and a guided bug-report action.

The status item is a native macOS template symbol, and the menu uses dynamic system colors. Both follow the current light or dark appearance automatically, including menu bars whose appearance differs from the app appearance.

On every supported release from macOS 11 onward, HoRNDIS uses AppKit's standard `NSStatusItem`, `NSMenu`, and `NSMenuItem`. AppKit owns the menu's exterior shape, material, shadow, spacing, highlight, selected accent color, checkmarks, keyboard behavior, accessibility, light/dark appearance, and Details submenu animation. HoRNDIS does not draw or clip a replacement menu and does not become the foreground app while the menu is open.

When authorization is valid, the compact summary shows no authorization row. If the root-owned network helper or its LaunchDaemon configuration is missing, incorrectly owned, writable by non-root users, or invalid, the menu reports **Authorization: Required** with a shield and adds the text-only **Authorize and Install…** action directly below it without repeating that icon. The action uses the standard macOS administrator authentication dialog to execute only the fixed `horndis service install` command bundled with the app. HoRNDIS never receives or stores the password. The equivalent terminal workflow is `horndis install`.

The two checked commands rely on AppKit's standard checkmark and do not add a second leading image. Details relies on the native submenu arrow, and Quit relies on its `⌘Q` shortcut. The root-summary SF Symbols use AppKit's off-state image slot, which aligns them with the native checkmarks without marking those information rows as checked or creating a separate image column. Details-submenu information retains ordinary semantic SF Symbols in its independent menu. In the traffic row, the leading symbol is the upload arrow itself; the title starts with the transmitted total and then shows the explicit `↓` received marker.

Clearing the checkmark beside **USB Tethering** pauses the RNDIS bridge but keeps the background service available. Selecting it again restores the checkmark, resumes discovery, and connects when Android USB tethering is enabled. It cannot turn on Android's tethering setting remotely.

While a device is connected, HoRNDIS also watches the bridge interface's IPv4 address. If macOS removes the address — for example after a VPN connects or disconnects and reorders the network configuration — HoRNDIS requests a fresh DHCP lease automatically within about fifteen seconds; no manual restart is needed.

The menu bar app reads `/var/run/horndis/status.json` every two seconds while closed and every second while its menu is visible. It updates the existing native menu item titles, enabled states, checkmarks, and submenu rows in place instead of rebuilding the open menu. It does not inspect packet contents or send telemetry. The runtime directory, status file, and control socket are accessible only to the current console user and root. Connection requests go to `/var/run/horndis/control.sock` and also receive a peer-UID check.

## Command-line status

```sh
horndis status
horndis diagnostics ~/Desktop/HoRNDIS-Diagnostics.txt
horndis probe
scutil --nwi
tail -f /var/log/horndis.log
```

`horndis status` and menu Details show the selected macOS-facing interface. Use that name with `ifconfig` or `ipconfig getsummary`.

If the menu bar app has been quit, reopen it from Applications, Launchpad, or
Spotlight, or run `horndis start`. Use `horndis stop` to hide it without
disabling login startup, and `horndis restart` after troubleshooting. Run
`horndis help` or `man horndis` for the complete command reference.

The Network settings panel lists **HoRNDIS USB**, backed by the actual `bridge<number>` interface carrying DHCP and USB traffic. Menu Details and `horndis status` show that same interface. Pause/disconnect clears its address; reconnect restarts DHCP. The service remains listed while disconnected, is reused on restart, and is removed on uninstall.

Registration uses private macOS bridge configuration APIs resolved at runtime. If unavailable or unsafe to apply, HoRNDIS logs the reason and falls back to the direct feth path, which is not listed in Network settings. This feature still requires testing on each supported macOS version. The bridge only receives a newly created feth member, never Wi-Fi, Thunderbolt, or a physical adapter. Existing bridge members prevent reuse or removal. Use the HoRNDIS menu to pause/resume; Network settings cannot switch Android tethering on.

## Stuck at Configuring DHCP

Current builds re-enable the selected macOS-facing feth interface and restart the DHCP client after every successful USB/RNDIS connection. This also covers reconnects after boot, login, sleep, cable changes, and Android tethering changes; no new administrator prompt is required.

If an older installed build remains at **Configuring DHCP** after the device name appears, its one-time boot DHCP setup may have been cleared by macOS before the phone connected. Restore that session with:

```sh
sudo ifconfig feth99 up
sudo ipconfig set feth99 DHCP
```

Then turn Android USB tethering off and on. Upgrade or reinstall HoRNDIS to obtain the automatic per-connection repair. If a current build still has no address, use the interface printed by `horndis status` with `ipconfig getsummary <interface>` and inspect `/var/log/horndis.log`; the menu should report a DHCP-refresh error rather than remain indefinitely in the configuring state when the privileged refresh itself fails.

## Upgrade

```sh
brew update
brew upgrade --cask horndis
```

Only reinstalling the privileged service requires administrator authorization. Normal boot, reconnect, menu-bar use, and login startup are silent. The resident root process is a minimal supervisor; USB and RNDIS processing runs under the current console user. See [Privilege model](PRIVILEGE_MODEL.md).

## Uninstall

```sh
horndis uninstall
brew uninstall --cask horndis
```

## Testing the phone path

When Wi-Fi or a VPN remains active on the Mac, bind diagnostics to the USB interface:

```sh
ping -b <interface> 8.8.8.8
```

Replace `<interface>` with the value printed by `horndis status`.

VPN applications using fake-IP DNS can return an address reachable only through their tunnel. A failed interface-bound request to that fake address does not indicate an RNDIS failure. Compare the system resolver with the Android DHCP DNS server when diagnosing this case.

For a bug report, reproduce the problem and immediately save a fresh diagnostic report from menu Details or with `horndis diagnostics FILE`. Review the file, then attach it to the required upload in the GitHub bug form. See [Reporting a bug](BUG_REPORTING.md) for the full workflow and privacy details, and [Known limitations](LIMITATIONS.md) before reporting a compatibility problem.
