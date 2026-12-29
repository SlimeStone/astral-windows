// nmcli, over Windows' own Wi-Fi and network interfaces.
#include "tools.h"
#include "win.h"
#include <wlanapi.h>
#include <ras.h>
#include <ws2tcpip.h>
#include <cmath>
#include <map>
#include <set>

static HANDLE s_wlan = nullptr;
static std::string esc(const std::string &s) { std::string o; for (char c : s) { if (c == ':' || c == '\\') o += '\\'; o += c; } return o; }
static bool wlan() { DWORD v = 0; return s_wlan || WlanOpenHandle(2, nullptr, &v, &s_wlan) == ERROR_SUCCESS; }
static std::string ssidOf(const DOT11_SSID &s) { return {reinterpret_cast<const char *>(s.ucSSID), s.uSSIDLength}; }
static std::string macOf(const UCHAR *m) { char b[20]; snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]); return b; }
static const NetName *wifiDevice(const std::vector<NetName> &l) { for (const auto &n : l) if (n.type == IF_TYPE_IEEE80211) return &n; return nullptr; }

struct Address { std::string ip, gateway, dns; };
static std::map<NET_IFINDEX, Address> addresses()
{
    std::map<NET_IFINDEX, Address> out;
    ULONG size = 32768;
    std::vector<BYTE> b(size);
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES *>(b.data()), &size) == ERROR_BUFFER_OVERFLOW) {
        b.resize(size);
        if (GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES *>(b.data()), &size) != NO_ERROR) return out;
    }
    const auto text = [](const SOCKET_ADDRESS &a) { char t[64] = ""; inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in *>(a.lpSockaddr)->sin_addr, t, sizeof t); return std::string(t); };
    for (auto *a = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(b.data()); a; a = a->Next) {
        Address &r = out[a->IfIndex];
        if (a->OperStatus != IfOperStatusUp) continue;
        for (auto *u = a->FirstUnicastAddress; u; u = u->Next) { if (!r.ip.empty()) r.ip += " | "; r.ip += text(u->Address) + "/" + std::to_string(u->OnLinkPrefixLength); }
        if (a->FirstGatewayAddress) r.gateway = text(a->FirstGatewayAddress->Address);
        for (auto *d = a->FirstDnsServerAddress; d; d = d->Next) r.dns += (r.dns.empty() ? "" : ",") + text(d->Address);
    }
    return out;
}
static NET_IFINDEX primary()
{
    DWORD i = 0;
    return GetBestInterface(htonl(0x01010101), &i) == NO_ERROR ? i : 0;
}

