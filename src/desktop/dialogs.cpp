#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "dialogs.hpp"
#include "dialog_ids.h"

namespace prefneko::ui {
std::wstring wide(std::string_view value) {
    if (value.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    std::wstring result(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), n);
    return result;
}
std::string narrow(std::wstring_view value) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), n, nullptr, nullptr);
    return result;
}

namespace {
struct Confirm {
    const wchar_t* title;
    std::wstring message;
    const wchar_t* accept;
};
INT_PTR CALLBACK confirmProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        const auto& data = *reinterpret_cast<Confirm*>(lp);
        SetWindowTextW(dlg, data.title);
        SetDlgItemTextW(dlg, IDC_DIALOG_MESSAGE, data.message.c_str());
        SetDlgItemTextW(dlg, IDOK, data.accept);
        SetFocus(GetDlgItem(dlg, IDCANCEL)); return FALSE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        EndDialog(dlg, LOWORD(wp)); return TRUE;
    }
    if (msg == WM_CLOSE) { EndDialog(dlg, IDCANCEL); return TRUE; }
    return FALSE;
}
bool confirm(HWND owner, Confirm data) {
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CONFIRM_DISCARD), owner,
                           confirmProc, reinterpret_cast<LPARAM>(&data)) == IDOK;
}
}
bool confirmExit(HWND owner) {
    return confirm(owner, {L"关闭 PrefNeko？",
        L"仍有未清空的采样记录。关闭将停止所有设备的采样，并清空本次运行的全部记录，包括已暂停、隐藏和离线设备的历史。\n\n设备列表、别名和已导出的文件不会受影响。要保留记录，请取消并先导出。",
        L"关闭并清空"});
}
}
