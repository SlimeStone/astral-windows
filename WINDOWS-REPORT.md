# Tests on real Windows

## Where it stands, 29 December 2026

Version 1.0 is released; 1.1, which needs far less memory, is ready to be. Both have run on real Windows 11 only as a trial copy; **a complete
install on a real account is still to be done.** The newest round comes first below.

| Part | State |
|---|---|
| The desktop | works; the six bugs of the first round are fixed |
| Hiding Windows' interface, and giving it back | works; 0 of 68 settings differ afterwards |
| Astral Control and the themes | work |
| Memory | about 235 MB, down from 1,130 (1.0) |
| `AstralSetup.exe` | works up to and around the step that changes Windows, which ran only in a throwaway profile |

**Still open:**

- A few launcher icons are blank at first.
- What the first round lists under "Smaller", except the minimise animation.

**Not tested in any round:**

- installing and uninstalling on a real account, the administrator prompt and its part,
  SmartScreen, the Start menu entries
- Windows 10, more than one monitor, screen readers
- signing out and in, the lock screen, `Super+L`
- screen recording, brightness, Bluetooth pairing, touchpad swipes, Files operations
- removing a theme, dropping one on the window, *Astral Control* by keyboard alone
- the VS Code theme and folder icons

## Fifth round, 29 December 2026: memory

Version 1.0 and 1.1 run one after the other as trial copies on the same PC (integrated
graphics, whose memory is ordinary RAM). The figures are the main process's own memory.

| | 1.0 | 1.1 |
|---|---|---|
| Idle | 1,123 to 1,134 MB | 229 to 235 MB |
| After opening and closing 14 panels once | 1,773 MB | 316 MB |
| Again | not measured | 328 MB |
| Threads, idle | 581 | 83 |
| In RAM and not shared, all of Astral's processes | about 925 MB | about 165 MB |
| Typical gap between frames, launcher and themes opening | 33 ms | 33 ms |

With a panel open it needs more for as long as it's open: 450 to 750 MB when last measured.

| Checked | Result |
|---|---|
| The bar, five panels, the window overview twice, the launcher by keyboard, against screen captures | passed |
| Text and icons against 1.0's | passed; filled icons are now drawn without cracks |
| Changing the desktop theme, the lock screen's preview, Astral Control, Files | passed |
| The graphics driver restarting (simulated) | passed; the shell comes back by itself within seconds |

Not tested: the real lock screen, a real driver restart, more than one monitor, video
wallpapers, use over hours, and 1.1 installed on a real account.

## Fourth round, 29 December 2026: the installer, AstralSetup.exe

Run on the same PC without installing Astral there. The window was driven with a stand-in
payload whose `setup.py` only pretends; the real payload's `setup.py` was run on its own in a
throwaway profile, with a pretend registry.

| Checked | Result |
|---|---|
| Installing, updating, an update with parts that fail, a crash, cancelling while it unpacks | passed; nothing but the log is left behind after a cancel |
| Keyboard only | passed |
| Without a window (`--silent`) | passed |
| A damaged or cut-short file | passed; refused before anything changes |
| Updating while the old version is in use | passed; refused, and the old version stays whole |
| The contents against the repository | passed; every file is the same |
| The real `setup.py`: install, install again with `--no-autostart`, uninstall | passed; the profile and registry were as before. Left out: fonts, recolouring, folder icons, VS Code and the administrator part |

Not tested: the finished installer run to the end on a real profile, the administrator prompt,
SmartScreen, Windows 10, and screen readers.

## Third round, 29 December 2026: Astral Control

Run as a trial copy on the same PC, driven through Windows' accessibility interface, with
68 Windows settings compared before and after.

| Checked | Result |
|---|---|
| Turning on and off from the app, three times | passed; 0 of 68 settings differ afterwards |
| Quitting the desktop some other way | passed; the app shows it |
| A desktop that hangs (its process was frozen) | passed; after 15 s the app offers to end it, and 0 settings differ afterwards |
| Changing themes while off | passed, 1 to 3 s |
| Changing themes while on | passed, about 2 s, with bar, windows and Windows' accent colour |
| A theme's folder appearing while the app runs | passed, under 1 s |
| Themes with mistakes: broken JSON, a picture outside the folder, a newer format, an unknown style | passed; refused, with the reason |
| Adding a zip | passed; a program planted in it was left out |
| Keep my wallpaper, a light theme, exact colours, a small window, a second start | passed |
| Start with Windows | passed; the registry entry appears and goes |

