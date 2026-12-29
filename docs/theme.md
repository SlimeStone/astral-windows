# The desktop, part by part

This describes the *Astral* theme, the one it starts with. To make a theme of your own, see [themes.md](themes.md).

Taken from the Linux desktop as it was on 29 December 2026. "Same" means the same file runs on Windows, unmodified. Otherwise the right-hand column says what replaces it.

## The look

| | |
|---|---|
| Theme | *Astral*: a crimson nebula, thin orbits, small glowing bodies, wide-set capitals |
| Main colours | `#ff5449` primary, `#ffa45c` tertiary, `#e8988c` secondary, on `#170c0c` with `#f6e7e4` text |
| Where they come from | matugen reads them from the wallpaper. A new wallpaper recolours bar, panels, borders, terminal, Files and VS Code |
| Lettering | Adwaita Sans for text, Orbitron for figures and titles, JetBrainsMono Nerd Font for code, Material Symbols for icons |
| Windows | gaps of 5 inside and 11 outside, a 2 px border running from primary to tertiary at 45°, corners of 18, opacity 95% focused and 88% not, a soft red glow |
| Behind panels | blur of size 8 in 3 passes, vibrancy 0.4 |

## From power button to power off

| Stage | Linux | Windows |
|---|---|---|
| Boot menu | Limine, Astral | the same one, since it comes before either system |
| Boot screen | Plymouth `astral`: stars stream outwards, a dial fills to 100%, a planet circles it; *Ignition → Ascent → Orbit* | Windows' logo first, which can't be replaced. Then the same art and timing right after sign-in, while the desktop loads behind it |
| Sign-in | SDDM `astral` | the same background; the layout is Windows' own |
| Lock (`Alt+H`) | the desktop is pulled into a singularity and becomes deep space; each typed character lights a star, and a wrong password lets them fall | same; the password is checked by Windows |
| Power menu (`Super+P`) | *Mission Control*: five worlds round a star: Go Dark, Airlock, Eject, Relaunch, Hibernate | same |
| Shutdown and restart | Plymouth: the stars stream inwards, the arc empties, *Shutting down* or *Relaunching* | the same art and timing, then Windows' own screen for a moment |

## On the desktop

| Part | What it is | Windows |
|---|---|---|
| Wallpaper | the red nebula, with six more in the picker | same |
| Sky | a still starfield and nebula over it, in its colours | same |
| Screen grade | the "strong" effect that tints everything | done with Windows' colour matrix, so it's an approximation in the shadows |
| Clock | an orbit that fills over the hour, a planet, the day and the year | same |
| Transmission | what's playing, with controls | same, through Windows' media sessions |
| Ship Systems | processor, memory, temperature, disk, uptime | same, read from Windows |
| Visualiser | the audio spectrum, lower left | same picture; an own program listens to Windows' sound |
| Workspace disc | bottom right, turns as you change workspace | same |
| Edge line | the line at the bottom that opens into tabs: Overview, Connect, Listen, System, Notes | same |
| Fox | walks along the bar, sits, grooms and sleeps; `Super+Space` opens its page | same |

## Bar and panels

| Part | What it is |
|---|---|
| Bar | pills: Bluetooth, battery and the date on the left; volume, network, memory, updates and settings on the right. The tray opens from the edge line |
| Control panel | clock and year, Wi-Fi and Bluetooth, five round switches, volume, brightness, *Incoming Transmissions* (notifications), Ship Systems, power row |
| Launcher | the *Star Map*: apps are planets on a tilted orbit, the chosen one in front with its name under it. *Wheel, Trie* and *Card Catalogue* are the other styles |
| Overviews | `Alt+Tab` shows every workspace live. Changing workspace pans the panorama |
| Small ones | on-screen display for volume and brightness, network panel, media panel, calendar, clipboard, notepad, keybinds, customizer, theme and avatar pickers |
| Wallpapers | a deck of swatches, plus the Wallhaven browser |
| In place of Windows' | the taskbar, Start, search, widgets, quick settings, notification centre, task view and snapping are off while Astral runs |
| Tools | screenshots, screen recording, night light, do not disturb |

All are the same files. What they ask of the system (`nmcli`, `wpctl`, `playerctl`, `hyprctl`, `brightnessctl`, `wl-copy`, `cava` and so on) is answered by one program that speaks to Windows instead.

The other 16 themes come along too (Abyss, Art Deco, Cathedral, Neon Noir, Zen and the rest). The theme picker changes the style; *Astral Control*, which only exists on Windows, changes style, colours, wallpaper and lock screen together.

## Movement

Hyprland's times are in tenths of a second. The Windows side reads them from the same file.

| | Time | Curve | Style |
|---|---|---|---|
| Window opens | 4.5 | `0.34, 1.22, 0.64, 1` (overshoots a little) | slides in 10% |
| Window closes | 4.5 | linear | shrinks to 87% |
| Window moves | 4.79 | the overshooting one | |
| Border | 5.39 | `0.23, 1, 0.32, 1` | |
| Fade in, fade out | 1.73, 1.46 | `0.5, 0.5, 0.75, 1` | |
| Panels in, out | 4, 1.5 | `0.23, 1, 0.32, 1`, linear | fade |
| Workspace | 4.2 | `0.23, 1, 0.32, 1` | slide and fade 30% |

Three layouts, turned through with `Super+L`: scrolling (columns 90% wide), dwindle and master.

## Programs

| Part | Linux | Windows |
|---|---|---|
| Astral Control | none | turns the desktop on and off, and has the themes (`host/src/control.cpp`, `host/qml/control/`) |
| Files | Nautilus with its own stylesheet: nebula behind, glowing folders | *Files*, a program of its own drawn to match, with tabs, search, list and grid, trash and thumbnails |
| Icons | Astral-Icons over candy-icons | the same drawings in the shell and in Files; Explorer gets the folder and drive icons |
| Pointer | Astral-Comet | the same images as a Windows scheme, animated, while Astral runs |
| Terminal | kitty: 80% opaque, beam cursor, padding of 16 | Windows Terminal with the same colours, font, opacity and prompt |
| VS Code | the wallpaper theme and a stylesheet | the same theme, settings and stylesheet |
| Everything else | dark, with a red accent | Windows' dark mode with the wallpaper's primary colour as accent, while Astral runs (`host/src/look_win.cpp`) |
