#pragma once

#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

struct AdbResult {
    bool ok{};
    std::string text;
};

class Adb {
public:
    Adb();
    // ignoreInterrupt is reserved for bounded cleanup after Ctrl+C.
    AdbResult run(const std::vector<std::string>& args, std::stop_token stop = {}, bool ignoreInterrupt = false) const;
    AdbResult shell(const std::string& serial, std::string_view command, std::stop_token stop = {}, bool ignoreInterrupt = false) const;
private:
    std::wstring path_;
};

bool interrupted();
void installInterruptHandler();