Not tested: removing a theme, dropping one on the window, the Start menu entry, and keyboard-only use.

Starting took 8 to 20 s. Once, right after the desktop's process was frozen, other programs that
ask Windows about every window waited for it too, until it was ended.

## Second round, 29 December 2026

**Not installed; nothing found that spoke against it.** The host was rebuilt on
Windows with the bugs below fixed, and Windows' own look and interface now go away while
Astral runs. Four trial runs, about a minute each, on the same PC.

| Check | Result | Evidence |
|---|---|---|
| Volume changed while running (bug 1) | Passed | Windows 67 → 54 → 67 %, the bar the same in captures |
| Music widget (bug 1) | Passed | title, artist, position and controls of a test tone |
| Bluetooth and Wi-Fi state (bugs 1, 2) | Passed | "On" in the control panel about 20 s after the start |
| Notepad when tiled (bug 3) | Passed | capture: one title bar, with its buttons |
| Foreground lock put back (bug 4) | Passed | 2147483647 after every run |
| Paint, maximised, minimised while Astral ran (bug 5) | Passed | still minimised, restores to maximised, same rectangle |
| `nice python3` (bug 6) | Passed | runs the bundled Python |
| Taskbar hidden | Passed | gone about 4 s after the start, two flickers under 0.1 s while loading; shown again by force, gone within 0.4 s |
| `Win+X`, `Win+Tab`, `Win+Z`, `Win+D`, `Win+B` | Passed | simulated; nothing of Windows' opened |
| `Ctrl+Esc` | Passed | opens Astral's launcher |
| Dark mode, accent, pointer | Passed | 36 settings compared; accent follows a changed Colors.json within 2 s |
| `Super+M` | Passed | 0 of 68 recorded settings differ from before |
| Shell killed | Passed | taskbar back after 1.5 s, shell running again after about 4 s |
| Shell and guard killed, `--restore-windows` | Passed | 0 of 68 settings differ |
| Installer: giving back what older versions changed | Logic only | on a throwaway registry key |
| Memory | Still high | 1.3 GB working set after about 35 s |

**Not tested:** the installer on real Windows, signing out and in, wallpaper behind the
desktop (this PC has a slideshow, which is left alone), a wallpaper change from the
picker, touchpad swipes, light mode, more than one monitor, pairing, and everything the
first round lists as not tested.

Changed for this: `host/src/look_win.cpp` (new), `platform_win.cpp`, `session_win.cpp`,
`wm_win.cpp`, `winrt_win.cpp`, `tools.cpp`, `tool_net.cpp`, `main.cpp`, `tools/setup.py`,
`tools/repack.py` (new). The installer no longer changes colours, pointer, wallpaper or
touchpad for good; an update gives back what an older version changed. Also fixed:
`nmcli monitor` stayed behind when the shell was killed.

Still open: everything under "Smaller" below except the minimise animation, which the
guard now restores. Nothing in `home/` changed in this round.

## First round, 28 December 2026

**Decision: not installed.** The desktop runs, tiles, looks right and quits, but the
bar and the music widget don't follow Windows (bug 1). That is in the C++ host, so it
needs a build on Linux. Phases 3 and 4 (installer, installed desktop) were not run.

Tested: commit `6e4f651` and `dist/astral-windows-x64.zip`, as a trial copy with
`ASTRAL_DRY_RUN`, `ASTRAL_KEEP_TASKBAR` and `ASTRAL_NO_TRAY` set. Three runs, the
longest about seven minutes.

### The PC

| | |
|---|---|
| Windows | 11 Home Single Language, 64-bit, build 26300 |
| Processor, memory | Ryzen 9 8940HX, 15.2 GB |
| Screen | 2560×1600, 240 Hz, 150 % scaling |
| Graphics | AMD Radeon 610M (drives the screen), NVIDIA RTX 5060 Laptop |
| Other | Windows Terminal 1.25; no VS Code; Microsoft Defender on |

