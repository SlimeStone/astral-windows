# Building

Everything can be cross-built on Linux. The programs also build on Windows itself.

```
host/      the program: Quickshell's modules, Hyprland's tiling, Files, the splash screens and the command-line tools, on Qt 6
overlay/   scripts that had to be different on Windows
home/      what goes into the user's folder (made by tools/export.py)
system/    pointers, icons, VS Code extension, sign-in picture (made by tools/export.py)
themes/    the themes Astral Control offers (themes.md)
tools/     export, packaging, and setup.py, which both installers run
dist/      the built programs, and AstralSetup.exe once you've made it (not in git)
```

**After changing the theme on Linux**

```sh
python3 tools/export.py                    # everything, or: shell windows state fonts icons cursors vscode signin
```

It copies the live desktop into `home/` and `system/`, leaves notes, history and keys out, and stops if anything private is left. Fixed-weight fonts need `fonttools`.

**The programs `host/` makes**

| | |
|---|---|
| `astral.exe` | the desktop. The installer links it as `files.exe` and `astral-control.exe` too, and it acts by its name |
| `astral-tool.exe` | the commands the shell runs (`nmcli`, `cava`, `qs`…), linked under each name |
| `astral-setup.exe` | the installer's window, empty until `tools/installer.py` fills it |
| `lua.exe`, `luac.exe` | for the scripts |

**After changing `host/`**

You need [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), Qt 6.12 for `win64_llvm_mingw` with Multimedia, ShaderTools and Shapes, the same Qt on Linux for its tools, and the C++/WinRT headers.

```sh
cmake -S host -B build/win -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=$PWD/host/mingw.cmake -DLLVM_MINGW=… \
  -DCMAKE_PREFIX_PATH=<Qt for Windows> -DQT_HOST_PATH=/usr -DCPPWINRT_INCLUDE=…
ninja -C build/win

python3 tools/package.py --build build/win --qt … --llvm … --busybox busybox64u.exe \
  --matugen matugen.exe --jq jq-windows-amd64.exe --python python-3.13.1-embed-amd64.zip \
  --out build/Astral --zip dist/astral-windows-x64.zip
```

**The same on Windows**

Nothing has to be installed: unpack [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (20261215, ucrt-x86_64), CMake, Ninja and the `Microsoft.Windows.CppWinRT` package, and Qt 6.12.1's `qtbase`, `qtdeclarative`, `qtsvg` and `qtshadertools` for `win64_llvm_mingw` into one folder. Put llvm-mingw's, Ninja's and Qt's `bin` on `PATH`, then:

```powershell
cppwinrt.exe -in local -out build/winrt
cmake -S host -B build/win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=x86_64-w64-mingw32-clang -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++ -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres -DCMAKE_PREFIX_PATH=<Qt> -DCPPWINRT_INCLUDE=build/winrt
ninja -C build/win
python tools/repack.py --build build/win
```

`repack.py` puts the new programs and the installer's scripts into the existing zip.

**The installer**

```powershell
python tools/installer.py --build build/win
```

This joins `astral-setup.exe` (`host/src/installer.cpp`), the zip, `home/`, `system/` and `themes/` into `dist/AstralSetup.exe`. Run it after `repack.py`. The file is about 175 MB, over GitHub's limit for a repository, so it goes in a release instead. Whatever signs it has to sign `astral-setup.exe` before this step: the installer looks for its contents at the very end of the file.

It opens with whatever is in it, so to try the window without changing the PC, give it a zip with a harmless `setup.py` (`--zip`) and another place for its files:

```powershell
$env:LOCALAPPDATA = "C:\somewhere\empty"; .\AstralSetup.exe
```

**A release**

1. Raise the version in `host/CMakeLists.txt`, `host/src/astral.rc`, `host/src/installer.rc` and `host/src/installer.manifest`.
2. Build, then run `repack.py`, then `installer.py`. The last prints the file's SHA-256.
3. Commit and push, and make a GitHub release on that commit with `AstralSetup.exe` attached and the SHA-256 in its notes. GitHub shows its own SHA-256 beside the file; they have to match.

The wallpapers and fonts are inside the file, so the README's word on licences goes for releases too: check them before anyone else gets it.

**Trying a build without installing it:** `ASTRAL_HOME` points it at a copy of `home/`, `ASTRAL_DRY_RUN` keeps the power buttons from working, `ASTRAL_KEEP_TASKBAR` leaves Windows' interface alone and `ASTRAL_KEEP_LOOK` its colours, pointer and wallpaper.

`host/` also builds as a Linux program, with the Windows parts stubbed, which is the quick way to work on the QML side.

## Memory

What keeps it low, all in `host/src`:

- **One graphics device** for the windows that are always there and one, for as long as it's needed, for panels (`graphics_win.cpp`). Qt gives every window its own. All windows draw on the main thread.
- **Windows nobody sees have nothing behind them** (`ProxyWindow::releaseHidden` in `window.cpp`). That uses Qt's private headers, so check it when moving to another Qt version.
- **FreeType draws the text** (`main.cpp`). DirectWrite copies a font for every weight and size. FreeType knows the Nerd Fonts by their short names, which `loadFonts` takes care of.
- **A clean-up** a few seconds after a panel closes (`keepSmall` in `main.cpp`), and Windows' segment heap (`astral.manifest`).

`QSG_RENDER_LOOP=threaded` goes back to Qt's own way for comparison. `ASTRAL_LOSE_DEVICE=1` pretends, 20 seconds in, that the graphics driver restarted.
