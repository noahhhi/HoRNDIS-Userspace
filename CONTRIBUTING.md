# Contributing

Bug reports must follow the [bug-reporting workflow](docs/BUG_REPORTING.md). Reproduce the problem, create a fresh report with **HoRNDIS → Details → Save Diagnostic Report…** or `horndis diagnostics FILE`, review it, and attach it to the required upload field in the GitHub bug form. Blank external issues are disabled. A screenshot or raw `/var/log/horndis.log` alone is not sufficient.

Before opening a pull request:

```sh
make clean
make
make test
```

Keep USB protocol parsing independent from Objective-C frameworks where practical, include parser tests for malformed lengths and offsets, and do not add restricted Apple entitlements or kernel extensions.

For an optional hardware check, build with `make build/usb-device-tests`. Connect one Android phone with RNDIS tethering enabled and pause HoRNDIS in the menu bar. Run `build/usb-device-tests --device` as the logged-in user. It checks DHCP offers, completed writes, cancellation and reopening the device. Resume HoRNDIS afterwards and verify that macOS obtains a DHCP lease.

For throughput changes, alternate baseline and candidate runs on the same phone and USB connection. Bind the local TCP test to the tether interface, verify payload length and digest in both directions, and report the median throughput and agent CPU seconds per 100 MiB. Check simultaneous traffic, idle wakeup, reconnect and status updates separately. A large USB write must respect the phone's negotiated packet count, byte limit and alignment.

Keep the Swift/AppKit status process optional and unprivileged. It must not become part of the packet data path, and menu actions must not introduce recurring administrator prompts. Use system frameworks and SF Symbols instead of third-party UI dependencies.
