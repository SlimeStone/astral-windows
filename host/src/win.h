#pragma once
// Shared by the Windows sources.
#include <winsock2.h>
#include <windows.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <string>
#include <vector>
#include <algorithm>

// Window properties, so a crashed shell's changes can still be undone.
#define PROP_STYLE L"Astral.Style"
#define PROP_GLASS L"Astral.Glass" // we made it layered
#define PROP_PARKED L"Astral.Parked"

void forceForeground(HWND h);
bool lockShowing();                 // our lock screen is up (any process)

// Network adapters under Linux-like names (wlan0, eth0…): the shell splits
// lines on blanks, and "Ethernet 2" has one. Same order in every process.
struct NetName { std::string name; std::wstring alias; GUID guid; NET_IFINDEX index; NET_LUID luid; ULONG type; bool up; ULONG64 rx, tx; };
inline std::vector<NetName> netNames()
{
    std::vector<NetName> out;
    MIB_IF_TABLE2 *t = nullptr;
    if (GetIfTable2(&t) != NO_ERROR) return out;
    std::vector<MIB_IF_ROW2> rows;
    for (ULONG i = 0; i < t->NumEntries; ++i) {
        const MIB_IF_ROW2 &r = t->Table[i];
        if (r.InterfaceAndOperStatusFlags.FilterInterface || r.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        const bool wifi = r.Type == IF_TYPE_IEEE80211;
        if (!wifi && r.Type != IF_TYPE_ETHERNET_CSMACD && r.Type != IF_TYPE_PPP && r.Type != IF_TYPE_PROP_VIRTUAL && r.Type != IF_TYPE_TUNNEL && r.Type != 53) continue;
        if (r.Type == IF_TYPE_TUNNEL && r.OperStatus != IfOperStatusUp) continue;
        // Wi-Fi Direct's virtual adapters
        if (wcsstr(r.Description, L"Wi-Fi Direct") || wcsstr(r.Description, L"WAN Miniport") || wcsstr(r.Description, L"Kernel Debug")) continue;
        rows.push_back(r);
    }
    FreeMibTable(t);
    std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.InterfaceIndex < b.InterfaceIndex; });
    int wl = 0, en = 0, tun = 0;
    for (const auto &r : rows) {
        NetName n;
        const bool wifi = r.Type == IF_TYPE_IEEE80211, virt = !wifi && !r.InterfaceAndOperStatusFlags.HardwareInterface;
        n.name = wifi ? "wlan" + std::to_string(wl++) : virt ? "tun" + std::to_string(tun++) : "eth" + std::to_string(en++);
        n.alias = r.Alias; n.guid = r.InterfaceGuid; n.index = r.InterfaceIndex; n.luid = r.InterfaceLuid; n.type = r.Type;
        n.up = r.OperStatus == IfOperStatusUp; n.rx = r.InOctets; n.tx = r.OutOctets;
        out.push_back(n);
    }
    return out;
}
