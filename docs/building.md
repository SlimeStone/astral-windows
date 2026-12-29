# Building

Everything can be cross-built on Linux. The programs also build on Windows itself.

```
host/      the program: Quickshell's modules, Hyprland's tiling, Files, the splash screens and the command-line tools, on Qt 6
overlay/   scripts that had to be different on Windows
home/      what goes into the user's folder (made by tools/export.py)
system/    pointers, icons, VS Code extension, sign-in picture (made by tools/export.py)
tools/     export, packaging, and setup.py, which install.cmd runs
dist/      the built programs
```

**After changing the theme on Linux**

```sh
python3 tools/export.py                    # everything, or: shell windows state fonts icons cursors vscode signin
```

It copies the live desktop into `home/` and `system/`, leaves notes, history and keys out, and stops if anything private is left. Fixed-weight fonts need `fonttools`.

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

**Trying a build without installing it:** `ASTRAL_HOME` points it at a copy of `home/`, `ASTRAL_DRY_RUN` keeps the power buttons from working, `ASTRAL_KEEP_TASKBAR` leaves Windows' interface alone and `ASTRAL_KEEP_LOOK` its colours, pointer and wallpaper.

`host/` also builds as a Linux program, with the Windows parts stubbed, which is the quick way to work on the QML side.
