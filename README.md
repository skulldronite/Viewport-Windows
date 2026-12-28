# Viewport

Low-latency remote desktop for Windows PCs on the same local network.

Run **Viewport Host** on the PC you want to use, run **Viewport Client** on the PC you are
sitting at, and type the six-digit PIN. There are no accounts, no cloud service and no relay
server: the two PCs talk directly to each other.

Version 1.0.0

## Features

**Picture and sound**

- Hardware-encoded H.264 or H.265 video at up to 60 frames per second
- Choice of picture size, bitrate and encoder quality
- Optional full colour (4:4:4) for sharper coloured text
- Optionally match the host's screen resolution and zoom to the viewing PC, restored afterwards
- The host PC's sound, played on the viewing PC

**Control**

- Keyboard and mouse, windowed or full screen
- Buttons for Ctrl+Alt+Del and Lock
- Windows that run as administrator, sign-in prompts and the lock screen can be controlled

**Sharing**

- Shared clipboard: off, text and images, or everything (including copied files)
- Drag files and folders from the viewing PC onto the picture of the host's screen
- Send files and folders from the host back with the "Send To PC" window
- A log of what was sent from the host, kept in memory while Viewport Host runs

**Connection**

- Encrypted, and authenticated by a one-time PIN
- Reconnects by itself after a dropped connection, for up to 30 minutes
- Remembers the last ten PCs you connected to (never their PINs)

## Requirements

| | Host PC (controlled) | Viewing PC (client) |
|---|---|---|
| System | Windows 10 or 11, 64-bit | Windows 10 or 11, 64-bit |
| Graphics | Hardware H.264 or H.265 encoder (AMD, Intel or NVIDIA) | Hardware H.264 or H.265 decoder |
| Rights | Administrator | Standard user |

Both PCs must be on the same local network, reachable over IPv4. Port 45710 (TCP and UDP) is
used on the host. Nothing needs to be installed: each program is a single self-contained
executable.

