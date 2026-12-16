# Privilege Model

HoRNDIS uses one administrator-authorized installation and does not persist an administrator password. Reboot, login, USB hot-plug, Android tethering changes, pause/resume, and menu-bar startup do not request authorization again.

## Why any root component remains

On macOS, `/dev/bpf*` is `root:wheel` with mode `0600`, and only the super-user may create or modify network interfaces. HoRNDIS needs both operations to connect a user-space USB implementation to the macOS TCP/IP stack.

Changing BPF device permissions, adding a broad passwordless sudo rule, or installing a setuid executable would widen access more than a fixed LaunchDaemon and is intentionally avoided.

## Process boundary

```text
root LaunchDaemon supervisor
  ├─ select and exclusively create an unused feth pair
  ├─ register an owned Network Service/bridge (direct feth fallback)
  ├─ start system DHCP on the selected macOS-facing interface
  ├─ open and bind one BPF descriptor
  └─ fork + exec, pass that descriptor and a private control channel
                    │
                    ▼
console-user data agent
  ├─ IOUSBHost discovery and interface ownership
  ├─ RNDIS initialization and parsing
  ├─ Ethernet frame forwarding through inherited BPF
  ├─ atomic runtime status
  └─ authenticated local pause/resume control

console-user Swift menu bar
  └─ read status and request pause/resume
```

Before `exec`, the child drops root privileges and takes the console user's UID and primary group. It receives one open BPF descriptor. The private channel accepts two one-byte requests, refresh DHCP and suspend networking. Neither carries interface names, command arguments or packet content. USB parsing stays in the user process.

After RNDIS initialization, the agent flushes old frames and waits for the supervisor to acknowledge the DHCP request. That acknowledgement means the DHCP client has started. Obtaining a lease can take longer. The supervisor checks actual bridge membership when reconnecting or repairing a lost lease, since macOS can change it asynchronously.

This per-session handshake prevents a boot-order race in which macOS networking clears the temporary DHCP state after the LaunchDaemon's initial setup but before an Android device connects. If the privileged refresh fails, the data agent publishes an error and retries instead of leaving the menu indefinitely at **Configuring DHCP**.

Automatic selection prefers `feth99`/`feth98`, then scans downward in odd/even pairs. A pair is eligible only when both names are absent. HoRNDIS never adopts, reconfigures, or destroys an interface that already existed; it removes only the pair created by the current supervisor. Explicit environment overrides remain available but must name two absent, distinct `feth<number>` interfaces.

The supervisor watches for console changes, agent exit and channel activity. At a user switch it stops the old agent, suspends networking and reclaims the runtime directory. It clears the directory ACL and removes the previous status and control entries before assigning the directory to the next console user with mode `0700`.

Status and control endpoints use mode `0600`. The publisher creates a new file relative to the open directory, sets ownership through the file descriptor and atomically renames the result. A dedicated control thread checks the peer's UID and verifies that the agent still belongs to the active console user. A menu observation requests an immediate snapshot and keeps one-second updates active for three seconds. The menu renews this request while open.

## Installation lifecycle

`horndis install` delegates exactly one operation to `sudo horndis service install`; the Homebrew Cask and GitHub Release package perform the same operation inside the administrator-authorized Installer process. That privileged step:

1. ensure `/Library/PrivilegedHelperTools` exists as `root:wheel` with the
   standard `01755` permissions, creating it when absent;
2. copy the exact executable to `/Library/PrivilegedHelperTools/io.github.noahhhi.horndis`;
3. set root ownership and non-writable executable permissions;
4. install the root-owned LaunchDaemon plist;
5. bootstrap the service.

The Homebrew command-line path's password is handled by `sudo`, while the package path uses macOS Installer authorization. The menu app provides a third entry point: it verifies that the helper and LaunchDaemon plist are root-owned, non-writable by ordinary users, and structurally valid; when they are not, **Authorize and Install…** asks the macOS Security Agent to run only the fixed bundled `horndis service install` command. HoRNDIS never reads or stores a credential in any path. The LaunchDaemon supplies persistence, so storing credentials in a script, Skill, Keychain lookup, environment variable, or sudoers exception is unnecessary. The menu LaunchAgent runs as the console user and needs no additional authorization.

## Remaining risk

The owned **HoRNDIS USB** Network Service uses a registered bridge with a
feth member registered in both runtime and system bridge preferences. The member
is removed from both on pause/close and restored on connection, so System Settings
can determine the real bridge status. Bridge registration uses dynamically resolved private
SystemConfiguration APIs, with direct feth fallback if unavailable or unsafe.
The preferences session is locked and uses the default system domain. Bridge
options record ownership and the service ID; existing members prevent reuse or
removal. The supervisor never attaches physical network interfaces. A second
fixed, argument-free request clears DHCP and lowers the owned feth pair after
disconnect/pause; channel closure also suspends the network after an agent crash.

The supervisor is still a root process and the feth/BPF backend depends on macOS behavior that Apple does not promise as a stable public ABI. Its input surface is deliberately small and fixed, but it is not equivalent to a formally sandboxed or Apple-entitled DriverKit component.

A future backend could replace BPF/feth with a suitable public unprivileged API if Apple provides one. The current source separates USB, RNDIS, Ethernet, service, control, and UI layers to keep that migration bounded.
