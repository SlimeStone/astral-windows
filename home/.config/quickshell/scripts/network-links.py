#!/bin/sh
# Windows: the stand-in knows the adapters (host/src/tool_net.cpp).
exec nmcli.exe links-json