// ── Connections as NetworkManager would list them ───────────────────────────
struct Conn { std::string name, uuid, type, device, state; GUID guid{}; };
static std::string uuidOf(const std::string &kind, const std::string &name) // the same every time
{
    unsigned long long h[2] = {1469598103934665603ull, 1099511628211ull};
    for (char c : kind + "/" + name) for (auto &x : h) { x ^= static_cast<unsigned char>(c); x *= 1099511628211ull; }
    char b[40];
    snprintf(b, sizeof b, "%08x-%04x-%04x-%04x-%012llx", unsigned(h[0] >> 32), unsigned(h[0] >> 16) & 0xffff, unsigned(h[0]) & 0xffff, unsigned(h[1] >> 48) & 0xffff, h[1] & 0xffffffffffffull);
    return b;
}
static std::string connectedSsid(const GUID &g, std::string *bssid = nullptr, unsigned *rate = nullptr)
{
    DWORD size = 0; WLAN_CONNECTION_ATTRIBUTES *c = nullptr; std::string s;
    if (WlanQueryInterface(s_wlan, &g, wlan_intf_opcode_current_connection, nullptr, &size, reinterpret_cast<void **>(&c), nullptr) == ERROR_SUCCESS) {
        if (c->isState == wlan_interface_state_connected) {
            s = ssidOf(c->wlanAssociationAttributes.dot11Ssid);
            if (bssid) *bssid = macOf(c->wlanAssociationAttributes.dot11Bssid);
            if (rate) *rate = c->wlanAssociationAttributes.ulRxRate / 1000;
        }
        WlanFreeMemory(c);
    }
    return s;
}
static std::set<std::wstring> activeVpns()
{
    std::set<std::wstring> out;
    RASCONNW list[16]; list[0].dwSize = sizeof(RASCONNW);
    DWORD size = sizeof list, n = 0;
    if (RasEnumConnectionsW(list, &size, &n) == 0) for (DWORD i = 0; i < n; ++i) out.insert(list[i].szEntryName);
    return out;
}
static std::vector<Conn> connections()
{
    std::vector<Conn> out;
    const auto names = netNames();
    if (const NetName *w = wifiDevice(names); w && wlan()) {
        const std::string on = connectedSsid(w->guid);
        WLAN_PROFILE_INFO_LIST *l = nullptr;
        if (WlanGetProfileList(s_wlan, &w->guid, nullptr, &l) == ERROR_SUCCESS) {
            for (DWORD i = 0; i < l->dwNumberOfItems; ++i) {
                const std::string n = utf8(l->ProfileInfo[i].strProfileName);
                out.push_back({n, uuidOf("wifi", n), "802-11-wireless", n == on ? w->name : "", n == on ? "activated" : "", w->guid});
            }
            WlanFreeMemory(l);
        }
    }
    for (const auto &n : names)
        if (n.name.rfind("eth", 0) == 0) out.push_back({utf8(n.alias), uuidOf("eth", n.name), "802-3-ethernet", n.up ? n.name : "", n.up ? "activated" : "", n.guid});
    const auto up = activeVpns();
    RASENTRYNAMEW e[64]; e[0].dwSize = sizeof(RASENTRYNAMEW);
    DWORD size = sizeof e, n = 0;
    if (RasEnumEntriesW(nullptr, nullptr, e, &size, &n) == 0)
        for (DWORD i = 0; i < n; ++i) { const std::string name = utf8(e[i].szEntryName); const bool on = up.count(e[i].szEntryName); out.push_back({name, uuidOf("vpn", name), "vpn", on ? "ppp0" : "", on ? "activated" : ""}); }
    // Tunnels other clients bring (WireGuard, Tailscale…)
    for (const auto &t : names)
        if (t.name.rfind("tun", 0) == 0 && t.up && (t.type == 53 || t.type == IF_TYPE_PROP_VIRTUAL) && !up.count(t.alias)) out.push_back({utf8(t.alias), uuidOf("tun", utf8(t.alias)), "wireguard", t.name, "activated", t.guid});
    return out;
}

// ── Wi-Fi ───────────────────────────────────────────────────────────────────
static HANDLE s_event = nullptr; static DWORD s_what = 0, s_reason = 0;
static void WINAPI heard(WLAN_NOTIFICATION_DATA *d, void *)
{
    if (d->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM) return;
    s_what = d->NotificationCode;
    if (d->pData && (d->NotificationCode == wlan_notification_acm_connection_complete || d->NotificationCode == wlan_notification_acm_connection_attempt_fail))
        s_reason = static_cast<WLAN_CONNECTION_NOTIFICATION_DATA *>(d->pData)->wlanReasonCode;
    SetEvent(s_event);
}
static void listen() { s_event = CreateEventW(nullptr, FALSE, FALSE, nullptr); WlanRegisterNotification(s_wlan, WLAN_NOTIFICATION_SOURCE_ACM, FALSE, heard, nullptr, nullptr, nullptr); }

