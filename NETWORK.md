# W5500 UDP / TCP

## Configuration

Edit `Core/Network/net_config.h`, then rebuild and flash. No DHCP is enabled.

| Setting | Default |
| --- | --- |
| MAC | 02:48:37:50:00:01 (locally administered; unique per board) |
| Board IPv4 | 192.168.1.50 |
| Mask | 255.255.255.0 |
| Gateway / DNS | 192.168.1.1 |
| UDP local port | 5000 |
| UDP periodic destination | 192.168.1.100:5000 |
| TCP server | 192.168.1.50:5001, one simultaneous client |
| UDP status interval | 1000 ms (0 disables periodic status) |

Configure a test PC as 192.168.1.100/24 on the wired adapter, avoiding duplicate
addresses. Permit the chosen UDP/TCP ports in the PC firewall. A direct cable or
switch can be used. The gateway is needed only for traffic outside the subnet.
NET_UDP_ENABLE and NET_TCP_ENABLE can independently disable either service.
TCP idle clients are closed after NET_TCP_IDLE_MS; the server then listens again.

## Files and task ownership

- `w5500_port.c/.h`: SPI4 HAL callbacks, reset, VERSIONR check (0x04), link and SPI error handling.
- `Middlewares/Third_Party/ioLibrary_Driver`: official WIZnet driver; local port notes in PORTING.md.
- `net_task.c/.h`: static IPv4, UDP socket 0, TCP socket 1, reconnect/retry, TX queue.
- `net_protocol.c/.h`: frame packing, TCP frame length validation, echo/status replies.

Only netTask accesses the W5500/socket API. Other tasks use
`Net_SendUdp(type, sequence, payload, length)`; this copies a maximum 256-byte
payload to the queue without waiting, returning 0 if offline, invalid, or full.
Give callers at least 1 KB task stack when using this API with other local buffers.
The peer address comes from macros; command replies go to the actual sender.
Incoming commands are currently echo/status only. Add business commands and
queue them to their owning task instead of changing actuators in the network task.
Status reads key event flags without clearing them.

SPI4 is 8-bit, mode 0, MSB first, software NSS, NSSP disabled, 7.5 MHz. CS=PE1,
RESET=PE7, SCK=PE2, MISO=PE5, MOSI=PE6. CS/RESET idle high. RX/TX buffers use
polling SPI, not DMA. netTask has 3072 bytes stack and BelowNormal priority;
RX buffers are static. No-network startup retries without stopping CAN/key/LED tasks.
The RX/TX allocation is 2 KB per socket in each direction.

## Wire protocol

All multi-byte integers use network byte order (big endian).

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 2 | AA 55 |
| 2 | 1 | Version 01 |
| 3 | 1 | Type |
| 4 | 2 | Sequence |
| 6 | 2 | Payload length, 0..256 |
| 8 | variable | Payload |

UDP carries exactly one whole frame per datagram; invalid/oversized datagrams are
discarded. TCP frames can be split or combined across reads; invalid headers close
the connection. Responses preserve the request sequence. Neither protocol has
application authentication or encryption; this is a local-network development protocol.

| Request | Reply | Payload |
| --- | --- | --- |
| 01 echo | 81 | Echoes request payload |
| 02 status, empty payload | 82 | 30-byte status below |
| Other request / invalid status payload | FF | 01 = unsupported/invalid command |

Types with the high bit set are treated as responses and never answered, avoiding
response loops. Periodic UDP status uses type 82 and its own incrementing sequence.

Status payload: uptime ms (u32), key state bitmask (u8), key pending-event bitmask
(u8), CAN1/CAN2 queued counts (two u32), dropped counts (two u32), bus-off counts
(two u32). Key1 is bit 0. The counters are diagnostic snapshots, not a synchronized
measurement across tasks. CAN queue counts do not confirm bus ACK.

Example empty status request, sequence 1: `AA 55 01 02 00 01 00 00`.

## TCP OTA upload client

### SPI1 bootloader and SRAM application

The board's bootloader uses the existing SPI1 W25Q128JV wiring. It checks the
image size and link address before copying the image to AXI SRAM, then
checks its vector table and CRC-32 before starting it. The application
initializes the motor and network peripherals after the handoff.

After an ordinary EIDE build has generated `build/double_ffoc/builder.params`,
build the three separate images from the workspace root.

```powershell
powershell -NoProfile -ExecutionPolicy RemoteSigned -File .\tools\build_bootloader.ps1
```

| Output | Purpose |
| --- | --- |
| `build/bootloader/bootloader.hex` | Resident loader, linked at internal Flash address `0x08000000` |
| `build/ota_app/ota_app.bin` | Application linked at AXI SRAM address `0x24000000` |
| `build/ota_app/ota_app.bin.version.json` | Build version and matching BIN SHA-256 for automatic version entry |
| `build/ota_app/ota_app.slot` | Header and application for staging the initial image with a debugger |
| `build/provision/provision.hex` | Temporary SRAM program at `0x24060000` for installing that initial image |

