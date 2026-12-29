cmake_minimum_required(VERSION 3.25)
project(astral VERSION 1.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui GuiPrivate Qml Quick QuickPrivate QuickControls2 Svg Sql Network)

set(LUA_SRC third_party/lua/src)
file(GLOB LUA_LIB ${LUA_SRC}/l*.c)
list(REMOVE_ITEM LUA_LIB ${CMAKE_CURRENT_SOURCE_DIR}/${LUA_SRC}/lua.c ${CMAKE_CURRENT_SOURCE_DIR}/${LUA_SRC}/luac.c)
add_library(lua54 STATIC ${LUA_LIB})
target_include_directories(lua54 PUBLIC ${LUA_SRC})
set_target_properties(lua54 PROPERTIES AUTOMOC OFF)

set(SRC src/main.cpp src/core.cpp src/io.cpp src/icons.cpp src/paths.cpp src/window.cpp src/wm.cpp src/wm_lua.cpp
        src/services.cpp src/splash.cpp src/files.cpp src/control.cpp src/platform.h astral.qrc)
if(WIN32)
  list(APPEND SRC src/platform_win.cpp src/audio_win.cpp src/winrt_win.cpp src/tray_win.cpp src/session_win.cpp src/look_win.cpp src/wm_win.cpp src/graphics_win.cpp src/astral.rc)
else()
  list(APPEND SRC src/platform_stub.cpp src/wm_stub.cpp)
endif()
add_executable(astral WIN32 ${SRC})
target_link_libraries(astral PRIVATE lua54 Qt6::Core Qt6::Gui Qt6::GuiPrivate Qt6::Qml Qt6::Quick Qt6::QuickPrivate Qt6::QuickControls2 Qt6::Svg Qt6::Sql Qt6::Network)

if(WIN32)
  set(CPPWINRT_INCLUDE "" CACHE PATH "Folder with winrt/*.h (C++/WinRT)")
  target_include_directories(astral PRIVATE ${CPPWINRT_INCLUDE})
  target_compile_definitions(astral PRIVATE UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000B)
  target_link_libraries(astral PRIVATE d3d11 dwmapi user32 gdi32 shell32 ole32 oleaut32 uuid propsys advapi32 powrprof
    wtsapi32 setupapi bthprops ksuser winmm runtimeobject shlwapi comctl32 netapi32 version hid wbemuuid iphlpapi ws2_32)

  # The stand-ins for the commands the shell runs (nmcli, cava, qs…): one
  # program, copied under each name by the packaging script.
  add_executable(astral-tool src/tools.cpp src/tool_net.cpp src/tool_cava.cpp src/tool_shot.cpp src/tool_rec.cpp)
  target_compile_definitions(astral-tool PRIVATE UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000B)
  target_link_libraries(astral-tool PRIVATE mfplat mfreadwrite mfuuid d3d11 dxgi dwmapi windowscodecs rasapi32 winmm wlanapi iphlpapi ole32 uuid user32 gdi32 shell32 advapi32 ws2_32 shlwapi)
  target_link_options(astral-tool PRIVATE -static -municode)
  set_target_properties(astral-tool PROPERTIES AUTOMOC OFF AUTORCC OFF)

  # AstralSetup.exe, before tools/installer.py adds what it installs.
  add_executable(astral-setup WIN32 src/installer.cpp src/installer.rc)
  target_compile_definitions(astral-setup PRIVATE UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000B)
  target_link_libraries(astral-setup PRIVATE bcrypt comctl32 d2d1 dwmapi dwrite ole32 uuid shell32 user32 gdi32 advapi32)
  target_link_options(astral-setup PRIVATE -static -municode)
  set_target_properties(astral-setup PROPERTIES AUTOMOC OFF AUTORCC OFF)

  add_executable(lua ${LUA_SRC}/lua.c)
  target_link_libraries(lua PRIVATE lua54)
  add_executable(luac ${LUA_SRC}/luac.c)
  target_link_libraries(luac PRIVATE lua54)
  set_target_properties(lua luac PROPERTIES AUTOMOC OFF AUTORCC OFF)
else()
  target_link_libraries(astral PRIVATE m dl)
endif()