static std::string xml(const std::string &s) { std::string o; for (char c : s) o += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '"' ? "&quot;" : c == '\'' ? "&apos;" : std::string(1, c); return o; }
static int wifiList()
{
    const auto names = netNames();
    const NetName *w = wifiDevice(names);
    if (!w || !wlan()) return 0;
    std::string onBssid; unsigned rate = 0;
    const std::string on = connectedSsid(w->guid, &onBssid, &rate);
    WLAN_AVAILABLE_NETWORK_LIST *nets = nullptr;
    std::map<std::string, std::string> security;
    if (WlanGetAvailableNetworkList(s_wlan, &w->guid, 0, nullptr, &nets) == ERROR_SUCCESS) {
        for (DWORD i = 0; i < nets->dwNumberOfItems; ++i) {
            const auto &n = nets->Network[i];
            std::string s;
            switch (n.dot11DefaultAuthAlgorithm) {
            case DOT11_AUTH_ALGO_80211_OPEN: s = n.bSecurityEnabled ? "WEP" : ""; break;
            case DOT11_AUTH_ALGO_80211_SHARED_KEY: s = "WEP"; break;
            case DOT11_AUTH_ALGO_WPA: s = "WPA1 802.1X"; break;
            case DOT11_AUTH_ALGO_WPA_PSK: s = "WPA1"; break;
            case DOT11_AUTH_ALGO_RSNA: s = "WPA2 802.1X"; break;
            case DOT11_AUTH_ALGO_RSNA_PSK: s = "WPA2"; break;
            case 9: s = "WPA3"; break;           // WPA3-SAE
            case 8: case 11: s = "WPA3 802.1X"; break;
            case 10: s = ""; break;              // OWE
            default: s = n.bSecurityEnabled ? "WPA2" : "";
            }
            security[ssidOf(n.dot11Ssid)] = s;
        }
        WlanFreeMemory(nets);
    }
    WLAN_BSS_LIST *l = nullptr;
    if (WlanGetNetworkBssList(s_wlan, &w->guid, nullptr, dot11_BSS_type_infrastructure, FALSE, nullptr, &l) != ERROR_SUCCESS) return 0;
    for (DWORD i = 0; i < l->dwNumberOfItems; ++i) {
        const auto &b = l->wlanBssEntries[i];
        const std::string ssid = ssidOf(b.dot11Ssid), bssid = macOf(b.dot11Bssid);
        const int mhz = int(b.ulChCenterFrequency / 1000);
        const int chan = mhz == 2484 ? 14 : mhz < 2500 ? (mhz - 2407) / 5 : mhz < 5950 ? (mhz - 5000) / 5 : (mhz - 5950) / 5;
        // The width is in the beacon: HT's secondary channel, VHT's and HE's.
        int width = 20;
        const BYTE *ie = reinterpret_cast<const BYTE *>(&b) + b.ulIeOffset, *end = ie + b.ulIeSize;
        for (; ie + 2 <= end && ie + 2 + ie[1] <= end; ie += 2 + ie[1]) {
            if (ie[0] == 61 && ie[1] >= 2 && (ie[3] & 3)) width = std::max(width, 40);
            if (ie[0] == 192 && ie[1] >= 3 && ie[2] == 1) width = std::max(width, ie[4] && std::abs(int(ie[4]) - int(ie[3])) == 8 ? 160 : 80);
        }
        double best = 0;
        for (ULONG r = 0; r < b.wlanRateSet.uRateSetLength / sizeof(USHORT); ++r) best = std::max(best, (b.wlanRateSet.usRateSet[r] & 0x7fff) * 0.5);
        const bool active = ssid == on && bssid == onBssid;
        if (width > 20 || b.dot11BssPhyType >= dot11_phy_type_ht) best = width >= 160 ? 2402 : width >= 80 ? 1201 : width >= 40 ? 270 : 130;
        const std::string sec = security.count(ssid) ? security[ssid] : (b.usCapabilityInformation & 0x10) ? "WPA2" : "";
        printf("%s:%lu:%d MHz:%s:%s:%s:%d:%d MHz:%u Mbit/s:%s\n", active ? "yes" : "no", b.uLinkQuality, mhz, esc(ssid).c_str(), esc(bssid).c_str(), sec.c_str(), chan, width, active && rate ? rate : unsigned(best), w->name.c_str());
    }
    WlanFreeMemory(l);
    return 0;
}
static int wifiConnect(const std::string &name, const std::string &password, const std::string &bssid)
{
    const auto names = netNames();
    const NetName *w = wifiDevice(names);
    if (!w || !wlan()) { fputs("Error: No Wi-Fi device found.\n", stderr); return 1; }
    std::wstring profile = wide(name);
    PWSTR text = nullptr; DWORD flags = 0;
    bool known = WlanGetProfile(s_wlan, &w->guid, profile.c_str(), nullptr, &text, &flags, nullptr) == ERROR_SUCCESS, made = false;
    if (text) WlanFreeMemory(text);
    if (!known || !password.empty()) {
        std::string auth = "open", cipher = "none";
        bool found = false, secured = false;
        WLAN_AVAILABLE_NETWORK_LIST *nets = nullptr;
        if (WlanGetAvailableNetworkList(s_wlan, &w->guid, 0, nullptr, &nets) == ERROR_SUCCESS) {
            for (DWORD i = 0; i < nets->dwNumberOfItems; ++i) {
                const auto &n = nets->Network[i];
                if (ssidOf(n.dot11Ssid) != name) continue;
                found = true; secured = n.bSecurityEnabled;
                if (n.dot11DefaultAuthAlgorithm == 9) { auth = "WPA3SAE"; cipher = "AES"; }
                else if (n.dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_WPA_PSK) { auth = "WPAPSK"; cipher = n.dot11DefaultCipherAlgorithm == DOT11_CIPHER_ALGO_TKIP ? "TKIP" : "AES"; }
                else if (n.dot11DefaultAuthAlgorithm == 10) { auth = "OWE"; cipher = "AES"; }
                else if (secured) { auth = "WPA2PSK"; cipher = n.dot11DefaultCipherAlgorithm == DOT11_CIPHER_ALGO_TKIP ? "TKIP" : "AES"; }
            }
            WlanFreeMemory(nets);
        }
        if (!found) { fprintf(stderr, "Error: No network with SSID '%s' found.\n", name.c_str()); return 10; }
        if (secured && password.empty()) { fputs("Error: Connection activation failed: Secrets were required, but not provided.\n", stderr); return 4; }
        std::string key;
        if (secured) key = "<sharedKey><keyType>" + std::string(password.size() == 64 ? "networkKey" : "passPhrase") + "</keyType><protected>false</protected><keyMaterial>" + xml(password) + "</keyMaterial></sharedKey>";
        const std::string p = "<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>" + xml(name) + "</name><SSIDConfig><SSID><name>" + xml(name)
            + "</name></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>auto</connectionMode><MSM><security><authEncryption><authentication>" + auth + "</authentication><encryption>" + cipher
            + "</encryption><useOneX>false</useOneX></authEncryption>" + key + "</security></MSM></WLANProfile>";
        DWORD why = 0;
        if (WlanSetProfile(s_wlan, &w->guid, 0, wide(p).c_str(), nullptr, TRUE, nullptr, &why) != ERROR_SUCCESS) { fputs("Error: the password is not valid for this network.\n", stderr); return 4; }
        made = !known;
    }
    listen();
    WLAN_CONNECTION_PARAMETERS c{};
    c.wlanConnectionMode = wlan_connection_mode_profile;
    c.strProfile = profile.c_str();
    c.dot11BssType = dot11_BSS_type_infrastructure;
    DOT11_BSSID_LIST one{};
    if (bssid.size() == 17) {
        one.Header = {NDIS_OBJECT_TYPE_DEFAULT, DOT11_BSSID_LIST_REVISION_1, sizeof one};
        one.uNumOfEntries = one.uTotalNumOfEntries = 1;
        for (int i = 0; i < 6; ++i) one.BSSIDs[0][i] = UCHAR(strtoul(bssid.substr(size_t(i) * 3, 2).c_str(), nullptr, 16));
        c.pDesiredBssidList = &one;
    }
    if (WlanConnect(s_wlan, &w->guid, &c, nullptr) != ERROR_SUCCESS) { fputs("Error: Connection activation failed.\n", stderr); return 4; }
    const ULONGLONG until = GetTickCount64() + 20000;
    while (GetTickCount64() < until) {
        WaitForSingleObject(s_event, 1000);
        const bool ended = s_what == wlan_notification_acm_connection_complete || s_what == wlan_notification_acm_connection_attempt_fail;
        if (ended && s_reason == WLAN_REASON_CODE_SUCCESS && connectedSsid(w->guid) == name) {
            for (int i = 0; i < 20; ++i) { // and an address
                const auto a = addresses();
                if (const auto it = a.find(w->index); it != a.end() && !it->second.ip.empty() && it->second.ip.rfind("169.254", 0) != 0) break;
                Sleep(300);
            }
            printf("Device '%s' successfully activated with '%s'.\n", w->name.c_str(), uuidOf("wifi", name).c_str());
            return 0;
        }
        if (ended && s_reason != WLAN_REASON_CODE_SUCCESS) {
            if (made) WlanDeleteProfile(s_wlan, &w->guid, profile.c_str(), nullptr);
            fputs("Error: Connection activation failed: Secrets were required, but not provided.\n", stderr);
            return 4;
        }
    }
    if (made) WlanDeleteProfile(s_wlan, &w->guid, profile.c_str(), nullptr);
    fputs("Error: Timeout expired.\n", stderr);
    return 3;
}
static int quiet(std::wstring cmd)
{
    STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{}; DWORD code = 1;
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return 1;
    WaitForSingleObject(pi.hProcess, 60000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return int(code);
}

// ── For scripts/network-links.py ────────────────────────────────────────────
static int links()
{
    const auto a = addresses();
    const NET_IFINDEX first = primary();
    std::string main, out;
    for (const auto &n : netNames()) {
        if (n.index == first) main = n.name;
        const bool cell = n.type == 243 || n.type == 244;
        if (n.name.rfind("eth", 0) != 0 && !cell) continue;
        const std::string alias = utf8(n.alias);
        std::string low = alias;
        for (char &c : low) c = char(tolower(static_cast<unsigned char>(c)));
        const bool bt = low.find("bluetooth") != std::string::npos;
        std::string ip = a.count(n.index) ? a.at(n.index).ip : "";
        ip = ip.substr(0, ip.find('/'));
        out += (out.empty() ? "" : ",") + ("{\"name\":" + json(alias) + ",\"uuid\":" + json(uuidOf("eth", n.name)) + ",\"type\":\"" + (bt ? "bluetooth" : cell ? "gsm" : "ethernet") + "\",\"kind\":\"" + (bt ? "bluetooth" : cell ? "mobile" : "ethernet")
            + "\",\"device\":" + json(n.name) + ",\"active\":" + (n.up ? "true" : "false") + ",\"available\":" + (n.up ? "true" : "false") + ",\"title\":" + json(low.rfind("ethernet", 0) == 0 ? "Ethernet" : alias) + ",\"address\":" + json(ip) + "}");
    }
    printf("{\"primary\":%s,\"links\":[%s]}\n", json(main).c_str(), out.c_str());
    return 0;
}
static void CALLBACK changed(void *, MIB_IPINTERFACE_ROW *, MIB_NOTIFICATION_TYPE) { SetEvent(s_event); }

int nmcli(const Args &in)
{
    WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa);
    Args a; std::string fields;
    for (size_t i = 0; i < in.size(); ++i) {
        if ((in[i] == "-g" || in[i] == "-f" || in[i] == "--fields") && i + 1 < in.size()) fields = in[++i];
        else if (in[i] == "-t" || in[i] == "--terse" || in[i] == "-w") { if (in[i] == "-w") ++i; }
        else a.push_back(in[i]);
    }
    const auto at = [&](size_t i) { return i < a.size() ? a[i] : std::string(); };
    const auto is = [&](size_t i, const char *full) { return !at(i).empty() && std::string(full).rfind(at(i), 0) == 0; };
    if (at(0) == "links-json") return links();
    if (at(0) == "monitor") {
        wlan();
        listen();
        HANDLE n = nullptr;
        NotifyIpInterfaceChange(AF_UNSPEC, changed, nullptr, FALSE, &n);
        const HANDLE parent = parentProcess(), either[2] = {s_event, parent};
        for (;;) {
            if (WaitForMultipleObjects(parent ? 2 : 1, either, FALSE, INFINITE) != WAIT_OBJECT_0) return 0;
            Sleep(150); // several come at once
            ResetEvent(s_event);
            if (puts("network changed") < 0 || fflush(stdout)) return 0;
        }
    }
    if (is(0, "radio")) {
        std::string r;
        if (!at(2).empty()) askHost("radio", {"wifi", at(2)}, &r); else askHost("radio", {"wifi"}, &r);
        if (at(2).empty()) puts(r.find("\"on\":true") != std::string::npos ? "enabled" : "disabled");
        return 0;
    }
    if (is(0, "device") || at(0) == "dev") {
        if (is(1, "wifi")) {
            if (is(2, "connect")) {
                std::string pw, b;
                for (size_t i = 4; i + 1 < a.size(); i += 2) { if (a[i] == "password") pw = a[i + 1]; if (a[i] == "bssid") b = a[i + 1]; }
                return wifiConnect(at(3), pw, b);
            }
            for (size_t i = 0; i + 1 < a.size(); ++i)
                if (a[i] == "--rescan" && a[i + 1] == "yes" && wlan()) {
                    const auto names = netNames();
                    if (const NetName *w = wifiDevice(names)) {
                        listen();
                        WlanScan(s_wlan, &w->guid, nullptr, nullptr, nullptr);
                        const ULONGLONG until = GetTickCount64() + 5000;
                        while (GetTickCount64() < until && s_what != wlan_notification_acm_scan_complete && s_what != wlan_notification_acm_scan_fail) WaitForSingleObject(s_event, 500);
                    }
                }
            return fields.empty() ? 0 : wifiList();
        }
        const auto names = netNames();
        const auto ad = addresses();
        if (is(1, "show") && !at(2).empty()) {
            for (const auto &n : names)
                if (n.name == at(2)) { const Address x = ad.count(n.index) ? ad.at(n.index) : Address(); printf("%s\n%s\n", x.ip.c_str(), x.gateway.c_str()); return 0; }
            return 10;
        }
        for (const auto &n : names) printf("%s:%s:%s\n", n.name.c_str(), n.type == IF_TYPE_IEEE80211 ? "wifi" : "ethernet", n.up ? "connected" : "disconnected");
        return 0;
    }
    if (is(0, "connection")) {
        const auto all = connections();
        std::string id = at(2);
        if (id == "id" || id == "uuid" || id == "path") id = at(3);
        const auto it = std::find_if(all.begin(), all.end(), [&](const Conn &c) { return c.uuid == id || c.name == id; });
        if (is(1, "show")) {
            if (id.empty()) {
                for (const auto &c : all) {
                    if (fields == "NAME,TYPE") printf("%s:%s\n", esc(c.name).c_str(), c.type.c_str());
                    else if (fields == "NAME,UUID,TYPE,DEVICE,STATE") printf("%s:%s:%s:%s:%s\n", esc(c.name).c_str(), c.uuid.c_str(), c.type.c_str(), c.device.c_str(), c.state.c_str());
                    else printf("%s:%s:%s:%s:%s:%s\n", esc(c.name).c_str(), c.uuid.c_str(), c.type.c_str(), c.state.empty() ? "no" : "yes", c.device.c_str(), c.state.c_str());
                }
                return 0;
            }
            if (it == all.end()) return 10;
            const auto ad = addresses();
            Address x;
            for (const auto &n : netNames()) if ((n.name == it->device || utf8(n.alias) == it->name) && ad.count(n.index)) x = ad.at(n.index);
            puts(fields == "ipv4.dns" ? x.dns.c_str() : x.ip.c_str());
            return 0;
        }
        if (is(1, "modify")) return 0;
        if (it == all.end()) { fprintf(stderr, "Error: unknown connection '%s'.\n", id.c_str()); return 10; }
        const std::wstring name = wide(it->name);
        if (is(1, "up")) {
            if (it->type == "802-11-wireless") { std::string b; for (size_t i = 2; i + 1 < a.size(); ++i) if (a[i] == "ap") b = a[i + 1]; return wifiConnect(it->name, "", b); }
            if (it->type == "vpn") return quiet(L"rasdial.exe \"" + name + L"\"") ? (fputs("Error: Connection activation failed.\n", stderr), 4) : 0;
            fputs("Error: Connection activation failed: No suitable device found for this connection (device not available because carrier is off).\n", stderr);
            return 4;
        }
        if (is(1, "down")) {
            if (it->type == "802-11-wireless") return WlanDisconnect(s_wlan, &it->guid, nullptr) == ERROR_SUCCESS ? 0 : 1;
            if (it->type == "vpn") return quiet(L"rasdial.exe \"" + name + L"\" /disconnect");
            fputs("Error: Windows keeps wired connections up.\n", stderr);
            return 1;
        }
        if (is(1, "delete")) {
            if (it->type == "802-11-wireless") return WlanDeleteProfile(s_wlan, &it->guid, name.c_str(), nullptr) == ERROR_SUCCESS ? 0 : 1;
            if (it->type == "vpn") return RasDeleteEntryW(nullptr, name.c_str()) == 0 ? 0 : 1;
            return 1;
        }
    }
    return 0;
}
