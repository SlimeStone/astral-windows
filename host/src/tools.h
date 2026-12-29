#pragma once
#include <winsock2.h>
#include <windows.h>
#include <string>
#include <vector>
using Args = std::vector<std::string>;
std::wstring wide(const std::string &s);
std::string utf8(const std::wstring &s);
std::string json(const std::string &s);
std::string unjson(const std::string &reply, const char *key); // a string field of a flat object
bool askHost(const std::string &what, const Args &args, std::string *out, const std::string &data = {}); // false: no shell, or it said no
std::string env(const char *name);
HANDLE parentProcess(); // to wait for: helpers that run for ever go with the shell, even a killed one
std::string home();
std::string nativePath(std::string p);
void copyImage(const std::wstring &file);
int nmcli(const Args &a);
int cava(const Args &a);
int screenrecord(const Args &a);
int screenshot(const Args &a);