### Results

"Passed after fix" means with the changes on the branch `windows-fixes`.

| Check | Result | Evidence |
|---|---|---|
| Files, line endings, zip, clean checkout | Passed | CRLF throughout, 328 entries, no unsafe paths |
| Microsoft Defender | Passed | no detections |
| Installer, read only | Nothing unsafe seen | small leftovers listed below |
| Starts and stays running | Passed | 3 of 3 runs, no crash |
| Desktop: wallpaper, bar, clock, widgets, disc, fox | Passed | screen capture; transparent and sharp |
| The 13 panels open and close | Passed | captures; `networkPanel` needs an argument (fix 5) |
| Tiling, gaps, corners, border, glow, bar kept clear | Passed | captures with three windows |
| Notepad when tiled | **Failed** | bug 3 |
| Super+arrows, Super+E, Super+V, Alt+Shift+N | Passed (Alt+Shift+N after fix) | simulated key presses |
| Super+1/2/3 | Passed 14 of 14, after an earlier failure | see "Unexplained" |
| Super+L | Not tested | |
| Keyboard focus returns after a panel closes | Passed after fix | launcher 3 of 3, power menu, clipboard |
| Program icons in the launcher | Passed after fix | a few still blank after 2.2 s, not rechecked |
| Volume, battery, memory, network name at start | Passed | same as Windows' own values |
| **Volume changed while running** | **Failed** | Windows at 60 %, bar still at 67 % after 3 s |
| **Music widget** | **Failed** | track playing, widget still "Silence between stars" |
| Visualiser | Passed | bars follow a test tone |
| **Bluetooth** | **Failed** | on in Windows; shell says "Off", "No adapter" |
| Wi-Fi switch | Wrong for about the first minute | right at 87 s with fix 3; bug 2 |
| Brightness | Not tested | shown as 100 %, not compared |
| Shutdown and restart animations | Passed | captures; dry run |
| Processor, idle | 4–7 % of one core | |
| Memory, idle | High | 486 MB at 20 s; 1.6 GB working set, 2.0 GB private after all panels had been opened, steady for 40 s |
| Quits cleanly | Passed, two faults | windows on hidden workspaces came back; bugs 4 and 5 |
| Installer, lock screen, sign-in, recording, clipboard keys, wallpaper change, Files operations | Not tested | needed the installed desktop |

### Fixes made (branch `windows-fixes`)

`home/` is generated by `tools/export.py`, so **make each of these in the Linux source
too**, or the next export undoes them. All paths are under `home/.config/`.

1. `quickshell/services/Compositor.qml`: `focusNeedsClaim` is also true on Windows.
   Without it the keyboard stayed with the shell after a panel closed.
2. `quickshell/services/AppRegistry.qml`, `_iconFor`: accepts `app:` names, which the
   host draws. Every Windows program had the generic icon.
3. `quickshell/services/Network.qml`: asks for the Wi-Fi state again after a change, and
   every 10 s while it reads as off, for two minutes at most. Only softens bug 2.
4. `quickshell/services/WallpaperSwatches.qml`: runs `python3` without `nice` on Windows
   (bug 6). The palette file is now written.
   `quickshell/services/WorkshopWallpapers.qml` has the same change, **not tested**.
5. `hypr/quickshell.lua` and `quickshell/ipc-commands.json`: `networkPanel changeVisible`
   gets the argument `wifi`. Alt+Shift+N did nothing without it.

### Bugs found in the C++ host (1 to 6 are fixed, see the second round)

#### 1. Changes from background threads never reach the shell (blocks installing)

- **Seen:** volume, media and Bluetooth stay as they were when the shell started.
  `playerctl status` said "Playing" and `rfkill --json` listed Bluetooth as unblocked at
  the time, so the host has the data and only the notice is lost.