The provisioner reads the staged `.slot` at `0x24000000`. It checks the
destination first, programs blank pages or accepts existing identical data,
and writes the manifest last. It leaves the current internal Flash image
available for a reset during bring-up. Back up the entire internal Flash
before replacing it with the resident loader. New slot 0 starts at
`0x180000` and its payload starts at `0x181000`. The old recovery image at
`0x100000` and the storage self-test at `0xFFF000` stay outside the ten
OTA slots.

The ten slots are numbered 0–9, use 512 KiB each and accept applications up
to 256 KiB. The board keeps the previous image and uses alternating 4 KiB
sectors at `0x0FE000` and `0x0FF000` for boot selection records. When all
ten slots contain images, a new upload uses the temporary region at
`0x680000`. SHA-256 verification must succeed before it replaces the
oldest eligible history entry by build time. The active, previous and
pending slots are protected. Earlier non-date versions sort first, in slot
order. A scratch record allows the copy to resume after a reset. The
pre-OTA recovery image remains in its own region.

The loader marks a candidate as trial before starting it, then starts IWDG.
The application confirms it after at least five seconds of healthy ADC
sampling and a ready W5500. A disconnected network cable does not by itself
fail this check. The watchdog continues to run after confirmation and is
serviced by the network task only while ADC sampling is healthy. A reset
before confirmation restores the prior active slot. A watchdog reset during
normal operation restores the previous slot when available. Volatile download
progress survives TCP disconnects while the board remains powered. A board
reset during an incomplete download requires starting that upload again.

The Windows interface has a `HEX 转 BIN…` action for offline conversion.
Select an Intel HEX file, then choose where to save the flat BIN. The
converter validates the HEX records, fills gaps with `0xFF`, and displays
the original start address. It also exports a version record dated from the
source HEX file. Conversion preserves the application link
addresses. A firmware linked for internal Flash still needs to be rebuilt
for SRAM if the OTA bootloader loads the application into SRAM to run it.

`tools/ota_upload.py` uses Python 3 and the standard library. Run the client
against the SRAM OTA application. The internal-Flash application target
continues to support the original echo and status commands.

```text
python tools/ota_upload.py --ip 192.168.1.50 info
python tools/ota_upload.py --ip 192.168.1.50 list
python tools/ota_upload.py --ip 192.168.1.50 upload build/ota_app/ota_app.bin
python tools/ota_upload.py --ip 192.168.1.50 rollback 0
```

On Windows, `.\tools\ota_upload.cmd` accepts the same arguments and can use the
EIDE Python runtime when the global `python` command is unavailable.
Double-click `tools\ota_gui.cmd` to open the Windows interface. Enter the IP and
port, query the device, select the `.bin` image, enter the version, and start
the upload. The progress bar tracks board-confirmed writes. The status and
log show the final boot confirmation or the board error.

The same window listens for the UDP FireWater stream on PC port 5002 and
filters packets by the board IP entered in the window. Set the PC's wired IP
to the firmware's UDP destination (default `192.168.1.100`). It displays
temperature, bus voltage, motor phase currents and measured speeds, and the
UDP tab exposes the 41 telemetry fields and accepts the first 41 fields of
legacy 47-field packets. Bus voltage is calculated as
`I9 * 33.0 / 65535`, matching the firmware's default divider and ADC reference.
The GUI marks readings stale after two seconds without a valid packet. Close
other receivers using UDP 5002 (such as VOFA) before retrying the GUI listener.

The default port is 5001 and upload target is `STM32H750VBT6`. Use the binary
image built for the board's intended bootloader and application link addresses.
Build versions use Beijing time in `YYYY-MM-DD HH:mm` format. Keep the
`.bin.version.json` file alongside its BIN to populate the version
automatically. For an existing BIN without a version file, the GUI and CLI
default to the BIN modification time in Beijing time. The CLI can also take
`--version "YYYY-MM-DD HH:mm"` for those BINs. The board rejects a different image with a
version already stored for the same minute.
The client sends the image bytes as-is and calculates their SHA-256. The digest
checks image integrity. Authenticate the image separately on the board before
permitting activation on deployed devices.

### OTA wire contract for the board implementation

Reuse the existing TCP framing. Every OTA reply echoes the request sequence and
sets bit 7 of the request type. Its first byte is the status code (0 = success,
nonzero = board-defined error). Fields in the table follow that status byte for
successful replies. Integers are big endian. A label is printable ASCII
(1–31 characters) in a 32-byte NUL-padded field. A digest is 32 raw SHA-256 bytes.

| Request | Request payload | Successful reply fields |
| --- | --- | --- |
| `0x10 INFO` | Empty | Model label, running version label, boot state u8, running image digest |
| `0x11 BEGIN` | Target model label, candidate version label, image length u32, candidate digest | Next committed image offset u32 |
| `0x12 DATA` | Image offset u32, then up to 128 image bytes | Next committed image offset u32 |
| `0x13 FINISH` | Candidate digest | Empty |
| `0x14 REBOOT` | Candidate digest | Empty |
| `0x15 FLAGS` | Empty | Phase, active, previous, candidate, reason and flags (u8 each), reset flags, committed offset and image size (u32 each) |
| `0x16 LIST` | Slot number u8 | Slot number and flags (u8 each), image size u32, version label and digest |
| `0x17 SELECT` | Slot number u8 | Empty |
| `0x18 ABORT` | Empty | Empty |

