# Building

Everything is cross-built on Linux.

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

`host/` also builds as a Linux program, with the Windows parts stubbed, which is the quick way to work on the QML side.
