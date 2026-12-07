// Opt-in Win32 smoke test: never switches the input desktop or sends global input.
// The test UI starts beside a fake adb.exe with a temporary LOCALAPPDATA.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "dialog_ids.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
template<class F> auto until(F f, const char* what) {
    auto end = std::chrono::steady_clock::now()+8s;
    for (;;) {
        auto result = f();
        if (result) return result;
        check(std::chrono::steady_clock::now()<end, what);
        std::this_thread::sleep_for(50ms);
    }
}
struct Desktop {
    HDESK previous = GetThreadDesktop(GetCurrentThreadId());
    std::wstring name = L"PrefNekoUITest"+std::to_wstring(GetCurrentProcessId());
    HDESK isolated = CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    Desktop() { check(isolated && SetThreadDesktop(isolated), "need permission to create a private desktop"); }
    ~Desktop() { SetThreadDesktop(previous); CloseDesktop(isolated); }
};
struct Fixture {
    fs::path dir = fs::temp_directory_path()/(L"PrefNekoUITest-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    fs::path config = dir/L"local"/L"PrefNeko"/L"devices.tsv";
    ~Fixture() { if (std::uncaught_exceptions()) std::cerr << "test catalog: " << saved(); std::error_code ec; fs::remove_all(dir,ec); }
    std::string saved() {
        std::ifstream in(config,std::ios::binary);
        return {(std::istreambuf_iterator<char>(in)),{}};
    }
};
struct App {
    PROCESS_INFORMATION pi{};
    HWND main{};
    App(const Fixture& fx, Desktop& desktop) {
        STARTUPINFOW si{sizeof(si)}; si.lpDesktop=desktop.name.data();
        check(CreateProcessW((fx.dir/L"PrefNekoUI.exe").c_str(),nullptr,nullptr,nullptr,FALSE,0,nullptr,fx.dir.c_str(),&si,&pi),
              "launch test UI");
    }
    ~App() {
        if (WaitForSingleObject(pi.hProcess,0)==WAIT_TIMEOUT) {
            TerminateProcess(pi.hProcess,1); WaitForSingleObject(pi.hProcess,5000);
        }
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
    struct Query { DWORD pid; std::wstring title; HWND found{}; };
    static BOOL CALLBACK find(HWND w, LPARAM arg) {
        auto& q = *reinterpret_cast<Query*>(arg);
        DWORD pid{}; GetWindowThreadProcessId(w,&pid);
        if (pid==q.pid && IsWindowVisible(w)) {
            wchar_t title[128]{}; GetWindowTextW(w,title,128);
            if (q.title.empty()) {
                char utf8[512]{}; WideCharToMultiByte(CP_UTF8,0,title,-1,utf8,sizeof(utf8),nullptr,nullptr);
                char cls[128]{}; GetClassNameA(w,cls,128); RECT r{}; GetWindowRect(w,&r);
                std::cerr << "visible window: " << cls << " '" << utf8 << "' dpi=" << GetDpiForWindow(w) << " rect=" << r.left << "," << r.top << "," << r.right << "," << r.bottom << '\n';
            }
            if (!q.title.empty() && q.title==title) { q.found=w; return FALSE; }
        }
        return TRUE;
    }
    HWND window(const wchar_t* title, const char* error) const {
        try { return until([&] {Query q{pi.dwProcessId,title}; EnumWindows(find,reinterpret_cast<LPARAM>(&q)); return q.found;},error); }
        catch (...) { Query q{pi.dwProcessId,L""}; EnumWindows(find,reinterpret_cast<LPARAM>(&q)); throw; }
    }
    void clickMain(int dipX,int dipY) {
        auto dpi=GetDpiForWindow(main);
        auto point=MAKELPARAM(MulDiv(dipX,dpi,96),MulDiv(dipY,dpi,96));
        check(PostMessageW(main,WM_LBUTTONDOWN,MK_LBUTTON,point),"post down");
        check(PostMessageW(main,WM_LBUTTONUP,0,point),"post up");
    }
    void ready(Fixture& fx) {
        main=window(L"PrefNeko — 性能监控","main window did not appear");
        until([&]{return fx.saved().find("B\tSimulated B")!=std::string::npos;}, "fake B not discovered");
        SendMessageW(main,WM_TIMER,1,0); UpdateWindow(main); // refresh the Direct2D hit map
    }
    HWND manage() {
        clickMain(131,261);
        return window(L"管理本地设备","device sidebar management button");
    }
    void exited() {
        check(WaitForSingleObject(pi.hProcess,7000)==WAIT_OBJECT_0, "UI must exit without another prompt");
        DWORD code{}; GetExitCodeProcess(pi.hProcess,&code); check(code==0,"normal UI exit");
    }
};
void press(HWND dlg,int id) {
    HWND control=GetDlgItem(dlg,id);
    check(control && IsWindowEnabled(control),"expected enabled dialog button");
    PostMessageW(dlg,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),reinterpret_cast<LPARAM>(control));
}
void closed(HWND dlg) { until([&]{return !IsWindow(dlg);},"dialog should close"); }
void safeDefault(HWND dlg) { check(LOWORD(SendMessageW(dlg,DM_GETDEFID,0,0))==IDCANCEL,"expected Cancel default"); }
}
int wmain(int argc,wchar_t** argv) {
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        check(argc==3 && fs::path(argv[2]).filename()==L"adb.exe","pass build UI path and test-only adb.exe");
        // Prevent a typo in a manual invocation from running production ADB.
        auto fake=fs::canonical(argv[2]);
        check(fake.parent_path().parent_path().filename()==L"adb" &&
              fake.parent_path().parent_path().parent_path().filename()==L"test-support","fake ADB must come from test-support/adb/<config>");
        Fixture fx;
        check(fs::create_directory(fx.dir),"create temp profile");
        fs::copy_file(fake,fx.dir/L"adb.exe"); fs::copy_file(argv[1],fx.dir/L"PrefNekoUI.exe");
        check(SetEnvironmentVariableW(L"LOCALAPPDATA",(fx.dir/L"local").c_str()) &&
              SetEnvironmentVariableW(L"PREFNEKO_FAKE_DEVICES",L"AB"),"isolate child settings");
        SetEnvironmentVariableW(L"PREFNEKO_FAKE_SAME_MODEL",nullptr);
        SetEnvironmentVariableW(L"PREFNEKO_FAKE_UNAUTHORIZED",nullptr);
        SetEnvironmentVariableW(L"PREFNEKO_FAKE_SLOW",nullptr);
        Desktop privateDesktop;
        {
            App app(fx,privateDesktop); app.ready(fx);
            auto manager=app.manage();
            check(SendDlgItemMessageW(manager,IDC_DEVICE_LIST,LB_GETCOUNT,0,0)==2,"two managed devices");
            const auto original=fx.saved();
            press(manager,IDC_DEVICE_RENAME);
            auto rename=app.window(L"重命名设备","rename dialog");
            check(SendDlgItemMessageW(rename,IDC_DEVICE_NAME,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"未提交")),"set canceled alias"); press(rename,IDCANCEL); closed(rename);
            check(fx.saved()==original,"cancel rename writes nothing");
            press(manager,IDC_DEVICE_RENAME); rename=app.window(L"重命名设备","rename again");
            check(SendDlgItemMessageW(rename,IDC_DEVICE_NAME,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"桌面 A")),"set confirmed alias"); press(rename,IDOK); closed(rename);
            until([&]{return fx.saved().find("桌面 A\t0")!=std::string::npos;},"confirmed rename");
            press(manager,IDC_DEVICE_HIDE);
            until([&]{return fx.saved().find("桌面 A\t1")!=std::string::npos;},"hidden A");
            press(manager,IDC_DEVICE_HIDE);
            until([&]{return fx.saved().find("桌面 A\t0")!=std::string::npos;},"restored A");
            press(manager,IDCANCEL); closed(manager);
            app.clickMain(95,315); // A's sidebar row -> per-device detail
            PostMessageW(app.main,WM_KEYDOWN,VK_SPACE,0);
            std::this_thread::sleep_for(2500ms);
            PostMessageW(app.main,WM_KEYDOWN,VK_SPACE,0); // pause A; B has no samples
            manager=app.manage(); press(manager,IDC_DEVICE_HIDE);
            until([&]{return fx.saved().find("桌面 A\t1")!=std::string::npos;},"hide paused A");
            press(manager,IDC_DEVICE_FORGET); auto del=app.window(L"删除本地设备","delete confirmation");
            safeDefault(del); PostMessageW(del,WM_CLOSE,0,0); closed(del);
            check(fx.saved().find("桌面 A")!=std::string::npos,"close delete dialog keeps device");
            press(manager,IDCANCEL); closed(manager);
            RECT client{}; GetClientRect(app.main,&client);
            app.clickMain(MulDiv(client.right,96,GetDpiForWindow(app.main))-23,15);
            auto exit=app.window(L"关闭 PrefNeko？","caption close must detect hidden paused history");
            safeDefault(exit); PostMessageW(exit,WM_CLOSE,0,0); closed(exit);
            PostMessageW(app.main,WM_SYSCOMMAND,SC_CLOSE,0); exit=app.window(L"关闭 PrefNeko？","system close after cancel preserves history");
            press(exit,IDOK); app.exited();
        }
        {
            App app(fx,privateDesktop); app.ready(fx);
            auto manager=app.manage(); press(manager,IDC_DEVICE_FORGET);
            auto del=app.window(L"删除本地设备","delete restored hidden A");
            press(del,IDOK); closed(del);
            until([&]{return fx.saved().find("桌面 A")==std::string::npos;},"delete confirmed");
            check(SendDlgItemMessageW(manager,IDC_DEVICE_LIST,LB_GETCOUNT,0,0)==1,"B still available");
            press(manager,IDCANCEL); closed(manager);
            PostMessageW(app.main,WM_CLOSE,0,0); app.exited(); // no session histories restored
        }
        std::cout<<"PASS private Windows desktop, fake ADB, manager and exit dialogs\n"; return 0;
    } catch (const std::exception& e) { std::cerr<<"FAIL "<<e.what()<<'\n'; return 1; }
}