- `INFO` reports state 0 for idle, 1 for candidate pending, 2 for confirmed,
  and 3 for rolled back. Model, running version and digest describe the
  running application, including after rollback. An unknown running version
  can be an all-zero label and an unknown digest can be 32 zero bytes.
- `BEGIN` binds the current connection to the candidate. On reconnect,
  repeating the same manifest must preserve already committed data, including
  a fully received candidate. Reply with the committed byte offset, aligned to
  128 bytes except when it equals the image length. The board owns slot
  addresses and checks image size and the target model.
- `DATA` carries exactly 128 bytes except for the final chunk. Its offset is
  relative to the image start. Acknowledge it after the bytes and the updated
  committed offset can be recovered following a disconnect. The client
  reissues `BEGIN` to obtain the authoritative offset after a transport error.
- `FINISH` is repeatable for the same candidate. Read back and validate the
  entire image before reporting success and marking it pending. The bootloader
  must retain a bootable previous image until the new application passes its
  startup checks.
- `REBOOT` activates the validated candidate. Reply before resetting when
  possible. A lost reboot reply is resolved by reconnecting and polling
  `INFO`. The upload succeeds only when `INFO` reports confirmed and both
  the running version and digest match the uploaded image.
- `FLAGS` phases 0–4 mean stable, staged, armed, trial and rolled back.
  The rollback reason is 0 for none, 1 for watchdog, 2 for an unconfirmed
  reset, and 3 for an invalid image. Slot 255 means unset and slot 254
  denotes the separate recovery image. Runtime flag bits 0–6 report IWDG,
  motor inhibit, download active, image verified, reset queued, ADC healthy
  and W5500 ready. Bit 7 indicates a verified replacement is being copied
  from the temporary region.
- `LIST` flag bits 0–4 report a valid manifest, running, previous, candidate
  and a recorded failure. `SELECT` validates a historical image again and
  applies the same trial boot check as an upload. `ABORT` releases a staged
  or incomplete download without deleting confirmed images.

## Test

Run `python tools/net_check.py --self-test` for the PC codec test only.
With the board and PC connected, run:

```text
python tools/net_check.py --ip 192.168.1.50 --protocol both
```

The hardware test checks UDP echo/status and TCP echo/status, including split and
combined TCP frames. `g_netStats` exposes chipReady, linkUp, tcpConnected,
initialization failures, TX/RX errors and TX counters in the debugger. TCP TX counts
mean accepted by the hardware API; UDP TX counts mean SENDOK observed, neither
is an application-level acknowledgement from the remote program.

2026-11-17 validation: AC5 full rebuild passed (about 49 KB Flash); subsequent
port fixes also compiled successfully. `tools/net_check.py --self-test` passed.
This tests the PC codec, not the firmware parser or network hardware. J-Link did
not connect during this session, so this firmware has not been flashed and W5500
VERSIONR/link detection and end-to-end UDP/TCP tests remain unverified at that point.

Subsequent wired-network diagnosis: J-Link connected and the flash ER_IROM1 section
matched the current AXF. Seven tasks were running; chipReady=1, linkUp=1,
initFailures=0. Live W5500 registers confirmed VERSIONR=0x04, PHYCFGR=0xBF,
IP=192.168.1.50, mask=255.255.255.0, gateway=192.168.1.1 and
MAC=02:48:37:50:00:01. PC Intel Ethernet is 192.168.1.93/24, USB ASIX Ethernet
is 169.254.150.138/16. Ping to gateway succeeded, but board ping and UDP echo
timed out and the PC did not learn a board ARP entry. LAN port/VLAN and which PC
adapter connects to the board's switch still need confirmation. Periodic UDP
destination remains 192.168.1.100 and must be adjusted if using a different PC IP;
that destination does not determine whether the board answers ping.

Resolved: user confirmed the board connects through ASIX Ethernet 2 (interface 44).
Configured this adapter as 192.168.1.100/24 with no gateway, and added a persistent
192.168.1.50/32 on-link route through interface 44, retaining the Internet adapter
192.168.1.93. Ping succeeded with <1 ms RTT. Found and fixed the vendored recv()
nonblocking-data readiness ordering bug (see PORTING.md), then compiled and
flashed the corrected firmware. PC tests passed: UDP echo/status, TCP echo/status,
TCP split and combined frames. Attempts to independently listen for periodic UDP
on PC port 5000 failed because another process already owned 0.0.0.0:5000; that
listener was left untouched. Periodic packets can be viewed in the existing listener.

To restore this dedicated adapter to DHCP if no longer needed (administrator):
`netsh interface ipv4 set address name=44 source=dhcp`.
Remove the dedicated board route with:
`route delete 192.168.1.50 mask 255.255.255.255`.
