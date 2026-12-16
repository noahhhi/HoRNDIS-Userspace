# Contributing

Bug reports must follow the [bug-reporting workflow](docs/BUG_REPORTING.md). Reproduce the problem, create a fresh report with **HoRNDIS → Details → Save Diagnostic Report…** or `horndis diagnostics FILE`, review it, and attach it to the required upload field in the GitHub bug form. Blank external issues are disabled. A screenshot or raw `/var/log/horndis.log` alone is not sufficient.

## Local checks

Run the full check on macOS before opening a pull request.

```sh
Scripts/build-release --check
```

This runs the native tests, checks CLI help and the manual, builds both
architectures, and verifies the staged installation, PKG and ZIP in a temporary
directory. It leaves `build/` and `dist/` alone. For a quick test during
development, run `make -j4 test`.

GitHub Actions runs this check only for pull requests from forks. Same-repository
pull requests skip the job. Branch and tag pushes do not run any builds.

## Hardware and runtime

Keep USB protocol parsing independent from Objective-C frameworks where practical, include parser tests for malformed lengths and offsets, and do not add restricted Apple entitlements or kernel extensions.

For an optional hardware check, build with `make build/usb-device-tests`. Connect one Android phone with RNDIS tethering enabled and pause HoRNDIS in the menu bar. Run `build/usb-device-tests --device` as the logged-in user. It checks DHCP offers, completed writes, cancellation and reopening the device. Resume HoRNDIS afterwards and verify that macOS obtains a DHCP lease.

For throughput changes, alternate baseline and candidate runs on the same phone and USB connection. Bind the local TCP test to the tether interface, verify payload length and digest in both directions, and report the median throughput and agent CPU seconds per 100 MiB. Check simultaneous traffic, idle wakeup, reconnect and status updates separately. A large USB write must respect the phone's negotiated packet count, byte limit and alignment.

Keep the Swift/AppKit status process optional and unprivileged. It must not become part of the packet data path, and menu actions must not introduce recurring administrator prompts. Use system frameworks and SF Symbols instead of third-party UI dependencies.

## Preparing a release

Update the Makefile version, app version and bundle build number together.
From the clean candidate commit, run `Scripts/build-release <version>` with a
numeric version such as `0.3.11`. It runs the same checks against a Git archive
of HEAD and saves the universal PKG, ZIP and their SHA-256 files in
`dist/v<version>/`. Existing output is preserved. The script never installs,
pushes, tags or publishes anything.

Test the exact package on a Mac with a tethered Android device. Before tagging,
compare the saved `.source-tree` with `git rev-parse 'HEAD^{tree}'` on the
merged main branch. Rebuild and retest if they differ. Publish the four
verified files from the Mac with `gh release create --verify-tag` and curated
notes. Download them again, compare checksums and update the Homebrew Cask
with the SHA-256 of the published PKG.