- **Likely cause (read from the code, not proven by a build):** `Bus::get()`,
  `host/src/platform_win.cpp:166`, is a function-local static. A QObject belongs to the
  thread that creates it. `startup()` (`platform_win.cpp:792`) starts the audio, apps and
  WinRT threads before anything on the main thread calls `Bus::get()`; the services
  connect later, when QML loads. If a worker is first, every
  `invokeMethod(Bus::get(), …, Qt::QueuedConnection)` waits in a thread that has no event
  loop. Affected: `audioChanged` (`audio_win.cpp:134`), `mediaChanged` and
  `bluetoothChanged` (`winrt_win.cpp:142`, `291`), `bluetoothDone` (`297`), `appsChanged`
  (`platform_win.cpp:635`), `trayChanged` (`tray_win.cpp:30`).
- **Suggested fix:** call `Bus::get();` as the first line of `startup()`. An assertion that
  `Bus::get()->thread() == qApp->thread()` would catch it again.

#### 2. Wi-Fi and Bluetooth state unknown for the first minute

- **Cause:** `radioLoop`, `host/src/winrt_win.cpp:252-294`, waits for
  `DeviceInformation::FindAllAsync(…AssociationEndpoint).get()` before publishing the
  radios. Measured outside Astral, that call takes 30 s for each of the two protocols.
  Turning a radio on or off from the shell probably waits behind it too.
- **Suggested fix:** publish the radio state first; look for devices with a `DeviceWatcher`
  or on a thread of its own.

#### 3. Notepad loses its caption buttons

- **Seen:** a pale strip with the title at the top of the tile, and no caption buttons.
- **Likely cause:** `strip()`, `host/src/wm_win.cpp:460`, removes `WS_CAPTION` while the
  program is still starting, before it moves its tabs into the title bar.
- **Suggested fix:** check again shortly after the first show, or skip programs that draw
  their own title bar. `"keepTitlebar": ["notepad"]` in settings.json may avoid it (not tested).

#### 4. A Windows setting is not put back

`host/src/platform_win.cpp:795` sets `SPI_SETFOREGROUNDLOCKTIMEOUT` to 0 and nothing
restores it. It was 2147483647 before; after quitting it was still 0 in two of three
runs. Save the old value and restore it in `shutdownCleanup()` and in the watchdog.

#### 5. Windows that are minimised at quit lose their state

`release()`, `host/src/wm_win.cpp:520`, skips minimised windows. A window that was
maximised before Astral started came back with the size of its tile instead. Use
`SetWindowPlacement` with the original rectangle and `WPF_RESTORETOMAXIMIZED`.

#### 6. `nice` and `ionice` can't find the bundled tools

`host/src/tools.cpp:574` starts the program through PATH, so `python3` is the Microsoft
Store's placeholder, and scripts can't run by their first line. Use the same lookup as
`resolveCommand`.

#### Smaller

- Memory use, see above. Windows logged astral.exe twice as a possible memory leak
  (`RADAR_PRE_LEAK_64`). No growth was seen in 40 s idle; longer was not measured.
- `host/src/wm.cpp:895-903`: `hyprctl dispatch` answers "ok" to commands it doesn't know.
- The Files window stays open when the desktop quits. It may be intended.
- `playerctl metadata` printed nothing while a track was playing.
- Media panel: previous and next are blue emoji boxes instead of themed icons.
- Expose previews the Files window as a white box.
- Log warnings when expose opens: `WindowThumbnail.qml:73`, `77`, `100`,
  `WindowSwitcher.qml:555`, `693`. Also `ClipboardManager.qml:352`, `474` and
  `Colors.qml:82`. Nothing visible came of them.
- Bluetooth pairing agent: needs PyGObject (`gi`), which isn't in the bundled Python.
- From the code only: if Astral crashes, the watchdog doesn't turn the minimise animation
  back on (`wm_win.cpp:261-266`).

#### Unexplained

In one series of simulated keys, Super+1 and Super+3 were ignored, and expose and a
taskbar jump list were open. Alt+Tab opens expose, so Alt may have been held at the
keyboard at that moment. 14 of 14 presses worked afterwards.

### Installer: what uninstalling leaves

Read from the code, not run. Known folders keep a read-only attribute, a slideshow or
Spotlight background doesn't come back as one, and the VS Code icon extension stays.
