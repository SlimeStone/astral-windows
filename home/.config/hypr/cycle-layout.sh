#!/bin/sh
# SUPER+L: scrolling -> dwindle -> master (for Windows' BusyBox).
case "$(hyprctl getoption general:layout -j | jq -r .str)" in
    scrolling) next=dwindle; Next=Dwindle ;;
    dwindle)   next=master; Next=Master ;;
    *)         next=scrolling; Next=Scrolling ;;
esac
qs ipc call windowLook set general.layout "$next" && notify-send "Layout: $Next"