Encoding and decoding have been tested on AMD, Intel and NVIDIA hardware. Testing so far has
been on Windows 10. See [Known limits](#known-limits) for what is untested.

## Getting started

### 1. On the host PC

1. Put the release folder anywhere and run `ViewportHost.exe`. Keep `ViewportDropTile.exe` in
   the same folder; it provides the "Send To PC" window.
2. Approve the Windows administrator prompt.
3. The window shows a PIN and the address to connect to.

While it runs, the host adds a temporary firewall rule (local subnet only) and a temporary
Windows service. Both are removed when you close it.

### 2. On the viewing PC

1. Run `ViewportClient.exe`.
2. Enter the **PC address** and **PIN** shown by the host.
3. Choose your options and press **Connect**.

The programs are not code-signed, so Windows may warn you before running them.

**Ctrl+Alt+Enter** switches between a window and full screen. In full screen, system keys such as
the Windows key and Alt+Tab go to the host. Ctrl+Alt+Del and Win+L always stay with the viewing
PC; use the buttons at the top of the picture for the host.

To finish, press **Disconnect** on either PC or close the picture window.

### The PIN

The PIN is six digits and is replaced after every connection made with it. **New PIN** replaces
it at any time. After five wrong attempts the host picks a new PIN and makes further attempts
wait, longer each time.

### Connection options

| Option | What it does |
|---|---|
| Picture size | Match this screen, the PC's full resolution, up to 1080p, or up to 720p |
| Bitrate | Automatic, or 10 to 80 Mbps |
| Video format | Automatic (H.265 where both PCs can), or H.264 |
| Quality | How hard the encoder works on each frame, from fastest to best picture |
| Match the PC's screen to this one | Changes the host's resolution and zoom for the session |
| Never stretch a smaller PC screen | Shows a small screen pixel for pixel |
| Full colour | Sharper coloured text, at a higher bitrate |
| Play the PC's sound on this PC | Sound from the host; volume keys then stay local |
| Keep this PC awake while streaming | Stops the viewing PC from sleeping |

### Clipboard

Set **Share the clipboard** before connecting.

| Setting | What is shared |
|---|---|
| Off | Nothing |
| Text and images (default) | Copied text and pictures, sent as soon as they are copied |
| Everything | Also other formats, files and folders, transferred when you paste |

With **Everything**, you can also tick **Send copied files right away**, so that files copied on
the viewing PC cross the network before you paste them. Large files then use your network as
soon as you copy them.

### Sending files

**Viewing PC to host:** drag files or folders onto the picture. They are saved where you drop
them (the desktop, an open folder or a folder icon), otherwise in the host's Downloads folder.

**Host to viewing PC:** use the **Send To PC** window on the host. Drag items onto it, or use
**Add files** and **Add folder**, then press **Send to PC**. They arrive in the viewing PC's
Downloads folder. With **Send dragged files immediately** ticked, dropped items are sent without
waiting.

- Closing the window keeps the list. The **Send To PC** button in Viewport Host opens it again.
- You are asked before closing would stop a transfer or lose unsent items.
- The list and the log are held in memory and cleared when Viewport Host closes.
- Existing files are never overwritten; a taken name gets " (2)", " (3)" and so on.
- If you cancel, files that arrived complete stay and the partial one is removed. If a transfer
  fails or the session ends, everything that transfer created is removed.

The option **Give "Send To PC" its own taskbar icon** separates that window from Viewport Host on
the taskbar.

## How it works

1. The viewing PC connects over TCP and both sides prove they know the PIN, without sending it.
2. The host captures its primary screen with DXGI Desktop Duplication and encodes it on the
   graphics chip.
3. Video, sound and input travel as encrypted UDP datagrams; control messages use TCP.
4. The viewing PC decodes with Direct3D 11 and shows each picture as soon as it is complete.
   A late picture is replaced by the next one rather than queued.
5. Clipboard files and dragged files use a separate TCP connection, so they do not hold up
   control messages.

Because Windows does not allow ordinary programs to control elevated windows or the sign-in
screen, the host runs a temporary service while its window is open. The service runs from a
locked folder under `%ProgramData%` that only administrators and the system can change.

## Technical information

| | |
|---|---|
| Language | C++23, Win32, Direct3D 11 |
| Video | H.264 / H.265; AMD AMF, Intel Quick Sync (oneVPL) or NVIDIA NVENC to encode; D3D11VA to decode |
| Audio | Opus, 48 kHz stereo, 256 kbps, WASAPI |
| Key exchange | CPace (ristretto255, SHA-512) from the PIN |
| Encryption | ChaCha20-Poly1305, separate keys per direction and channel, replay protection |
| Network | TCP and UDP port 45710, IPv4 |
| Compatibility | Host and client must use the same protocol version (currently 15) |
| Libraries | FFmpeg, libsodium, Opus, WIL, libvpl, AMF and NVENC headers |

Release builds write no log files. The programs keep their settings in `%APPDATA%\Viewport`, and
the host notes a changed screen zoom in `%LOCALAPPDATA%\Viewport` so that it can restore it.

On a few older graphics chips (Intel HD 2500 and HD 4000) the client decodes on the processor,
because hardware decoding there delays the picture.

## Building from source

You need:

- Windows 10 or 11, 64-bit
- Visual Studio Build Tools with the C++ workload and Windows SDK (developed with MSVC 14.52)
- CMake 3.28 or newer, and Ninja
- [vcpkg](https://github.com/microsoft/vcpkg), with `VCPKG_ROOT` pointing at it
- Python 3

```powershell
python scripts/build.py release
```

This configures, builds and runs the tests. Dependencies are fetched and built by vcpkg on the
first run, which takes a while. The programs are written to `build/release/bin`. Use
`python scripts/build.py debug` for a build with logging.

Some tests are skipped where the hardware or build type they need is absent.

## Known limits

- Local network only. There is no internet access, relay or NAT traversal.
- One viewing PC at a time.
- Only the host's primary monitor is shown.
- 8-bit colour; HDR is not streamed.
- At most 60 frames per second.
- While streaming over Wi-Fi, the viewing PC pauses background network scans, so it does not move
  to another access point during a session.
- Clipboard text is limited to 8 MB and pictures to about 64 million pixels.
- Files with paths longer than 259 characters are left out of a transfer, and links and
  junctions are not followed.
- Windows 11 has not been tested.

## License

Viewport is released under the [BSD 3-Clause License](LICENSE).

It includes third-party software, listed with the full license texts in
[THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt) and in the program's About window. FFmpeg
(libavcodec, libavutil) is used under the GNU Lesser General Public License 2.1 and is linked
statically; you can rebuild Viewport from source against a modified FFmpeg.
