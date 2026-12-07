#pragma once
#include <windows.h>
#include <string>
#include <string_view>

namespace prefneko::ui {
std::wstring wide(std::string_view value);
std::string narrow(std::wstring_view value);
bool confirmExit(HWND owner);
}
