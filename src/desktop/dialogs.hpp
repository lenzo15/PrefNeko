#pragma once
#include <windows.h>
#include <string>
#include <string_view>

namespace prefneko { class MonitorFleet; }
namespace prefneko::ui {
std::wstring wide(std::string_view value);
std::string narrow(std::wstring_view value);
void manageDevices(HWND owner, MonitorFleet& fleet);
bool confirmExit(HWND owner);
}
