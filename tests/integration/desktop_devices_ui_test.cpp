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
        // Finish layout before hitting the Direct2D controls. An accidental modal must fail, not hang the test.
        UpdateWindow(main);
        DWORD_PTR result{};
        check(SendMessageTimeoutW(main,WM_LBUTTONDOWN,MK_LBUTTON,point,SMTO_BLOCK,2000,&result)!=0,"click down");
        check(SendMessageTimeoutW(main,WM_LBUTTONUP,0,point,SMTO_BLOCK,2000,&result)!=0,"click up");
    }
    void ready(Fixture& fx) {
        main=window(L"PrefNeko — 性能监控","main window did not appear");
        until([&]{return fx.saved().find("B\tSimulated B")!=std::string::npos;}, "fake B not discovered");
        SendMessageW(main,WM_TIMER,1,0); UpdateWindow(main); // refresh the Direct2D hit map
    }
    int right() const {
        RECT r{}; GetClientRect(main,&r); return MulDiv(r.right,96,GetDpiForWindow(main))-28;
    }
    enum CardButton { rename, hide, forget };
    void firstCard(CardButton btn) {
        const int content=right()-246, width=content>=760?(content-18)/2:content;
        clickMain(246+width-(btn==rename?164:btn==hide?100:42),279);
        noDialog();
    }
    void toggleHidden() { clickMain(right()-80,191); noDialog(); }
    void acceptEdit() { clickMain(right()-52,191); noDialog(); }
    void cancelEdit() { clickMain(right()-132,191); noDialog(); }
    HWND editor() const {
        auto child=GetDlgItem(main,IDC_DEVICE_NAME);
        check(child && GetParent(child)==main && IsWindowVisible(child),"rename uses a visible edit inside overview");
        return child;
    }
    void noDialog() const {
        check(IsWindowEnabled(main),"device management must not disable main window");
        bool found=false;
        EnumThreadWindows(pi.dwThreadId,[](HWND w,LPARAM out)->BOOL{
            wchar_t cls[32]{}; GetClassNameW(w,cls,32);
            if(IsWindowVisible(w) && std::wstring_view(cls)==L"#32770"){
                *reinterpret_cast<bool*>(out)=true;return FALSE;
            }
            return TRUE;
        },reinterpret_cast<LPARAM>(&found));
        check(!found,"unexpected device-management dialog");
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
            const auto original=fx.saved();
            app.firstCard(App::rename);
            SendMessageW(app.editor(),WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"未提交"));
            app.cancelEdit();
            check(!GetDlgItem(app.main,IDC_DEVICE_NAME) && fx.saved()==original,"cancel drops only the inline draft");
            app.firstCard(App::rename);
            SendMessageW(app.editor(),WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"桌面 A"));
            SendMessageW(app.main,WM_TIMER,1,0); // discovery refresh must not replace typed text
            app.acceptEdit();
            until([&]{return fx.saved().find("A\tSimulated A\t桌面 A\t0")!=std::string::npos;},"confirmed rename on A");
            app.firstCard(App::hide);
            until([&]{return fx.saved().find("桌面 A\t1")!=std::string::npos;},"hidden A");
            app.firstCard(App::rename);
            check(SendMessageW(app.editor(),WM_GETTEXTLENGTH,0,0)==0,"hidden A removed from default cards; B has no alias");
            PostMessageW(app.editor(),WM_KEYDOWN,VK_ESCAPE,0);
            until([&]{return !GetDlgItem(app.main,IDC_DEVICE_NAME);},"Escape cancels rename");
            app.firstCard(App::hide); // all cards are hidden; recovery must still be reachable
            check(fx.saved().find("B\tSimulated B\t\t1")!=std::string::npos,"hide last visible card");
            app.toggleHidden(); // reveal A's card without restoring it
            app.firstCard(App::hide);
            until([&]{return fx.saved().find("桌面 A\t0")!=std::string::npos;},"restored A");
            app.toggleHidden(); // return to normal cards
            app.clickMain(95,315); // A's sidebar row -> per-device detail
            SendMessageW(app.main,WM_KEYDOWN,VK_SPACE,0);
            std::this_thread::sleep_for(2500ms);
            SendMessageW(app.main,WM_KEYDOWN,VK_SPACE,0); // pause A; B has no samples
            app.clickMain(131,261); app.noDialog(); // shortcut navigates back to the overview
            app.firstCard(App::hide);
            until([&]{return fx.saved().find("桌面 A\t1")!=std::string::npos;},"hide paused A");
            app.toggleHidden();
            app.firstCard(App::forget);
            const int dpi=GetDpiForWindow(app.main);
            const auto confirmPoint=MAKELPARAM(MulDiv(app.right()-52,dpi,96),MulDiv(191,dpi,96));
            SendMessageW(app.main,WM_LBUTTONUP,0,confirmPoint);
            check(fx.saved().find("桌面 A")!=std::string::npos,"delete requires a separate full confirmation click");
            app.cancelEdit();
            check(fx.saved().find("桌面 A")!=std::string::npos,"cancel inline delete preserves device");
            RECT client{}; GetClientRect(app.main,&client);
            app.clickMain(MulDiv(client.right,96,GetDpiForWindow(app.main))-23,15);
            auto exit=app.window(L"关闭 PrefNeko？","caption close must detect hidden paused history");
            safeDefault(exit); PostMessageW(exit,WM_CLOSE,0,0); closed(exit);
            PostMessageW(app.main,WM_SYSCOMMAND,SC_CLOSE,0); exit=app.window(L"关闭 PrefNeko？","system close after cancel preserves history");
            press(exit,IDOK); app.exited();
        }
        {
            App app(fx,privateDesktop); app.ready(fx);
            app.toggleHidden(); app.firstCard(App::forget);
            app.acceptEdit();
            until([&]{return fx.saved().find("桌面 A")==std::string::npos;},"confirmed deletion on overview");
            check(fx.saved().find("B\tSimulated B")!=std::string::npos,"forget only the confirmed serial");
            PostMessageW(app.main,WM_CLOSE,0,0); app.exited(); // no session histories restored
        }
        std::cout<<"PASS private Windows desktop, fake ADB, inline overview actions without dialogs, protected exit\n"; return 0;
    } catch (const std::exception& e) { std::cerr<<"FAIL "<<e.what()<<'\n'; return 1; }
}
