#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "dialogs.hpp"
#include "dialog_ids.h"
#include "monitor_fleet.hpp"
#include <algorithm>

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
template<class T>
T& context(HWND dlg, UINT msg, LPARAM lp) {
    if (msg == WM_INITDIALOG) SetWindowLongPtrW(dlg, DWLP_USER, lp);
    return *reinterpret_cast<T*>(GetWindowLongPtrW(dlg, DWLP_USER));
}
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
struct Rename { std::wstring serial, name; };
INT_PTR CALLBACK renameProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        auto& data = context<Rename>(dlg,msg,lp);
        SetDlgItemTextW(dlg, IDC_DIALOG_MESSAGE, (L"设备 ID：" + data.serial).c_str());
        SendDlgItemMessageW(dlg, IDC_DEVICE_NAME, EM_SETLIMITTEXT, 80, 0);
        SetDlgItemTextW(dlg, IDC_DEVICE_NAME, data.name.c_str());
        SendDlgItemMessageW(dlg, IDC_DEVICE_NAME, EM_SETSEL, 0, -1);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        wchar_t buf[81]{};
        GetDlgItemTextW(dlg, IDC_DEVICE_NAME, buf, 81);
        auto& name = context<Rename>(dlg,msg,lp).name;
        name = buf;
        auto first = name.find_first_not_of(L" \t\u3000"), last = name.find_last_not_of(L" \t\u3000");
        name = first == name.npos ? L"" : name.substr(first, last-first+1);
        EndDialog(dlg, IDOK); return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        EndDialog(dlg, IDCANCEL); return TRUE;
    }
    return FALSE;
}
struct Row {
    std::string serial, alias;
    std::wstring label;
    bool hidden;
    bool operator==(const Row&) const = default;
};
struct Manager {
    MonitorFleet& fleet;
    std::vector<Row> rows;
    int selection(HWND dlg) const {
        return static_cast<int>(SendDlgItemMessageW(dlg, IDC_DEVICE_LIST, LB_GETCURSEL, 0, 0));
    }
    void controls(HWND dlg) const {
        const int i = selection(dlg);
        bool selected = i >= 0 && static_cast<size_t>(i) < rows.size();
        for (int id : {IDC_DEVICE_RENAME, IDC_DEVICE_HIDE, IDC_DEVICE_FORGET})
            EnableWindow(GetDlgItem(dlg, id), selected);
        SetDlgItemTextW(dlg, IDC_DEVICE_HIDE, selected && rows[i].hidden ? L"恢复显示" : L"隐藏");
    }
    void refresh(HWND dlg) {
        std::vector<Row> next;
        const auto snapshot = fleet.state(false);
        for (const auto& item : snapshot.devices) {
            auto label = wide(item.displayName()) + L"   ·   " + wide(item.device.serial) + L"   ·   " +
                (item.device.state=="device" ? L"在线" : item.device.state=="unauthorized" ? L"未授权" : L"离线") +
                (item.hidden ? L"   ·   已隐藏" : L"");
            next.push_back({item.device.serial, item.alias, std::move(label), item.hidden});
        }
        if (rows != next) {
            HWND list = GetDlgItem(dlg, IDC_DEVICE_LIST);
            int old = selection(dlg);
            std::string serial = old >= 0 && static_cast<size_t>(old) < rows.size() ? rows[old].serial : "";
            SendMessageW(list, WM_SETREDRAW, FALSE, 0);
            SendMessageW(list, LB_RESETCONTENT, 0, 0);
            int selected = -1;
            auto dc = GetDC(list);
            auto font = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(list, WM_GETFONT, 0, 0)));
            LONG extent = 0;
            rows = std::move(next);
            for (size_t i=0; i<rows.size(); ++i) {
                SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(rows[i].label.c_str()));
                SIZE size{};
                GetTextExtentPoint32W(dc, rows[i].label.c_str(), static_cast<int>(rows[i].label.size()), &size);
                extent = std::max(extent, size.cx);
                if (rows[i].serial == serial) selected = static_cast<int>(i);
            }
            SelectObject(dc, font); ReleaseDC(list, dc);
            SendMessageW(list, LB_SETHORIZONTALEXTENT, extent+8, 0);
            if (selected == -1 && !rows.empty()) selected = 0;
            SendMessageW(list, LB_SETCURSEL, selected, 0);
            SendMessageW(list, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(list, nullptr, TRUE);
        }
        SetDlgItemTextW(dlg, IDC_DEVICE_STATUS, !snapshot.settingsError.empty() ? wide(snapshot.settingsError).c_str() :
            rows.empty() ? L"尚未发现设备。" : L"隐藏不停止采样，也不会清空记录。“全部”操作仍包含隐藏设备。");
        controls(dlg);
    }
    void act(HWND dlg, int id) {
        int i = selection(dlg);
        if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
        const auto row = rows[i]; // A nested native dialog pumps discovery timer messages.
        bool ok = true;
        if (id == IDC_DEVICE_HIDE) ok = fleet.setHidden(row.serial, !row.hidden);
        else if (id == IDC_DEVICE_RENAME) {
            Rename data{wide(row.serial), wide(row.alias)};
            if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RENAME_DEVICE), dlg,
                                renameProc, reinterpret_cast<LPARAM>(&data)) == IDOK)
                ok = fleet.renameDevice(row.serial, narrow(data.name));
        } else if (id == IDC_DEVICE_FORGET) {
            if (confirm(dlg, {L"删除本地设备", L"仅删除本机的设备条目和别名，不影响手机或已导出的文件。该设备正在进行的采样将停止，未清空的记录将丢失。\n\n本次运行中，仍连接的设备要断开后再接入才会重新出现。\n\n设备 ID：" + wide(row.serial), L"删除本地条目"}))
                ok = fleet.forget(row.serial);
        }
        refresh(dlg);
        if (!ok) {
            const auto error = fleet.state(false).settingsError;
            MessageBoxW(dlg, error.empty() ? L"未能更改本地设备条目。" : wide(error).c_str(), L"设备设置未保存", MB_ICONWARNING);
        }
    }
};
INT_PTR CALLBACK managerProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        context<Manager>(dlg,msg,lp).refresh(dlg);
        SetTimer(dlg, 1, 1000, nullptr); return TRUE;
    }
    if (msg == WM_TIMER) { context<Manager>(dlg,msg,lp).refresh(dlg); return TRUE; }
    if (msg == WM_COMMAND) {
        switch (LOWORD(wp)) {
        case IDC_DEVICE_LIST: if (HIWORD(wp)==LBN_SELCHANGE) context<Manager>(dlg,msg,lp).controls(dlg); return TRUE;
        case IDC_DEVICE_RENAME: case IDC_DEVICE_HIDE: case IDC_DEVICE_FORGET:
            context<Manager>(dlg,msg,lp).act(dlg, LOWORD(wp)); return TRUE;
        case IDCANCEL: EndDialog(dlg, IDCANCEL); return TRUE;
        }
    }
    if (msg == WM_CLOSE) { EndDialog(dlg, IDCANCEL); return TRUE; }
    return FALSE;
}
}
void manageDevices(HWND owner, MonitorFleet& fleet) {
    Manager manager{fleet, {}};
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_DEVICES), owner,
                    managerProc, reinterpret_cast<LPARAM>(&manager)) == -1)
        MessageBoxW(owner, L"无法打开本地设备管理窗口。", L"PrefNeko", MB_ICONWARNING);
}
bool confirmExit(HWND owner) {
    return confirm(owner, {L"关闭 PrefNeko？",
        L"仍有未清空的采样记录。关闭将停止所有设备的采样，并清空本次运行的全部记录，包括已暂停、隐藏和离线设备的历史。\n\n设备列表、别名和已导出的文件不会受影响。要保留记录，请取消并先导出。",
        L"关闭并清空"});
}
}
