# Astral for Windows

The Arch + Hyprland desktop on this laptop, on its Windows side: the same bar, control panel, launcher, lock screen, widgets, wallpapers, animations, icons, pointer and fonts.

![The desktop](docs/desktop.jpg)

| | |
|---|---|
| ![Control panel](docs/panel.jpg) | ![Launcher](docs/launcher.jpg) |
| ![Files, tiled](docs/files.jpg) | ![Shutting down](docs/shutdown.jpg) |

These pictures are the Windows program, running under Wine.

No Windows app can load this desktop, so this repository contains one that can. `astral.exe` runs the **same QML files** as Quickshell does on Linux and the **same `hyprland.lua`**, and tiles Windows' own windows by Hyprland's rules. It isn't a lookalike drawn again by hand. [docs/theme.md](docs/theme.md) lists every part and what does its job on Windows.

> **[Download Astral 1.1](https://github.com/SlimeStone/astral-windows/releases/latest)**: one file, `AstralSetup.exe`. The desktop, Astral Control and the installer's parts were tested on real Windows 11, but a complete install on a real account hasn't been done yet. [What was tested](#tested-and-not-tested).

## Install

You need 64-bit Windows 10 (2004 or later) or 11, and about 1.2 GB free while it installs. Some 350 MB of that stays in use.

1. Download **`AstralSetup.exe`** from the [latest release](https://github.com/SlimeStone/astral-windows/releases/latest). While this repository is private, you have to be signed in to GitHub.
2. Open it. If SmartScreen stops it: More info → Run anyway. The programs aren't signed.
3. Pick what you want and press **Install**.
4. Turn Astral on in *Astral Control*, which the last page opens.

![The installer](docs/setup.jpg)

| Choice | |
|---|---|
| Start with Windows | off, unless you turn it on |
| Folder icons | Astral's icons in Windows' own Explorer |
| Super+L, drive icons, sign-in picture | Windows asks for an administrator once. Say no there and only this part is left out |
| Theme VS Code | only offered if you have it |

You can cancel until it has finished unpacking; nothing has changed by then.

**To get Windows back at any moment: `Super+M`.** `Super` is the Windows key. Explorer, the taskbar and your own Windows look return until you turn Astral on again in *Astral Control*, or sign in again if it starts with Windows.

**To update**, run a newer `AstralSetup.exe`. If Astral is on, it closes first. Settings you changed are kept.

### From the repository's files

`install.cmd` does the same without a window of its own, and turns the desktop on at once and whenever you sign in.

1. **Code → Download ZIP**, or `git clone`.
2. If you downloaded the ZIP: right-click it → Properties → **Unblock**. Then extract all of it.
3. Double-click **`install.cmd`**.

### Options

Both take these on the command line:

| | |
|---|---|
| `--scale 1.6` | size of everything; the default keeps the Linux proportions (1.6 at 2560×1600) |
| `--no-admin` | never ask for an administrator |
| `--no-vscode` | leave VS Code alone |
| `--no-explorer` | leave Explorer's icons alone |
| `--no-autostart` | don't start when you sign in; how `AstralSetup.exe` does it anyway on a first install |
| `--reset` | overwrite settings you changed since the last install |
| `--no-start` | only `install.cmd`: don't turn the desktop on yet |
| `--autostart` | only `AstralSetup.exe`: start when you sign in |
| `--silent` | only `AstralSetup.exe`: install without a window. Windows still asks for an administrator, unless you add `--no-admin` |

## Astral Control

![Astral Control](docs/control.jpg)

*Astral Control* in the Start menu turns the desktop on and off, and has the themes.

- **The star** turns Astral on, and gives Windows back. If the desktop ever hangs, it offers to end it and puts Windows right.
- **Themes**: 17 come with it, each with its own bar, windows, clock, widgets, lock screen, colours and wallpaper. They change over while the desktop runs, and can be picked while it's off too. *Keep my wallpaper* colours them from yours.
- **More themes** are folders: drop one, or a zip of it, on the window, and it's there. Those you added can be removed again. [docs/themes.md](docs/themes.md) shows how to make one.
- Whether Astral starts with Windows, hides the taskbar and restyles Windows is set there as well.

## Windows' own look, while Astral runs

Astral takes over when it starts and gives everything back when it stops:

| Put away | Put on |
|---|---|
| the taskbar, the Start menu, search and the tray | dark or light mode, as the palette says |
| widgets, quick settings, the notification centre and banners | the accent colour, which follows the wallpaper as you change it |
| task view, virtual desktops, snapping and its layouts | the comet pointer |
| their keys (`Win+X`, `Win+Tab`, `Ctrl+Esc`…) and 3- and 4-finger swipes | the Astral wallpaper behind the desktop, unless yours is a slideshow or Spotlight, which can't be put back once replaced |

`Win+H`, `Win+K`, `Win+G`, `Win+U` and other keys Astral has no part for still reach Windows.

What you had is written to `.cache\astral\windows.json` before the first change. If Astral crashes, a small second process gives Windows back and starts it again. If even that was killed, this does it by hand:

```powershell
& "$env:LOCALAPPDATA\Astral\app\astral.exe" --restore-windows
```

When you sign out with Astral set to start again, the colours stay, so the next sign-in doesn't begin in the old ones.

## Uninstall

In Windows Settings → Apps → *Astral desktop*, or run `uninstall.cmd`. Before changing a registry value or replacing a file, setup saves the old one, and uninstall puts it back. Files of yours that it changed or that you edited go to `%LOCALAPPDATA%\Astral\kept`; your notes stay in `.config\quickshell`.

## Keys

The same as on Linux, read from `~/.config/hypr/*.lua`.

| | | | |
|---|---|---|---|
| `Super` (tap), `Super+R` | launcher | `Super+Q` | terminal |
| `Super+E` | Files | `Super+C` | close window |
| `Super+F` | fullscreen | `Super+V` | float |
| `Super+L` | next tiling layout | `Super+arrows` | move focus |
| `Super+1…0` | workspace | `Super+Shift+1…0` | send window there |
| `Super+S` | hidden workspace | `Super`+drag | move, or resize with the right button |
| `Alt+Tab` | all windows | `Super+W` | wallpapers |
| `Super+I` | customizer | `Super+P` | power menu |
| `Alt+Shift+C` | control panel | `Alt+Shift+N` | network panel |
| `Super+N` | notepad | `Super+Space` | the fox |
| ``Super+` `` | edge line | `Alt+Shift+W` | widgets |
| `Alt+H` | lock | `Super+M` | **quit, back to Windows** |
| `Print`, `Shift+Print`, `Ctrl+Print` | screenshot: screen, area, area to clipboard | `Alt+R`, `Alt+Shift+R` | record, stop |

On the lock screen **F12** opens Windows' own lock screen, should you ever need a way out.

## Settings

Your files sit where they do on Linux, under `C:\Users\you\.config`, and take effect when saved. Windows-only settings go in `.config\astral\astral.json`:

```json
{
  "scale": 1.6,
  "bootAnimation": true,
  "hideWindowsUi": true,
  "windowsTheme": true,
  "keepWallpaper": false,
  "hideTitlebars": true,
  "windowOpacity": true,
  "screenEffect": true,
  "keepTitlebar": ["obs64"],
  "floatPrograms": ["calc"],
  "ignoreWindows": [],
  "renderer": "d3d11"
}
```

`hideWindowsUi: false` keeps the taskbar and Windows' panels, and `windowsTheme: false` keeps Windows' own colours, pointer and wallpaper; both count from the next start. `keepWallpaper: true` lets themes take their colours from your wallpaper instead of bringing their own. *Astral Control* has switches for these three. `keepTitlebar` and `floatPrograms` take program names without `.exe`; `ignoreWindows` takes window class names. `renderer` can also be `opengl`, `vulkan` or `software`, if the graphics misbehave. Set `"corners": "windows"` for Windows' own rounding, which is cheaper to draw.

## If something goes wrong

| | |
|---|---|
| The desktop hangs | open *Astral Control*; after 15 seconds it offers to end Astral and puts Windows right |
| The taskbar or your colours don't come back | the `--restore-windows` command [above](#windows-own-look-while-astral-runs) |
| Setup says something still uses the installed version | sign out of Windows and back in, then run it again |
| Setup says the file is damaged | download it again |
| The graphics misbehave | try another `renderer`, see [Settings](#settings) |

Logs are in `C:\Users\you\.cache\astral\`; the installer's is `%TEMP%\AstralSetup.log`.

## What can't be the same

Windows doesn't allow these to be replaced, so they differ:

- **The first seconds of boot.** Windows' logo and spinner belong to its boot loader. The boot menu before it (Limine) is already Astral, and the Astral boot dial plays as soon as you've signed in.
- **The sign-in screen after a restart** gets the Astral background, but keeps Windows' layout. Settings may then say that your organisation manages the lock picture. Locking with `Alt+H` gives the real Astral lock screen.
- **The end of shutdown.** The Astral animation plays, then Windows' own "Shutting down" follows for a moment.
- **Programs run as administrator** aren't tiled, and `Ctrl+Alt+Del` looks like Windows'.
- **Menus of tray icons** are drawn by the programs themselves.
- **The terminal** is Windows Terminal in kitty's colours, font and prompt; it has no trailing cursor.
- **Emoji** are Windows' own.
- **Wallpaper Engine scenes and Spotify's own lyrics** are off. Lyrics from LRCLIB work.
- **A Wallhaven key** isn't included. Enter yours in the wallpaper picker's settings.

## Tested, and not tested

**Under Wine:** installing with `install.cmd`, upgrading while running and uninstalling, with the registry and files compared before and after; the boot dial, desktop, control panel, launcher, power menu, lock screen and shutdown screens; tiling and keys; changing the wallpaper with live recolouring; clipboard, screenshots and the audio visualiser. The pointer matches the Linux one pixel for pixel. Files differs from the themed Nautilus by 1.2 of 255 levels on average.

**On real Windows 11, as a trial copy:** the desktop, panels, tiling, keys, transparency, volume, Wi-Fi and Bluetooth state, the music widget, hiding Windows' interface, putting the look on, and getting all of it back after `Super+M` and after a crash. *Astral Control* the same way: on and off, a desktop that hangs, changing themes on and off, adding themes, and themes with mistakes in them.

**The installer, on real Windows 11 without installing Astral:** its window with a stand-in for the part that changes Windows, by mouse messages and by keyboard; damaged files, cancelling, and an old version in use. What it installs from was compared with this repository, and installed and uninstalled in a throwaway profile with a pretend registry.

**Not tested on real Windows:** a complete install and uninstall on a real account, the administrator part, Windows 10, signing out and in, the lock screen and unlocking with your real password, screen recording, pairing Bluetooth devices, changing the brightness, touchpad swipes, more than one monitor, and Files' copying.

So for the first run, save your work, and remember `Super+M`. [WINDOWS-REPORT.md](WINDOWS-REPORT.md) has the details.

## Documentation

| | |
|---|---|
| [docs/themes.md](docs/themes.md) | making a theme for *Astral Control* |
| [docs/theme.md](docs/theme.md) | every part of the desktop, and what does its job on Windows |
| [docs/building.md](docs/building.md) | building the programs and the installer, and making a release |
| [WINDOWS-REPORT.md](WINDOWS-REPORT.md) | the tests on real Windows, round by round |

The built programs are in `dist/`, so there's no need to build anything to use them.

## Credits

The [Quickshell configuration](https://github.com/dhrruvsharma/shell) · [Quickshell](https://quickshell.outfoxxed.me) and [Hyprland](https://hypr.land), whose behaviour the host reproduces · [candy-icons](https://github.com/EliverLara/candy-icons) · Adwaita and Nautilus symbols (GNOME) · [Qt](https://qt.io) (LGPL) · [matugen](https://github.com/InioX/matugen) · [BusyBox for Windows](https://frippery.org/busybox/) (GPL) · [Lua](https://lua.org) · [jq](https://jqlang.org) · [Python](https://python.org) · FFmpeg (LGPL, from Qt) · Adwaita Sans, Orbitron, JetBrains Mono, Material Symbols and the other fonts, each under its own licence · wallpapers from [Wallhaven](https://wallhaven.cc), which belong to their artists.

Keep this repository private unless you've checked those licences, the wallpapers' above all.
