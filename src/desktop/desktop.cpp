#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <shellapi.h>
#include <wrl/client.h>

#include "monitor_fleet.hpp"
#include "dialogs.hpp"
#include "dialog_ids.h"
#include "app_icon.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <iomanip>
#include <map>
#include <memory>
#include <sstream>
#include <string>

using Microsoft::WRL::ComPtr;
using namespace D2D1;
namespace {
constexpr float side = 218;
constexpr float brandSize = 34; // DIPs in the sidebar.
constexpr UINT_PTR timerId = 1;
const auto ink = ColorF(0x272A36), muted = ColorF(0x9396A5), secondary = ColorF(0x6C7182);
const auto purple = ColorF(0x7866D5), blue = ColorF(0x5C8DDA), teal = ColorF(0x309F90), amber = ColorF(0xCF9852);
const auto lineColor = ColorF(0xE9EAF0), bg = ColorF(0xF7F8FB), white = ColorF(0xFFFFFF);
const D2D1_COLOR_F memoryColors[]={ColorF(0x397FB8),ColorF(0xEE8C2B),ColorF(0x50A83C)};

using prefneko::ui::wide;
using prefneko::ui::narrow;
std::wstring fmt(std::optional<double> v, int digits = 1) {
    if (!v) return L"—";
    std::wostringstream out; out << std::fixed << std::setprecision(digits) << *v; return out.str();
}
std::wstring timeOf(std::chrono::system_clock::time_point time, const wchar_t* format = L"%H:%M:%S") {
    auto t = std::chrono::system_clock::to_time_t(time);
    std::tm local{}; localtime_s(&local, &t);
    std::wostringstream out; out << std::put_time(&local, format); return out.str();
}
D2D1_RECT_F rect(float x, float y, float w, float h) { return RectF(x, y, x + w, y + h); }
bool contains(D2D1_RECT_F r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

// Decode the same embedded ICO as Explorer and the window class. Downsample its
// largest frame once per render target/DPI, preserving the transparent margins.
ComPtr<ID2D1Bitmap> loadBrandBitmap(ID2D1RenderTarget* target, float dpi) {
    ComPtr<IWICImagingFactory> imaging;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&imaging)))) return {};
    const auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),
        MAKEINTRESOURCEW(IDI_PREFNEKO), IMAGE_ICON, 256, 256, LR_DEFAULTCOLOR));
    if (!icon) return {};
    ComPtr<IWICBitmap> source;
    const HRESULT decoded = imaging->CreateBitmapFromHICON(icon, &source);
    DestroyIcon(icon);
    ComPtr<IWICBitmapSource> premultiplied;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<ID2D1Bitmap> result;
    const auto pixels = static_cast<UINT>(std::lround(brandSize * dpi / 96.f));
    if (SUCCEEDED(decoded) &&
        SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, source.Get(), &premultiplied)) &&
        SUCCEEDED(imaging->CreateBitmapScaler(&scaler)) &&
        SUCCEEDED(scaler->Initialize(premultiplied.Get(), pixels, pixels, WICBitmapInterpolationModeFant)))
        target->CreateBitmapFromWicBitmap(scaler.Get(), &result);
    return result;
}

struct Hit { int id; D2D1_RECT_F bounds; std::wstring tip; };
class Desktop {
public:
    explicit Desktop(std::string serial) : monitor(std::move(serial), prefneko::localDeviceFile()) {}
    HWND window{};
    prefneko::MonitorFleet monitor;
    prefneko::State state;
    prefneko::FleetState fleet;
    enum class EditMode { none, rename, forget };
    EditMode editMode = EditMode::none;
    std::string editSerial; // Frozen when a card is clicked, not the currently selected sampler.
    HWND aliasInput{};
    HFONT aliasFont{};
    static constexpr int editCancel=24, editCommit=25, editField=26;
    static constexpr float homeViewport=224;
    struct DeviceAction { std::string serial; int kind; };
    std::map<int, DeviceAction> deviceActions;
    std::map<std::pair<std::string,int>,int> deviceActionIds;
    int nextDeviceAction = 100;
    std::string lastDevice;
    std::vector<Hit> hits;
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> fonts;
    ComPtr<ID2D1HwndRenderTarget> screen;
    ComPtr<ID2D1SolidColorBrush> screenBrush;
    ComPtr<ID2D1Bitmap> screenBrand;
    ID2D1RenderTarget* rt{}; // Active only while painting a scene.
    ComPtr<ID2D1SolidColorBrush> brush;
    std::map<int, ComPtr<IDWriteTextFormat>> formats;
    float dpi = 96, w = 1280, h = 850;
    int hover{}, focus{}, page{}, range = 60, scroll{};
    bool memoryVisible[3]{true,true,true}, memoryRecords{}, gpuRecords{};
    float overviewScroll{}, homeScroll{}, scrollDragOffset{};
    bool drawingOverview{}, draggingScroll{};
    D2D1_RECT_F overviewTrack{}, overviewThumb{};
    std::wstring notice;
    prefneko::Clock::time_point noticeUntil{};
    unsigned long long lastSession{};
    POINT pointer{};
    D2D1_RECT_F mainGraph{}, deviceInfoBounds{};
    struct Confirmation {
        std::vector<std::string> serials;
        std::wstring model;
        int origin{};
        bool all{}, exit{};
    };
    std::optional<Confirmation> confirmation;
    static constexpr int modalCancel=90, modalConfirm=91, modalDismiss=92;
    int modalPressed{}, managementPressed{};
    bool isManagementAction(int id) const {
        if(id>=editCancel && id<=editField)return true;
        const auto it=deviceActions.find(id);
        return it!=deviceActions.end() && it->second.kind>=5;
    }

    void initialize() {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf())) ||
            FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(fonts.GetAddressOf()))))
            throw std::runtime_error("Direct2D is unavailable.");
    }
    float overviewChartHeight() const { return std::max(230.f,(h-592.f)/2); }
    float gpuPanelHeight() const { return state.gpuBandwidthEnabled ? 222.f : 112.f; }
    int homeColumns() const { return w-side-56 >= 760 ? 2 : 1; }
    float viewportTop() const { return page==0 ? homeViewport : 170.f; }
    float pageScroll() const { return page==0 ? homeScroll : overviewScroll; }
    float overviewBottom() const {
        if(page==0) {
            const auto rows=(fleet.devices.size()+homeColumns()-1)/homeColumns();
            return homeViewport+4+static_cast<float>(std::max<std::size_t>(1,rows))*266-18;
        }
        return 550.f+2*overviewChartHeight()+gpuPanelHeight()+18;
    }
    float overviewScrollMax() const { return std::max(0.f,overviewBottom()-(h-42)); }
    void syncState() {
        fleet=monitor.state(page!=0);
        auto next=std::move(fleet.detail);
        if(next.selected.empty() && !lastDevice.empty()) page=0;
        if(next.selected!=lastDevice || next.session!=lastSession) {
            scroll=0;
            if(next.selected!=lastDevice){overviewScroll=0;hover=0;if(!confirmation)focus=0;pointer={-1,-1};}
            lastDevice=next.selected;lastSession=next.session;
        }
        state=std::move(next);
    }
    int deviceAction(const std::string& serial,int kind,int placement=0) {
        // Stable focus IDs across hotplug; distinct controls sharing an action stay distinct.
        const auto key=std::make_pair(serial,kind*10+placement);
        if(const auto found=deviceActionIds.find(key);found!=deviceActionIds.end())return found->second;
        const int id=nextDeviceAction++;
        deviceActionIds.emplace(key,id);
        deviceActions.emplace(id,DeviceAction{serial,kind});
        return id;
    }
    void invalidate() { InvalidateRect(window, nullptr, FALSE); }
    void scrollOverviewTo(float offset) {
        auto& position=page==0?homeScroll:overviewScroll;
        position=std::clamp(offset,0.f,overviewScrollMax());
        hover=0;focus=0;invalidate();
    }
    void dragOverviewScroll(float mouseY) {
        const float travel=(overviewTrack.bottom-overviewTrack.top)-(overviewThumb.bottom-overviewThumb.top);
        if(travel>0)scrollOverviewTo((mouseY-overviewTrack.top-scrollDragOffset)/travel*overviewScrollMax());
    }
    void color(D2D1_COLOR_F c) { brush->SetColor(c); }
    void fill(D2D1_RECT_F r, D2D1_COLOR_F c) { color(c); rt->FillRectangle(r, brush.Get()); }
    void round(D2D1_RECT_F r, float radius, D2D1_COLOR_F c, bool border = false) {
        color(c); auto shape = RoundedRect(r, radius, radius);
        if (border) rt->DrawRoundedRectangle(shape, brush.Get(), 1); else rt->FillRoundedRectangle(shape, brush.Get());
    }
    void dot(float x, float y, float radius, D2D1_COLOR_F c) { color(c); rt->FillEllipse(Ellipse(Point2F(x, y), radius, radius), brush.Get()); }
    void line(float x1, float y1, float x2, float y2, D2D1_COLOR_F c, float width = 1) {
        color(c); rt->DrawLine(Point2F(x1, y1), Point2F(x2, y2), brush.Get(), width);
    }
    void text(std::wstring_view s, D2D1_RECT_F r, float size = 13, D2D1_COLOR_F c = ink, bool bold = false,
              DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
        const int key = static_cast<int>(size * 10) * 2 + bold;
        auto& format = formats[key];
        if (!format) {
            fonts->CreateTextFormat(L"Segoe UI", nullptr, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &format);
            if (!format) return;
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            ComPtr<IDWriteInlineObject> ellipsis;
            fonts->CreateEllipsisTrimmingSign(format.Get(), &ellipsis);
            format->SetTrimming(&trimming, ellipsis.Get());
        }
        format->SetTextAlignment(align);
        color(c);
        rt->DrawText(s.data(), static_cast<UINT32>(s.size()), format.Get(), r, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void icon(int type, float x, float y, D2D1_COLOR_F c, float s = 18) {
        const float t = s / 18;
        auto ln = [&](float a, float b, float d, float e) { line(x+a*t, y+b*t, x+d*t, y+e*t, c, 1.5f); };
        if (type == 0) { // waveform
            ln(0,10,4,10); ln(4,10,7,3); ln(7,3,11,16); ln(11,16,14,7); ln(14,7,16,10); ln(16,10,18,10);
        } else if (type == 1) { // phone
            round(rect(x+4*t,y,10*t,18*t),2*t,c,true); ln(8,15,10,15);
        } else if (type == 2) { // list
            for (int i=0;i<3;++i) { dot(x+2*t,y+(4+5*i)*t,t,c); ln(6,4+5.f*i,17,4+5.f*i); }
        } else if (type == 3) { // export
            ln(9,0,9,12); ln(5,8,9,12); ln(9,12,13,8); ln(2,11,2,17); ln(2,17,16,17); ln(16,17,16,11);
        } else if (type == 4) { // pause
            round(rect(x+4*t,y+3*t,3*t,12*t),1,c); round(rect(x+11*t,y+3*t,3*t,12*t),1,c);
        } else if (type == 5) { // play
            ln(5,3,14,9); ln(14,9,5,15); ln(5,15,5,3);
        } else if (type == 6) { // refresh
            color(c); rt->DrawEllipse(Ellipse(Point2F(x+9*t,y+9*t),6*t,6*t),brush.Get(),1.4f); ln(14,1,15,6); ln(15,6,10,5);
        } else if (type == 7) { // chip
            round(rect(x+4*t,y+4*t,10*t,10*t),2,c,true);
            for (float a : {6.f, 11.f}) { ln(a,0,a,4); ln(a,14,a,18); ln(0,a,4,a); ln(14,a,18,a); }
        } else if (type == 8) { // memory
            round(rect(x,y+4*t,18*t,10*t),2,c,true); for(float a:{4.f,8.f,12.f}) ln(a,7,a,11);
        } else if (type == 9) { // battery
            round(rect(x,y+4*t,16*t,10*t),2,c,true); ln(18,7,18,11); fill(rect(x+3*t,y+7*t,8*t,4*t),c);
        }
    }
    void card(D2D1_RECT_F r) {
        round(rect(r.left,r.top+2,r.right-r.left,r.bottom-r.top),16,ColorF(0xE9EBF2,0.45f));
        round(r,16,white); round(r,16,ColorF(0xECEEF3),true);
    }
    void hit(int id, D2D1_RECT_F r, const wchar_t* tip = L"") {
        if(drawingOverview){r.top=std::max(r.top,viewportTop());r.bottom=std::min(r.bottom,h-42);}
        if(r.bottom>r.top)hits.push_back({id,r,tip});
    }
    void button(int id, D2D1_RECT_F r, std::wstring_view label, int symbol = -1, bool primary = false, bool enabled = true) {
        round(r,9,!enabled ? bg : primary ? (hover==id ? ColorF(0x6B59C5) : purple) : (hover==id ? ColorF(0xECEEF5) : white));
        if (!primary||!enabled) round(r,9,lineColor,true);
        const float x = r.left + 13;
        if (symbol>=0) icon(symbol,x,r.top+(r.bottom-r.top-16)/2,!enabled?muted:primary?white:secondary,16);
        const auto labelBounds=symbol>=0?RectF(x+24,r.top,r.right-10,r.bottom):RectF(r.left+10,r.top,r.right-10,r.bottom);
        text(label,labelBounds,12.5f,!enabled?muted:primary?white:ink,true,
            symbol>=0?DWRITE_TEXT_ALIGNMENT_LEADING:DWRITE_TEXT_ALIGNMENT_CENTER);
        if(enabled)hit(id,r);
    }
    void compactButton(int id,D2D1_RECT_F r,std::wstring_view label,bool active=false,bool enabled=true) {
        round(r,7,!enabled?bg:hover==id?ColorF(0xECEEF5):active?ColorF(0xF0ECFA):white);
        round(r,7,lineColor,true);
        text(label,r,11.5f,!enabled?muted:active?purple:secondary,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        if(enabled)hit(id,r);
    }
    void gpuButton(int id,D2D1_RECT_F r,std::wstring_view label) {
        compactButton(id,r,label,state.gpuBandwidthEnabled);
    }
    static const prefneko::Sample* latestFor(const prefneko::State& snapshot) {
        if (snapshot.history.empty() || !snapshot.online) return nullptr;
        const auto& s = snapshot.history.back();
        if (s.serial != snapshot.selected || s.package != snapshot.package) return nullptr;
        if (!snapshot.paused && prefneko::Clock::now()-s.monotonic>std::chrono::seconds(8)) return nullptr;
        return &s;
    }
    const prefneko::Sample* latest() const { return latestFor(state); }
    using Value = std::function<std::optional<double>(const prefneko::Sample&)>;
    void chartGrid(D2D1_RECT_F r,double maxValue,float labelWidth=26) {
        for(int i=0;i<=3;++i){
            const float y=r.top+(r.bottom-r.top)*i/3;
            line(r.left,y,r.right,y,ColorF(0xF0F1F6));
            text(fmt(maxValue*(3-i)/3,0),rect(r.left-labelWidth-9,y-8,labelWidth,16),10,muted,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
    }
    void plot(D2D1_RECT_F r, Value value, double maxValue, D2D1_COLOR_F c, bool area = true, bool grid = false) {
        const auto now = state.paused && !state.history.empty() ? state.history.back().monotonic : prefneko::Clock::now();
        if(grid)chartGrid(r,maxValue);
        std::vector<D2D1_POINT_2F> segment;
        const auto draw = [&] {
            if (segment.empty()) return;
            if (segment.size()>1) {
                ComPtr<ID2D1PathGeometry> geom; ComPtr<ID2D1GeometrySink> sink;
                factory->CreatePathGeometry(&geom); geom->Open(&sink);
                sink->BeginFigure(segment.front(),D2D1_FIGURE_BEGIN_HOLLOW);
                for(std::size_t i=1;i<segment.size();++i) sink->AddLine(segment[i]);
                sink->EndFigure(D2D1_FIGURE_END_OPEN); sink->Close();
                if (area) {
                    ComPtr<ID2D1PathGeometry> shade; ComPtr<ID2D1GeometrySink> fillSink;
                    factory->CreatePathGeometry(&shade); shade->Open(&fillSink);
                    fillSink->BeginFigure(Point2F(segment.front().x,r.bottom),D2D1_FIGURE_BEGIN_FILLED);
                    for(auto p:segment) fillSink->AddLine(p);
                    fillSink->AddLine(Point2F(segment.back().x,r.bottom));
                    fillSink->EndFigure(D2D1_FIGURE_END_CLOSED); fillSink->Close();
                    auto tint=c; tint.a=0.065f; color(tint); rt->FillGeometry(shade.Get(),brush.Get());
                }
                color(c); rt->DrawGeometry(geom.Get(),brush.Get(),1.8f);
            }
            dot(segment.back().x,segment.back().y,2.5f,c);
            segment.clear();
        };
        auto before=prefneko::Clock::time_point{};
        std::string beforePackage;
        bool any=false;
        for (const auto& s : state.history) {
            const double age=std::chrono::duration<double>(now-s.monotonic).count();
            if (age>range || age<0 || s.package!=state.package || s.serial!=state.selected) continue;
            const auto v=value(s);
            if (!v || (before!=prefneko::Clock::time_point{} && (s.monotonic-before>std::chrono::seconds(4) || s.package!=beforePackage))) draw();
            before=s.monotonic; beforePackage=s.package;
            if (!v) continue;
            any=true;
            segment.push_back(Point2F(r.right-static_cast<float>(age/range)*(r.right-r.left),
                                     r.bottom-static_cast<float>(std::clamp(*v/maxValue,0.0,1.0))*(r.bottom-r.top)));
        }
        draw();
        if (!any && grid) text(L"等待采样",r,13,muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    void metric(float x,float y,float width,std::wstring_view label,std::optional<double> value,
                std::wstring_view unit,std::wstring_view sub,D2D1_COLOR_F c,int symbol,Value series,std::optional<double> average={},int digits=1) {
        card(rect(x,y,width,126));
        icon(symbol,x+20,y+18,c,16); text(label,rect(x+44,y+14,width-62,24),12,secondary);
        text(fmt(value,digits),rect(x+20,y+36,width-72,42),34,ink);
        text(unit,rect(x+width-53,y+48,40,24),12,muted);
        text(L"平均  "+fmt(average,digits)+L" "+std::wstring(unit),rect(x+20,y+80,width-38,20),11.5f,secondary);
        text(sub,rect(x+20,y+103,width-38,17),10,muted);
        // Slim trailing trace emphasizes trend without adding another caption.
        if (series) plot(rect(x+width-76,y+22,55,16),series,100,c,false);
    }
    void captionButtons() {
        // Windows order: minimize, maximize/restore, close.
        const int ids[]={2,3,1};
        for(int i=0;i<3;++i) {
            const int id=ids[i];
            const float x=w-138.f+46.f*i;
            const auto r=rect(x,0,46,30);
            if(hover==id) fill(r,id==1?ColorF(0xE81123):ColorF(0xE7E9EF));
            const auto c=hover==1&&id==1?white:secondary;
            const float cx=x+23,cy=15;
            if(id==2) line(cx-5,cy,cx+5,cy,c);
            else if(id==1) {
                line(cx-4.5f,cy-4.5f,cx+4.5f,cy+4.5f,c);
                line(cx-4.5f,cy+4.5f,cx+4.5f,cy-4.5f,c);
            } else if(IsZoomed(window)) {
                line(cx-2,cy-5,cx+5,cy-5,c);
                line(cx+5,cy-5,cx+5,cy+2,c);
                line(cx+5,cy+2,cx+3,cy+2,c);
                color(c);rt->DrawRectangle(rect(cx-5,cy-3,8,8),brush.Get(),1);
            } else {
                color(c);rt->DrawRectangle(rect(cx-5,cy-5,10,10),brush.Get(),1);
            }
            hit(id,r);
        }
    }
    void sidebar(ID2D1Bitmap* brand) {
        fill(rect(0,0,side,h),ColorF(0xF0F1F6)); line(side,0,side,h,ColorF(0xE8E9EF));
        // Keep the brand close to the top edge and align navigation with the main header card.
        constexpr float brandTop=32.f, navigationTop=94.f;
        constexpr float deviceHeaderTop=navigationTop+3*44+24, deviceListTop=deviceHeaderTop+38;
        if (brand) {
            // Place the pre-scaled bitmap on whole device pixels, including at 125% / 175%.
            const float scale=dpi/96.f, size=brand->GetPixelSize().width/scale;
            rt->DrawBitmap(brand,rect(std::round(22*scale)/scale,std::round(brandTop*scale)/scale,size,size));
        }
        text(L"PrefNeko",rect(67,brandTop-1,135,25),19,ink,true);
        text(L"ANDROID MONITOR",rect(67,brandTop+24,134,13),8.5f,muted,true);
        const wchar_t* pages[]={L"设备总览",L"实时监控",L"采样记录"};
        for(int i=0;i<3;++i) {
            const float y=navigationTop+i*44;
            if(page==i) round(rect(14,y,side-28,38),9,ColorF(0xE3DFF3));
            else if(hover==10+i) round(rect(14,y,side-28,38),9,ColorF(0xE9EBF2));
            icon(i==0?8:i==1?0:2,28,y+10,page==i?purple:secondary,18);
            text(pages[i],rect(58,y,130,38),13,page==i?purple:secondary,page==i);
            hit(10+i,rect(14,y,side-28,38));
        }
        text(L"设备",rect(26,deviceHeaderTop,110,25),11,muted,true);
        compactButton(22,rect(100,deviceHeaderTop-2,64,25),L"管理设备");
        icon(6,178,deviceHeaderTop+4,hover==20?purple:muted,14); hit(20,rect(169,deviceHeaderTop-4,32,30),L"刷新所有设备");
        float y=deviceListTop;
        const auto visible=static_cast<std::size_t>(std::clamp(static_cast<int>((h-deviceListTop-142)/76),1,6));
        for(std::size_t i=0;i<fleet.devices.size()&&i<visible;++i,y+=76) {
            const auto& item=fleet.devices[i];const auto& d=item.device;
            const bool active=d.serial==state.selected&&page!=0;
            const int id=deviceAction(d.serial,0);
            const auto r=rect(14,y,side-28,65);
            if(active) { round(r,11,white); round(r,11,ColorF(0xE7E5F1),true); }
            else if(hover==id) round(r,11,ColorF(0xE8EBF2));
            icon(1,28,y+16,active?purple:secondary,20);
            text(wide(item.displayName()),rect(60,y+9,112,23),12,ink,true);
            text(std::wstring(d.state=="device"?L"在线 · ":d.state=="unauthorized"?L"未授权 · ":L"离线 · ")+wide(d.serial),rect(60,y+32,130,19),9.5f,muted);
            dot(183,y+20,3,!item.state.online||!item.state.samplingStarted?muted:item.state.paused?amber:teal);
            hit(id,r,wide(d.serial+" · "+d.state).c_str());
        }
        if(fleet.devices.empty()) text(L"暂无设备",rect(28,deviceListTop+4,160,30),12,muted);
        if(fleet.devices.size()>visible) { text(L"全部设备  ›",rect(28,y,150,30),12,purple); hit(21,rect(22,y,170,30)); }
        line(22,h-78,side-22,h-78,lineColor);
        dot(30,h-48,3.5f,fleet.connected?teal:amber);
        text(fleet.connected?std::to_wstring(fleet.connected)+L" 台在线 · "+std::to_wstring(fleet.sampling)+L" 台采样":L"等待连接",
             rect(42,h-61,150,25),11,secondary);
        text(L"本地采样 · C++",rect(27,h-35,155,20),10,muted);
    }
    // The only native child is the single-line edit: Windows handles selection, paste and IME.
    D2D1_RECT_F aliasBounds() const {
        const float x=side+28, right=w-28;
        return RectF(x+(right-x)*0.37f,179,right-180,205);
    }
    void layoutAlias(bool updateFont=false) {
        if(!aliasInput || IsIconic(window))return;
        const auto r=aliasBounds();
        auto px=[this](float v){return static_cast<int>(std::lround(v*dpi/96));};
        SetWindowPos(aliasInput,nullptr,px(r.left),px(r.top),px(r.right-r.left),px(r.bottom-r.top),
                     SWP_NOZORDER|SWP_NOACTIVATE);
        if(updateFont){
            HFONT font=CreateFontW(-px(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
            SendMessageW(aliasInput,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
            if(aliasFont)DeleteObject(aliasFont);
            aliasFont=font;
        }
    }
    void endEdit() {
        if(editMode==EditMode::none)return;
        if(aliasInput){
            if(GetFocus()==aliasInput)SetFocus(window);
            DestroyWindow(aliasInput);aliasInput=nullptr;
        }
        if(aliasFont){DeleteObject(aliasFont);aliasFont=nullptr;}
        editMode=EditMode::none;editSerial.clear();hits.clear();focus=hover=0;
        invalidate();
    }
    void beginEdit(const prefneko::DeviceOverview& item,EditMode mode) {
        endEdit();editSerial=item.device.serial;editMode=mode;
        hits.clear();focus=editCancel;
        if(mode==EditMode::forget)return; // Two separate clicks; Cancel is the initial keyboard target.
        aliasInput=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",wide(item.alias).c_str(),
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEVICE_NAME)),GetModuleHandleW(nullptr),nullptr);
        if(!aliasInput){endEdit();toast(L"无法创建别名输入框");return;}
        layoutAlias(true);
        SendMessageW(aliasInput,EM_SETLIMITTEXT,80,0);
        focus=editField;SetFocus(aliasInput);SendMessageW(aliasInput,EM_SETSEL,0,-1);
    }
    void commitEdit() {
        bool ok=false;
        if(editMode==EditMode::rename && aliasInput){
            wchar_t buf[81]{};GetWindowTextW(aliasInput,buf,81);
            std::wstring name=buf;
            auto first=name.find_first_not_of(L" \t\u3000"), last=name.find_last_not_of(L" \t\u3000");
            ok=monitor.renameDevice(editSerial,first==name.npos ? "" : narrow(name.substr(first,last-first+1)));
        }else if(editMode==EditMode::forget)ok=monitor.forget(editSerial);
        else return;
        if(ok)endEdit(); // On write failure keep the draft; the footer shows the settings error.
    }
    void managementBar(float x,float content) {
        const float right=x+content;
        if(editMode==EditMode::none){
            text(L"设备列表",rect(x+2,170,88,42),15,ink,true);
            text(L"在卡片上重命名或删除本地设备",rect(x+90,171,content-110,40),11,muted);
            return;
        }
        round(rect(x,165,content,52),9,white);round(rect(x,165,content,52),9,lineColor,true);
        const bool rename=editMode==EditMode::rename;
        const float labelWidth=(rename?aliasBounds().left:right-180)-x-24;
        text((rename?L"重命名 · ":L"删除本地设备？ · ")+wide(editSerial),rect(x+12,167,labelWidth,24),13,ink,true);
        text(rename?L"本地别名，留空恢复默认名称":L"将停止此设备的采样并丢失其记录；不影响手机或已导出的 CSV。",
             rect(x+12,191,labelWidth,21),11,rename?secondary:amber);
        if(rename)hit(editField,aliasBounds());
        compactButton(editCancel,rect(right-164,176,64,31),L"取消");
        compactButton(editCommit,rect(right-92,176,80,31),rename?L"保存":L"确认删除",true);
    }
    void home(float x,float content) {
        const float top=homeViewport+4-homeScroll;
        if(fleet.devices.empty()) {
            card(rect(x,top,content,248));
            icon(1,x+content/2-10,top+40,purple,24);
            text(L"连接设备后，点击按钮开始采样",rect(x,top+84,content,30),14,ink,true,DWRITE_TEXT_ALIGNMENT_CENTER);
            text(L"请连接 ADB 设备并允许 USB 调试；GPU 带宽检测默认关闭。",
                 rect(x,top+122,content,26),11.5f,muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
            return;
        }
        const int columns=homeColumns();
        const float cw=(content-18*(columns-1))/columns;
        for(std::size_t i=0;i<fleet.devices.size();++i) {
            const auto& item=fleet.devices[i];const auto& s=item.state;
            const float cx=x+static_cast<float>(i%columns)*(cw+18);
            const float cy=top+static_cast<float>(i/columns)*266;
            if(cy+248<homeViewport||cy>h-42)continue;
            card(rect(cx,cy,cw,248));
            icon(1,cx+19,cy+18,purple,18);
            text(wide(item.displayName()),rect(cx+46,cy+12,cw-158,28),13.5f,ink,true);
            text(wide(item.device.serial),rect(cx+20,cy+41,cw-152,20),10,muted);
            compactButton(deviceAction(item.device.serial,5),rect(cx+cw-123,cy+39,53,24),L"重命名");
            compactButton(deviceAction(item.device.serial,6),rect(cx+cw-64,cy+39,44,24),L"删除");
            const bool online=item.device.state=="device";
            const auto status=!online?(item.device.state=="unauthorized"?L"未授权":L"已离线"):
                !s.samplingStarted?L"未开始":s.paused?L"已暂停":s.online?L"采样中":L"连接中";
            const auto statusColor=!online||!s.samplingStarted?muted:s.paused?amber:s.online?teal:secondary;
            dot(cx+cw-110,cy+26,3,statusColor);
            text(status,rect(cx+cw-100,cy+13,90,26),10.5f,statusColor);
            text(!s.samplingStarted?L"尚未开始采样":s.package.empty()?L"等待前台应用":wide(s.package),rect(cx+20,cy+66,cw-40,24),11.5f,secondary);
            line(cx+20,cy+99,cx+cw-20,cy+99,lineColor);
            const auto* sample=latestFor(s);
            const prefneko::Health empty;
            const auto& health=sample?sample->health:empty;
            const auto fps=sample?sample->fps:std::nullopt;
            const std::optional<double> pss=health.memory.pss?std::optional(*health.memory.pss/1024.0):std::nullopt;
            const wchar_t* labels[]={L"FPS",L"应用 CPU",L"内存 PSS"};
            const std::wstring values[]={fmt(fps,1),fmt(health.cpu.app,1)+(health.cpu.app?L" %":L""),fmt(pss,1)+(pss?L" MiB":L"")};
            const float metric=(cw-40)/3;
            for(int n=0;n<3;++n) {
                text(labels[n],rect(cx+20+n*metric,cy+108,metric,20),10.5f,muted);
                text(values[n],rect(cx+20+n*metric,cy+128,metric,25),14,ink,true);
            }
            auto gpu=s.gpuBandwidth;
            if(!gpu&&s.paused&&sample)gpu=sample->gpuBandwidth;
            std::wstring gpuText=L"GPU 带宽 · 已关闭";
            if(s.gpuBandwidthEnabled)gpuText=gpu?
                L"GPU 读取 "+fmt(gpu->readGBs,2)+L" · 写入 "+fmt(gpu->writeGBs,2)+L" GB/s":
                L"GPU 带宽 · "+wide(s.gpuBandwidthStatus);
            text(gpuText,rect(cx+20,cy+159,cw-40,21),10.5f,secondary);
            const auto detail=!s.error.empty()?wide(s.error):!s.samplingStarted?L"点击“开始采样”后采集，其他设备不受影响":!s.online?L"等待设备就绪":s.paused?L"采样已暂停，历史数据保留":L"独立采样 · 自动跟踪前台应用";
            text(detail,rect(cx+20,cy+181,cw-40,20),10,muted);
            line(cx+20,cy+207,cx+cw-20,cy+207,lineColor);
            // Keep five actions and the full record count on one line, including at minimum width.
            const bool tight=cw<450;
            const float smallWidth=tight?44.f:48.f,gpuWidth=tight?64.f:76.f,startWidth=tight?72.f:76.f,gap=tight?6.f:8.f;
            float actionX=cx+cw-20-(3*smallWidth+gpuWidth+startWidth+4*gap);
            text(std::to_wstring(s.sampleCount)+L" 条记录",rect(cx+20,cy+213,actionX-cx-28,26),10,muted);
            compactButton(deviceAction(item.device.serial,4),rect(actionX,cy+213,smallWidth,27),L"导出",false,s.sampleCount>0);
            actionX+=smallWidth+gap;
            compactButton(deviceAction(item.device.serial,3),rect(actionX,cy+213,smallWidth,27),L"清空",false,s.sampleCount>0);
            actionX+=smallWidth+gap;
            compactButton(deviceAction(item.device.serial,2),rect(actionX,cy+213,gpuWidth,27),s.gpuBandwidthEnabled?L"GPU：开":L"GPU：关",s.gpuBandwidthEnabled);
            actionX+=gpuWidth+gap;
            compactButton(deviceAction(item.device.serial,1),rect(actionX,cy+213,startWidth,27),!s.samplingStarted?L"开始采样":s.paused?L"继续":L"暂停");
            actionX+=startWidth+gap;
            compactButton(deviceAction(item.device.serial,0,1),rect(actionX,cy+213,smallWidth,27),L"详情");
            hit(deviceAction(item.device.serial,0,2),rect(cx,cy,cw,208));
        }
    }
    const prefneko::DeviceOverview* selectedDeviceInfo() const {
        for(const auto& item:fleet.devices)if(item.device.serial==state.selected)return &item;
        return nullptr;
    }
    static std::wstring infoValue(const std::string& value) { return value.empty()?L"—":wide(value); }
    static std::wstring screenValue(const std::optional<perf::ScreenSize>& size) {
        return size?std::to_wstring(size->width)+L" × "+std::to_wstring(size->height):L"—";
    }
    static std::wstring memoryCapacity(const perf::DeviceInfo& info) {
        return info.memoryKiB?fmt(*info.memoryKiB/1048576.0,1)+L" GiB":L"—";
    }
    void deviceInfoLine(D2D1_RECT_F bounds) {
        deviceInfoBounds=bounds;
        const auto* item=selectedDeviceInfo();
        std::wstring summary=L"设备信息 · 连接后显示";
        if(item) {
            const auto& cache=item->info;const auto& info=cache.data;
            if(info.available()) {
                auto chip=info.soc.empty()?info.platform:info.soc;
                // Keep narrow layouts legible using the device's reported platform ID.
                if(bounds.right-bounds.left<480&&chip.size()>12&&!info.platform.empty())chip=info.platform;
                summary=L"Android "+infoValue(info.android)+L"  ·  "+infoValue(chip)+L"  ·  "+
                    infoValue(info.gpu)+L"  ·  RAM "+memoryCapacity(info)+L"  ·  "+screenValue(info.physicalSize);
                if(item->device.state!="device")summary=L"缓存 · "+summary;
            } else if(item->device.state=="unauthorized")summary=L"设备信息 · 授权后显示";
            else if(cache.loading)summary=L"正在读取设备信息…";
            else if(!cache.error.empty())summary=L"设备信息暂不可用 · F5 重试";
        }
        text(summary,bounds,10.5f,secondary);
        hit(80,bounds);
    }
    void deviceInfoTooltip() {
        if(page==0||(hover!=80&&focus!=80))return;
        const auto* item=selectedDeviceInfo();
        if(!item)return;
        const auto& cache=item->info;const auto& info=cache.data;
        auto chip=infoValue(info.soc.empty()?info.platform:info.soc);
        if(!info.socVendor.empty())chip=wide(info.socVendor)+L" "+chip;
        if(info.cpuCores)chip+=L" · "+std::to_wstring(*info.cpuCores)+L" 核";
        auto system=L"Android "+infoValue(info.android);
        if(info.sdk)system+=L" / API "+std::to_wstring(*info.sdk);
        std::vector<std::pair<std::wstring,std::wstring>> rows={
            {L"品牌 / 型号",infoValue(info.manufacturer)+L" · "+(info.model.empty()?wide(item->device.model):wide(info.model))},
            {L"系统",system},{L"芯片 / CPU",chip},
            {L"GPU / 渲染器",info.gpu.empty()&&cache.loading?L"读取中…":infoValue(info.gpu)},
            {L"总内存",memoryCapacity(info)+L"  (MemTotal)"},
            {L"物理分辨率",screenValue(info.physicalSize)}
        };
        if(info.overrideSize)rows.push_back({L"当前分辨率",screenValue(info.overrideSize)});
        if(!info.abi.empty())rows.push_back({L"架构",wide(info.abi)});
        const float tw=396,th=58+20.f*static_cast<float>(rows.size());
        const float tx=std::clamp(deviceInfoBounds.left,side+28,w-tw-28);
        const float ty=std::min(deviceInfoBounds.bottom+8,h-th-36);
        round(rect(tx,ty,tw,th),8,ink);
        const auto title=item->device.state!="device"?L"设备基础信息 · 离线缓存":cache.loading?L"设备基础信息 · 更新中":L"设备基础信息";
        text(title,rect(tx+14,ty+7,tw-28,22),11,white,true);
        for(std::size_t i=0;i<rows.size();++i) {
            const float ry=ty+33+static_cast<float>(i)*20;
            text(rows[i].first,rect(tx+14,ry,84,20),10,ColorF(0xB5BED1));
            text(rows[i].second,rect(tx+102,ry,tw-116,20),10.5f,white);
        }
        const auto note=!cache.error.empty()?wide(cache.error):L"连接时读取 · F5 刷新 · 总内存为系统可见容量";
        text(note,rect(tx+14,ty+th-23,tw-28,18),9,ColorF(0xB5BED1));
    }
    void overview(float x,float content) {
        const auto* sample=latest();
        const prefneko::Health empty;
        const auto& health=sample?sample->health:empty;
        const std::optional<double> fps=sample?sample->fps:std::nullopt;
        const std::optional<double> hz=sample?sample->hz:std::nullopt;
        const std::optional<double> pss=health.memory.pss?std::optional(*health.memory.pss/1024.0):std::nullopt;
        const std::optional<double> rss=health.memory.rss?std::optional(*health.memory.rss/1024.0):std::nullopt;
        const auto fpsSeries=[](const prefneko::Sample& s) { return s.fps; };
        const auto cpuSeries=[](const prefneko::Sample& s) { return s.health.cpu.app; };
        const std::optional<double> virtualMemory=health.memory.virtualSize?std::optional(*health.memory.virtualSize/1024.0):std::nullopt;
        const std::optional<double> swapMemory=health.memory.swap?std::optional(*health.memory.swap/1024.0):std::nullopt;
        const Value memorySeries[]={
            [](const prefneko::Sample& s)->std::optional<double>{if(s.health.memory.pss)return *s.health.memory.pss/1024.0;return {};},
            [](const prefneko::Sample& s)->std::optional<double>{if(s.health.memory.virtualSize)return *s.health.memory.virtualSize/1024.0;return {};},
            [](const prefneko::Sample& s)->std::optional<double>{if(s.health.memory.swap)return *s.health.memory.swap/1024.0;return {};}
        };
        const float gap=16, cw=(content-3*gap)/4;
        const float y=174-overviewScroll;
        metric(x,y,cw,L"帧率",fps,L"FPS",L"刷新率  "+fmt(hz,0)+L" Hz",purple,0,fpsSeries,state.averages.fps.value());
        metric(x+cw+gap,y,cw,L"应用 CPU",health.cpu.app,L"%",L"整机  "+fmt(health.cpu.device)+L"%",blue,7,{},state.averages.cpu.value());
        metric(x+2*(cw+gap),y,cw,L"内存 PSS",pss,L"MiB",L"RSS  "+fmt(rss)+L" MiB",teal,8,{},state.averages.pss.value());
        const float jx=x+3*(cw+gap);
        card(rect(jx,y,cw,126));
        icon(0,jx+20,y+18,amber,16);text(L"卡顿",rect(jx+44,y+14,54,24),12,secondary);
        text(L"次 / 10min",rect(jx+cw-96,y+14,76,24),10,muted,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        const auto counts=sample?sample->jank10min:std::nullopt;
        text(L"Jank",rect(jx+20,y+43,cw/2-27,20),11,secondary);
        text(L"BigJank",rect(jx+cw/2+12,y+43,cw/2-28,20),11,secondary);
        text(counts?std::to_wstring(counts->jank):L"—",rect(jx+20,y+65,cw/2-27,42),cw<210?28.f:32.f,amber);
        text(counts?std::to_wstring(counts->bigJank):L"—",rect(jx+cw/2+12,y+65,cw/2-28,42),cw<210?28.f:32.f,ColorF(0xBC7079));
        line(jx+cw/2-2,y+48,jx+cw/2-2,y+105,lineColor);

        const float chartY=318-overviewScroll;
        const float bottomH=196;
        const float chartH=overviewChartHeight();
        card(rect(x,chartY,content,chartH));
        text(L"帧率",rect(x+22,chartY+13,100,26),14,ink,true);
        dot(x+80,chartY+27,3,purple); text(L"FPS",rect(x+91,chartY+15,60,24),10.5f,muted);
        const float controls=x+content-154;
        round(rect(controls,chartY+13,132,28),7,ColorF(0xF2F3F7));
        for(int i=0;i<2;++i) {
            const auto r=rect(controls+3+i*64,chartY+16,62,22);
            if((i==0&&range==60)||(i==1&&range==300)) round(r,5,white);
            text(i==0?L"60 秒":L"5 分钟",r,10.5f,(i==0&&range==60)||(i==1&&range==300)?ink:muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
            hit(40+i,r);
        }
        double chartMax=60;
        if(hz)chartMax=std::max(chartMax,*hz);
        for(const auto& s:state.history)if(s.fps)chartMax=std::max(chartMax,*s.fps);
        chartMax=std::ceil(chartMax/30)*30;
        const auto graph=rect(x+53,chartY+61,content-78,chartH-128);
        mainGraph=graph;
        plot(graph,fpsSeries,chartMax,purple,true,true);
        const float mouseX=pointer.x*96.f/dpi, mouseY=confirmation?-1: pointer.y*96.f/dpi;
        if(mouseY>=170&&mouseY<h-42&&contains(graph,mouseX,mouseY)&&!state.history.empty()) {
            const auto end=state.paused?state.history.back().monotonic:prefneko::Clock::now();
            const double wanted=(graph.right-mouseX)/(graph.right-graph.left)*range;
            const prefneko::Sample* nearest=nullptr;
            double distance=3;
            for(const auto& s:state.history) {
                const double age=std::chrono::duration<double>(end-s.monotonic).count();
                if(s.package==state.package&&s.serial==state.selected&&s.fps&&age>=0&&age<=range&&std::abs(age-wanted)<distance) {nearest=&s;distance=std::abs(age-wanted);}
            }
            if(nearest) {
                const float age=std::chrono::duration<float>(end-nearest->monotonic).count();
                const float sx=graph.right-age/range*(graph.right-graph.left);
                const float sy=graph.bottom-static_cast<float>(std::clamp(*nearest->fps/chartMax,0.0,1.0))*(graph.bottom-graph.top);
                line(sx,graph.top,sx,graph.bottom,ColorF(0xD8D1EE));dot(sx,sy,4,purple);dot(sx,sy,2,white);
                const float tooltipX=std::clamp(sx-79,graph.left,graph.right-158);
                round(rect(tooltipX,graph.top+7,158,27),7,ink);
                text(timeOf(nearest->time)+L"   "+fmt(nearest->fps)+L" FPS",rect(tooltipX+8,graph.top+7,142,27),10.5f,white,false,DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }
        text(range==60?L"−60s":L"−5min",rect(graph.left,graph.bottom+6,60,18),9.5f,muted);
        text(range==60?L"−30s":L"−2.5min",rect((graph.left+graph.right)/2-30,graph.bottom+6,60,18),9.5f,muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        text(L"现在",rect(graph.right-40,graph.bottom+6,40,18),9.5f,muted,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        line(x+22,chartY+chartH-36,x+content-22,chartY+chartH-36,lineColor);
        double sum=0,seconds=0; int n=0; double low=1e9;
        std::optional<double> worst;
        const auto now=state.paused&&!state.history.empty()?state.history.back().monotonic:prefneko::Clock::now();
        for(const auto& s:state.history)if(s.package==state.package&&s.serial==state.selected&&s.fps&&now-s.monotonic<=std::chrono::seconds(range)){
            sum+=*s.fps*s.interval;seconds+=s.interval;++n;low=std::min(low,*s.fps);
            if(s.frames.gaps)worst=std::max(worst.value_or(0),s.frames.worst/1e6);
        }
        const std::wstring stats[]={L"平均  "+fmt(seconds>0?std::optional(sum/seconds):std::nullopt)+L" FPS",L"最低  "+fmt(n?std::optional(low):std::nullopt)+L" FPS",
            L"最长帧  "+fmt(worst)+L" ms",L"刷新率  "+fmt(hz,0)+L" Hz"};
        for(int i=0;i<4;++i)text(stats[i],rect(x+22+i*(content-44)/4,chartY+chartH-33,(content-44)/4,29),10.5f,secondary);

        const float memoryY=chartY+chartH+18;
        card(rect(x,memoryY,content,chartH));
        text(L"内存",rect(x+22,memoryY+13,100,26),14,ink,true);
        text(L"MiB",rect(x+80,memoryY+15,60,24),10.5f,muted);
        const auto peak=state.memoryPeak.pss?std::optional(*state.memoryPeak.pss/1024.0):std::nullopt;
        round(rect(x+125,memoryY+13,260,28),7,ColorF(0xEDF4FA));
        text(L"Memory 峰值  "+fmt(peak,2)+L" MiB",rect(x+137,memoryY+13,236,28),11.5f,memoryColors[0],true);
        round(rect(controls,memoryY+13,132,28),7,ColorF(0xF2F3F7));
        for(int i=0;i<2;++i){
            const auto r=rect(controls+3+i*64,memoryY+16,62,22);
            if((i==0&&range==60)||(i==1&&range==300))round(r,5,white);
            text(i==0?L"60 秒":L"5 分钟",r,10.5f,(i==0&&range==60)||(i==1&&range==300)?ink:muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
            hit(42+i,r);
        }
        const wchar_t* memoryNames[]={L"Memory",L"Virtual Memory",L"Swap Memory"};
        const std::optional<double> memoryValues[]={pss,virtualMemory,swapMemory};
        const float legendWidth=(content-44)/3;
        for(int i=0;i<3;++i){
            const float lx=x+22+i*legendWidth;
            const auto color=memoryVisible[i]?memoryColors[i]:muted;
            if(hover==60+i)round(rect(lx-6,memoryY+44,legendWidth-6,30),6,ColorF(0xF5F6FA));
            line(lx,memoryY+59,lx+22,memoryY+59,color,2);
            text(memoryNames[i],rect(lx+32,memoryY+46,legendWidth-126,26),11.5f,color);
            text(fmt(memoryValues[i],2),rect(lx+legendWidth-94,memoryY+46,76,26),13,memoryVisible[i]?ink:muted,true,DWRITE_TEXT_ALIGNMENT_TRAILING);
            hit(60+i,rect(lx-6,memoryY+44,legendWidth-6,30));
        }
        double memMax=512;
        bool memoryHasData=false;
        for(const auto& s:state.history)if(s.package==state.package&&s.serial==state.selected&&now-s.monotonic<=std::chrono::seconds(range))
            for(int i=0;i<3;++i)if(memoryVisible[i])if(auto value=memorySeries[i](s)){memMax=std::max(memMax,*value*1.1);memoryHasData=true;}
        double step=std::pow(10.0,std::floor(std::log10(memMax/3)));
        const double units=memMax/(3*step);
        step*=units<=1?1:units<=2?2:units<=5?5:10;
        memMax=3*step;
        const auto memoryGraph=rect(x+70,memoryY+92,content-95,chartH-130);
        chartGrid(memoryGraph,memMax,48);
        for(int i=0;i<3;++i)if(memoryVisible[i])plot(memoryGraph,memorySeries[i],memMax,memoryColors[i],false);
        if(!memoryHasData)text(memoryVisible[0]||memoryVisible[1]||memoryVisible[2]?L"等待采样":L"选择曲线",memoryGraph,13,muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        text(range==60?L"−60s":L"−5min",rect(memoryGraph.left,memoryGraph.bottom+6,60,18),9.5f,muted);
        text(range==60?L"−30s":L"−2.5min",rect((memoryGraph.left+memoryGraph.right)/2-30,memoryGraph.bottom+6,60,18),9.5f,muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        text(L"现在",rect(memoryGraph.right-40,memoryGraph.bottom+6,40,18),9.5f,muted,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        if(mouseY>=170&&mouseY<h-42&&contains(memoryGraph,mouseX,mouseY)&&memoryHasData){
            const double wanted=(memoryGraph.right-mouseX)/(memoryGraph.right-memoryGraph.left)*range;
            const prefneko::Sample* nearest=nullptr;
            double distance=3;
            for(const auto& s:state.history){
                const double age=std::chrono::duration<double>(now-s.monotonic).count();
                bool hasValue=false;for(int i=0;i<3;++i)if(memoryVisible[i]&&memorySeries[i](s))hasValue=true;
                if(s.package==state.package&&s.serial==state.selected&&hasValue&&age>=0&&age<=range&&std::abs(age-wanted)<distance){nearest=&s;distance=std::abs(age-wanted);}
            }
            if(nearest){
                const float age=std::chrono::duration<float>(now-nearest->monotonic).count();
                const float sx=memoryGraph.right-age/range*(memoryGraph.right-memoryGraph.left);
                line(sx,memoryGraph.top,sx,memoryGraph.bottom,ColorF(0xD8DCE6));
                for(int i=0;i<3;++i)if(memoryVisible[i])if(auto value=memorySeries[i](*nearest)){
                    const float sy=memoryGraph.bottom-static_cast<float>(std::clamp(*value/memMax,0.0,1.0))*(memoryGraph.bottom-memoryGraph.top);
                    dot(sx,sy,4,memoryColors[i]);dot(sx,sy,2,white);
                }
                const float tipX=std::clamp(sx-118,memoryGraph.left,memoryGraph.right-236),tipY=memoryGraph.top+4;
                round(rect(tipX,tipY,236,88),8,ink);
                text(timeOf(nearest->time)+L"  ·  MiB",rect(tipX+12,tipY+4,212,20),10.5f,white);
                for(int i=0;i<3;++i){
                    const float ty=tipY+28+18.f*i;
                    text(memoryNames[i],rect(tipX+12,ty,126,18),10.5f,memoryColors[i]);
                    text(fmt(memorySeries[i](*nearest),2),rect(tipX+140,ty,84,18),10.5f,white,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
                }
            }
        }

        const float gpuY=memoryY+chartH+18;
        gpuPanel(x,gpuY,content);
        const float by=gpuY+gpuPanelHeight()+18, bw=(content-gap)/2;
        for(int i=0;i<2;++i)card(rect(x+i*(bw+gap),by,bw,bottomH));
        text(L"CPU",rect(x+20,by+12,90,24),13,ink,true);
        text(L"整机占比",rect(x+bw-100,by+13,80,22),10,muted,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        text(fmt(health.cpu.app)+L" %",rect(x+20,by+44,bw-40,35),25,blue);
        const auto cpuGraph=rect(x+20,by+93,bw-40,62);
        plot(cpuGraph,cpuSeries,100,blue);
        line(x+20,by+160,x+bw-20,by+160,lineColor);
        text(L"整机",rect(x+20,by+167,80,20),10.5f,muted); text(fmt(health.cpu.device)+L" %",rect(x+bw-100,by+167,80,20),10.5f,secondary,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        if(mouseY>=170&&mouseY<h-42&&contains(cpuGraph,mouseX,mouseY)) {
            const double wanted=(cpuGraph.right-mouseX)/(cpuGraph.right-cpuGraph.left)*range;
            const prefneko::Sample* nearest=nullptr;
            double distance=3;
            for(const auto& s:state.history) {
                const double age=std::chrono::duration<double>(now-s.monotonic).count();
                if(s.serial==state.selected&&s.package==state.package&&s.health.cpu.app&&
                   age>=0&&age<=range&&std::abs(age-wanted)<distance) {
                    nearest=&s;distance=std::abs(age-wanted);
                }
            }
            if(nearest) {
                const float age=std::chrono::duration<float>(now-nearest->monotonic).count();
                const float sx=cpuGraph.right-age/range*(cpuGraph.right-cpuGraph.left);
                const auto& cpu=nearest->health.cpu;
                const float sy=cpuGraph.bottom-static_cast<float>(std::clamp(*cpu.app/100,0.0,1.0))*(cpuGraph.bottom-cpuGraph.top);
                line(sx,cpuGraph.top,sx,cpuGraph.bottom,ColorF(0xD8DCE6));
                dot(sx,sy,4,blue);dot(sx,sy,2,white);
                // CPU has a short, half-width plot: place the detail above it, within the visible viewport.
                const float tipX=std::clamp(sx-106,cpuGraph.left,cpuGraph.right-212);
                const float tipY=std::clamp(cpuGraph.top-80,174.f,h-46-72);
                round(rect(tipX,tipY,212,72),8,ink);
                text(timeOf(nearest->time)+L"  ·  CPU",rect(tipX+12,tipY+4,188,20),10.5f,white);
                text(L"应用 CPU",rect(tipX+12,tipY+28,110,18),10.5f,blue);
                text(fmt(cpu.app)+L" %",rect(tipX+128,tipY+28,72,18),10.5f,white,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
                text(L"整机 CPU",rect(tipX+12,tipY+46,110,18),10.5f,ColorF(0xDADDE6));
                text(fmt(cpu.device)+L" %",rect(tipX+128,tipY+46,72,18),10.5f,white,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        }
        const float tx=x+bw+gap;
        text(L"电池与温度",rect(tx+20,by+12,bw-80,24),13,ink,true); icon(9,tx+bw-39,by+15,teal,18);
        text(fmt(health.battery.level,0)+L" %",rect(tx+20,by+44,bw/2,35),25,ink);
        const wchar_t* charge=L"—";
        if(health.battery.status=="full")charge=L"已充满";else if(health.battery.status=="charging")charge=L"充电中";else if(health.battery.status=="discharging")charge=L"放电中";else if(health.battery.status=="not charging")charge=L"未充电";
        text(charge,rect(tx+bw-90,by+48,70,28),11,muted,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        const wchar_t* names[]={L"电池",L"CPU",L"GPU",L"机身"};
        const std::optional<double> temps[]={health.battery.celsius,health.thermal.cpu,health.thermal.gpu,health.thermal.skin};
        for(int i=0;i<4;++i){const float px=tx+20+(i%2)*(bw-40)/2,py=by+91+(i/2)*26;
            text(names[i],rect(px,py,40,20),10.5f,muted);text(fmt(temps[i])+L"°",rect(px+38,py,(bw-40)/2-46,20),11,secondary,false,DWRITE_TEXT_ALIGNMENT_TRAILING);}
        line(tx+20,by+160,tx+bw-20,by+160,lineColor);
        const wchar_t* levels[]={L"正常",L"轻度",L"中度",L"严重",L"临界",L"紧急",L"关机"};
        const auto st=health.thermal.status;
        text(L"热状态",rect(tx+20,by+167,80,20),10.5f,muted);text(st&&*st>=0&&*st<7?levels[*st]:L"—",rect(tx+bw-100,by+167,80,20),10.5f,st&&*st>1?amber:teal,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    void gpuPanel(float x,float y,float content) {
        card(rect(x,y,content,gpuPanelHeight()));
        text(L"GPU 带宽",rect(x+22,y+12,120,26),14,ink,true);
        text(L"GB/s · 整机 GPU 外部总线（非单应用、非 DDR 占比）",rect(x+138,y+13,content-300,24),10.5f,muted);
        gpuButton(33,rect(x+content-112,y+13,90,28),state.gpuBandwidthEnabled?L"关闭检测":L"开启检测");
        if(!state.gpuBandwidthEnabled) {
            text(L"默认关闭 · 开启后采集 GPU 外部读写带宽；不支持的设备显示不可用",rect(x+22,y+55,content-44,26),11,muted);
            return;
        }
        const auto& value=state.gpuBandwidth;
        const auto rd=value?std::optional(value->readGBs):std::nullopt;
        const auto wr=value?std::optional(value->writeGBs):std::nullopt;
        // Match the memory panel: thin line legends, 11.5pt labels and 13pt neutral values.
        const wchar_t* names[]={L"读取",L"写入",L"合计"};
        const std::optional<double> values[]={rd,wr,value?std::optional(value->readGBs+value->writeGBs):std::nullopt};
        const D2D1_COLOR_F colors[]={blue,teal,secondary};
        const float legendWidth=(content-44)/3;
        for(int i=0;i<3;++i) {
            const float lx=x+22+i*legendWidth;
            if(i<2)line(lx,y+59,lx+22,y+59,colors[i],2);
            text(names[i],rect(lx+(i<2?32:0),y+46,legendWidth-126,26),11.5f,colors[i]);
            text(fmt(values[i],2),rect(lx+legendWidth-94,y+46,76,26),13,ink,true,DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        const Value readSeries=[](const prefneko::Sample& s)->std::optional<double>{return s.gpuBandwidth?std::optional(s.gpuBandwidth->readGBs):std::nullopt;};
        const Value writeSeries=[](const prefneko::Sample& s)->std::optional<double>{return s.gpuBandwidth?std::optional(s.gpuBandwidth->writeGBs):std::nullopt;};
        double maximum=1;
        const auto now=state.paused&&!state.history.empty()?state.history.back().monotonic:prefneko::Clock::now();
        for(const auto& s:state.history)if(s.serial==state.selected&&s.package==state.package&&s.gpuBandwidth&&now-s.monotonic<=std::chrono::seconds(range))
            maximum=std::max(maximum,1.1*std::max(s.gpuBandwidth->readGBs,s.gpuBandwidth->writeGBs));
        maximum=std::ceil(maximum);
        const auto graph=rect(x+70,y+92,content-95,85);
        chartGrid(graph,maximum,48);
        plot(graph,readSeries,maximum,blue,false);
        plot(graph,writeSeries,maximum,teal,false);
        const auto status=wide(state.gpuBandwidthStatus);
        text(status,rect(x+22,y+187,content-44,24),10.5f,value?secondary:amber);
        hit(34,rect(x+22,y+187,content-44,24),status.c_str());
        const float mouseX=pointer.x*96.f/dpi,mouseY=confirmation?-1: pointer.y*96.f/dpi;
        if(mouseY>=170&&mouseY<h-42&&contains(graph,mouseX,mouseY)) {
            // Same time-based selection as the memory chart; ignore missing/other-device data.
            const double wanted=(graph.right-mouseX)/(graph.right-graph.left)*range;
            const prefneko::Sample* nearest=nullptr;
            double distance=3;
            for(const auto& s:state.history) {
                const double age=std::chrono::duration<double>(now-s.monotonic).count();
                if(s.serial==state.selected&&s.package==state.package&&s.gpuBandwidth&&
                   age>=0&&age<=range&&std::abs(age-wanted)<distance) {
                    nearest=&s;distance=std::abs(age-wanted);
                }
            }
            if(nearest) {
                const float age=std::chrono::duration<float>(now-nearest->monotonic).count();
                const float sx=graph.right-age/range*(graph.right-graph.left);
                const auto& bandwidth=*nearest->gpuBandwidth;
                const double selected[]={bandwidth.readGBs,bandwidth.writeGBs,bandwidth.readGBs+bandwidth.writeGBs};
                line(sx,graph.top,sx,graph.bottom,ColorF(0xD8DCE6));
                for(int i=0;i<2;++i) {
                    const float sy=graph.bottom-static_cast<float>(std::clamp(selected[i]/maximum,0.0,1.0))*(graph.bottom-graph.top);
                    dot(sx,sy,4,colors[i]);dot(sx,sy,2,white);
                }
                // Place beside the sample so the short chart's highlighted points stay visible.
                const float tipX=std::clamp(sx-248>=graph.left?sx-248:sx+12,graph.left,graph.right-236);
                // Keep the full popup inside the visible scrolling viewport, including at the bottom edge.
                const float tipY=std::clamp(graph.top+4,174.f,h-46-88);
                round(rect(tipX,tipY,236,88),8,ink);
                text(timeOf(nearest->time)+L"  ·  GB/s",rect(tipX+12,tipY+4,212,20),10.5f,white);
                for(int i=0;i<3;++i) {
                    const float ty=tipY+28+18.f*i;
                    text(names[i],rect(tipX+12,ty,126,18),10.5f,i<2?colors[i]:ColorF(0xDADDE6));
                    text(fmt(selected[i],2),rect(tipX+140,ty,84,18),10.5f,white,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
                }
            }
        }
    }
    bool hasSamples(const std::string& serial={}) const {
        return std::any_of(fleet.devices.begin(),fleet.devices.end(),[&](const auto& item){
            return (serial.empty()||item.device.serial==serial)&&item.state.sampleCount>0;
        });
    }
    void openClearConfirmation(const std::string& serial,int origin,bool all=false) {
        if((!all&&serial.empty())||!hasSamples(all?std::string{}:serial))return;
        Confirmation target;
        target.origin=origin;target.all=all;
        // Freeze the complete displayed scope, including offline/empty devices.
        // Never resolve destructive targets from a later view or discovery result.
        for(const auto& item:fleet.devices)if(all||item.device.serial==serial){
            target.serials.push_back(item.device.serial);
            if(!all)target.model=wide(item.displayName());
        }
        if(target.serials.empty())return;
        if(all)target.model=L"本次范围："+std::to_wstring(target.serials.size())+L" 台设备";
        endEdit();
        beginConfirmation(std::move(target));
    }
    void requestExit() {
        if(monitor.close()){DestroyWindow(window);return;} // Atomic check across all samplers.
        Confirmation target;
        target.exit=true;target.origin=focus;
        if(aliasInput){ShowWindow(aliasInput,SW_HIDE);SetFocus(window);}
        beginConfirmation(std::move(target));
    }
    void beginConfirmation(Confirmation target) {
        confirmation=std::move(target);
        hover=0;focus=modalCancel;modalPressed=0;pointer={-1,-1};hits.clear();
        draggingScroll=false;
        if(GetCapture()==window)ReleaseCapture();
        invalidate();
    }
    void closeConfirmation(bool confirmed) {
        if(!confirmation)return;
        const auto target=*confirmation;
        confirmation.reset();modalPressed=0;hover=0;focus=target.origin;pointer={-1,-1};hits.clear();
        if(GetCapture()==window)ReleaseCapture();
        if(target.exit){
            if(confirmed){monitor.close(true);DestroyWindow(window);return;}
            if(aliasInput){ShowWindow(aliasInput,SW_SHOW);SetFocus(aliasInput);} // Restore the unsaved draft.
        }else if(confirmed){
            monitor.clearDevices(target.serials);
            toast(target.all?L"已清空本次 "+std::to_wstring(target.serials.size())+L" 台设备的采样记录":L"已清空 "+target.model+L" 的采样记录");
        }
        syncState();invalidate();
    }
    void drawConfirmation() {
        if(!confirmation)return;
        // Keep background sampling alive, but replace all underlying hit targets.
        hits.clear();
        fill(rect(0,0,w,h),ColorF(0x272A36,0.24f));
        if(confirmation->exit){
            constexpr float dw=392,dh=156;
            const float x=(w-dw)/2,y=(h-dh)/2;
            card(rect(x,y,dw,dh));
            text(L"关闭 PrefNeko？",rect(x+24,y+17,dw-48,32),18,ink,true);
            text(L"关闭将丢失本次未清空的采样记录。",rect(x+24,y+53,dw-48,26),13,secondary);
            button(modalCancel,rect(x+dw-232,y+dh-58,88,34),L"取消",-1,true);
            button(modalConfirm,rect(x+dw-132,y+dh-58,108,34),L"关闭并清空");
            hit(modalDismiss,rect(w-46,0,46,30)); // Closing the prompt is cancellation.
            return;
        }
        constexpr float dw=456,dh=292;
        const float x=(w-dw)/2,y=(h-dh)/2;
        round(rect(x,y+8,dw,dh),16,ColorF(0x272A36,0.10f));
        card(rect(x,y,dw,dh));
        round(rect(x+24,y+24,36,36),10,ColorF(0xF0ECFA));
        // Small line-art trash icon, using the same palette and stroke as toolbar icons.
        line(x+34,y+35,x+50,y+35,purple,1.5f);
        round(rect(x+39,y+31,6,4),1.5f,purple,true);
        round(rect(x+36,y+35,12,15),2,purple,true);
        line(x+40,y+39,x+40,y+46,purple,1.5f);line(x+44,y+39,x+44,y+46,purple,1.5f);
        text(confirmation->all?L"清空全部采样记录？":L"清空采样记录？",rect(x+74,y+23,dw-98,38),18,ink,true);
        text(L"将清空记录并重置本轮统计，此操作不可撤销。",rect(x+24,y+74,dw-48,24),12,secondary);
        round(rect(x+24,y+110,dw-48,60),9,bg);
        text(confirmation->model,rect(x+38,y+118,dw-190,23),12.5f,ink,true);
        text(confirmation->all?L"已固定本次范围，新接入设备不会被清空":wide(confirmation->serials.front()),rect(x+38,y+141,dw-76,18),10.5f,muted);
        std::size_t count=0;
        for(const auto& item:fleet.devices)
            if(std::find(confirmation->serials.begin(),confirmation->serials.end(),item.device.serial)!=confirmation->serials.end())count+=item.state.sampleCount;
        text(std::to_wstring(count)+L" 条记录",rect(x+dw-146,y+118,108,23),11,secondary,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        text(confirmation->all?L"包含离线设备，不改变各设备的连接与采样状态。":L"仅影响此设备，其他设备与当前采样状态保持不变。",rect(x+24,y+181,dw-48,22),11,secondary);
        text(L"建议先导出；正在进行的采样会继续产生新记录。",rect(x+24,y+203,dw-48,20),10.5f,muted);
        button(modalCancel,rect(x+dw-228,y+dh-58,88,34),L"取消");
        button(modalConfirm,rect(x+dw-128,y+dh-58,104,34),confirmation->all?L"清空全部":L"确认清空",-1,true);
    }
    void records(float x,float content) {
        const float y=174;
        card(rect(x,y,content,h-y-44));
        text(L"采样记录",rect(x+24,y+17,160,28),15,ink,true);
        text(std::to_wstring(state.history.size())+L" 条",rect(x+110,y+20,100,23),11,muted);
        button(50,rect(x+content-114,y+17,90,30),L"清空",-1,false,!state.history.empty());
        const float switchX=x+content-322;
        round(rect(switchX,y+17,196,30),7,ColorF(0xF2F3F7));
        const int recordTab=gpuRecords?2:memoryRecords?1:0;
        for(int i=0;i<3;++i){
            const auto r=rect(switchX+3+64.f*i,y+20,62,24);
            if(recordTab==i)round(r,5,white);
            text(i==0?L"概览":i==1?L"内存":L"GPU",r,11,recordTab==i?ink:muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
            hit(64+i,r);
        }
        const std::vector<float> ratios=gpuRecords?std::vector<float>{0,.12f,.40f,.60f,.80f,1.f}:memoryRecords?std::vector<float>{0,.12f,.33f,.49f,.65f,.84f,1.f}:std::vector<float>{0,.13f,.40f,.50f,.63f,.77f,.87f,1.f};
        const std::vector<std::wstring> labels=gpuRecords?std::vector<std::wstring>{L"时间",L"前台应用",L"GPU 读取 · GB/s",L"GPU 写入 · GB/s",L"GPU 合计 · GB/s"}:memoryRecords?std::vector<std::wstring>{L"时间",L"应用",L"Memory · MiB",L"峰值 · MiB",L"Virtual Memory · MiB",L"Swap Memory · MiB"}:std::vector<std::wstring>{L"时间",L"应用",L"FPS",L"CPU %",L"PSS · MiB",L"Jank/10min",L"BigJank/10min"};
        const float area=content-48;
        for(std::size_t i=0;i<labels.size();++i)text(labels[i],rect(x+24+area*ratios[i],y+65,area*(ratios[i+1]-ratios[i])-10,25),11,muted,true);
        line(x+24,y+99,x+content-24,y+99,lineColor);
        const int rows=std::max(1,static_cast<int>((h-y-163)/38));
        scroll=std::clamp(scroll,0,std::max(0,static_cast<int>(state.history.size())-rows));
        for(int r=0;r<rows;++r){
            const int index=static_cast<int>(state.history.size())-1-scroll-r;if(index<0)break;
            const auto& s=state.history[index];const float ry=y+104+r*38.f;
            if(r%2==0)round(rect(x+14,ry,content-28,36),6,ColorF(0xFAFAFC));
            const auto& mem=s.health.memory;
            const std::vector<std::wstring> values=gpuRecords?
                std::vector<std::wstring>{timeOf(s.time),wide(s.package),fmt(s.gpuBandwidth?std::optional(s.gpuBandwidth->readGBs):std::nullopt,2),fmt(s.gpuBandwidth?std::optional(s.gpuBandwidth->writeGBs):std::nullopt,2),fmt(s.gpuBandwidth?std::optional(s.gpuBandwidth->readGBs+s.gpuBandwidth->writeGBs):std::nullopt,2)}:memoryRecords?
                std::vector<std::wstring>{timeOf(s.time),wide(s.package),fmt(mem.pss?std::optional(*mem.pss/1024.0):std::nullopt,2),fmt(s.memoryPeakPss?std::optional(*s.memoryPeakPss/1024.0):std::nullopt,2),fmt(mem.virtualSize?std::optional(*mem.virtualSize/1024.0):std::nullopt,2),fmt(mem.swap?std::optional(*mem.swap/1024.0):std::nullopt,2)}:
                std::vector<std::wstring>{timeOf(s.time),wide(s.package),fmt(s.fps),fmt(s.health.cpu.app)+L"%",fmt(mem.pss?std::optional(*mem.pss/1024.0):std::nullopt),s.jank10min?std::to_wstring(s.jank10min->jank):L"—",s.jank10min?std::to_wstring(s.jank10min->bigJank):L"—"};
            for(std::size_t i=0;i<values.size();++i)text(values[i],rect(x+24+area*ratios[i],ry,area*(ratios[i+1]-ratios[i])-10,36),i==1?10.5f:12.f,memoryRecords&&i>=2?memoryColors[i>=4?i-3:0]:i==2?purple:secondary);
        }
        if(state.history.empty())text(L"暂无采样",rect(x,y+120,content,h-y-200),14,muted,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        if(!state.history.empty())text(L"最新在前  ·  "+std::to_wstring(scroll+1)+L"–"+std::to_wstring(std::min(scroll+rows,static_cast<int>(state.history.size()))),rect(x+24,h-80,content-48,24),10.5f,muted);
    }
    void updateScreenDpi() {
        if (!screen) return;
        screen->SetDpi(dpi,dpi);
        screenBrand=loadBrandBitmap(screen.Get(),dpi);
    }
    void draw() {
        if(!screen){
            RECT client;GetClientRect(window,&client);
            if(FAILED(factory->CreateHwndRenderTarget(RenderTargetProperties(),HwndRenderTargetProperties(window,SizeU(client.right,client.bottom)),&screen)))return;
            updateScreenDpi();
        }
        if(!screenBrush && FAILED(screen->CreateSolidColorBrush(ink,&screenBrush)))return;
        if(paintScene(screen.Get(),screenBrush.Get(),screenBrand.Get())==D2DERR_RECREATE_TARGET){screenBrand.Reset();screenBrush.Reset();screen.Reset();}
    }
    HRESULT paintScene(ID2D1RenderTarget* target,ID2D1SolidColorBrush* solid,ID2D1Bitmap* brand) {
        rt=target;brush=solid;
        rt->BeginDraw();rt->Clear(bg);rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        hits.clear();deviceInfoBounds={};sidebar(brand);captionButtons();
        const float x=side+28,content=w-x-28;
        text(page==0?L"设备总览":page==1?L"性能概览":L"采样记录",rect(x,33,250,39),25,ink,true);
        const float right=x+content;
        std::wstring duration=L"00:00";
        if(!state.history.empty()){
            double seconds=0;for(const auto& s:state.history)seconds+=s.interval;
            const int n=static_cast<int>(seconds);std::wostringstream o;o<<std::setfill(L'0')<<std::setw(2)<<n/60<<L':'<<std::setw(2)<<n%60;duration=o.str();
        }
        if(page==0) {
            dot(right-466,53,3.5f,fleet.sampling?teal:fleet.allPaused?amber:muted);
            text(std::to_wstring(fleet.sampling)+L" 台正在采样",rect(right-454,40,100,26),11,secondary);
            button(30,rect(right-342,35,110,36),fleet.allPaused?L"全部开始":L"全部暂停",fleet.allPaused?5:4);
            button(51,rect(right-220,35,98,36),L"清空全部",-1,false,hasSamples());
            button(31,rect(right-110,35,110,36),L"导出全部",3,true);
            card(rect(x,94,content,62));
            const wchar_t* labels[]={L"已连接",L"正在采样",L"待开始",L"已暂停",L"离线 / 未授权"};
            const std::size_t counts[]={fleet.connected,fleet.sampling,fleet.pending,fleet.paused,fleet.devices.size()-fleet.connected};
            for(int i=0;i<5;++i) {
                const float sx=x+content*i/5;
                if(i)line(sx,110,sx,140,lineColor);
                text(labels[i],rect(sx+22,104,content/5-44,20),10.5f,muted);
                text(std::to_wstring(counts[i])+L" 台",rect(sx+22,124,content/5-44,23),14,ink,true);
            }
        } else {
            const float clearSpace=page==1?92.f:0.f;
            dot(right-329-clearSpace,53,3.5f,!state.samplingStarted?muted:state.paused?amber:state.online?teal:muted);
            text(!state.samplingStarted?L"未开始":state.paused?L"已暂停":state.online?L"实时":L"离线",rect(right-318-clearSpace,40,48,26),11,secondary);
            text(duration,rect(right-269-clearSpace,40,52,26),11,muted);
            button(30,rect(right-202-clearSpace,35,110,36),!state.samplingStarted?L"开始采样":state.paused?L"继续":L"暂停",state.paused?5:4);
            if(page==1)button(52,rect(right-172,35,80,36),L"清空数据",-1,false,hasSamples(state.selected));
            button(31,rect(right-80,35,80,36),L"导出",3,true);
            card(rect(x,94,content,62));
            round(rect(x+16,108,34,34),10,ColorF(0xF0ECFA));icon(1,x+25,116,purple,17);
            std::wstring model=state.selected.empty()?L"选择设备":wide(state.selected);
            if(const auto* item=selectedDeviceInfo()) {
                model=wide(item->displayName());
                if(item->alias.empty()&&!item->info.data.manufacturer.empty())
                    model=wide(item->info.data.manufacturer)+L" "+model;
            }
            text(model,rect(x+62,102,180,24),12.5f,ink,true);text(wide(state.selected),rect(x+62,127,190,17),10,muted);
            hit(21,rect(x+10,99,244,52),L"查看设备，不影响其他设备采样");
            line(x+260,110,x+260,140,lineColor);
            text(!state.samplingStarted?L"尚未开始采样":state.package.empty()?L"等待前台应用":wide(state.package),rect(x+280,102,content-454,26),12,ink,true);
            deviceInfoLine(rect(x+280,127,content-454,19));
            gpuButton(32,rect(right-152,110,136,30),state.gpuBandwidthEnabled?L"GPU 带宽：开":L"GPU 带宽：关");
        }
        mainGraph={};
        overviewTrack={};overviewThumb={};
        if(page!=2){
            auto& position=page==0?homeScroll:overviewScroll;
            position=std::clamp(position,0.f,overviewScrollMax());
            if(page==0)managementBar(x,content);
            const float viewportY=viewportTop(), viewportHeight=h-42-viewportY;
            rt->PushAxisAlignedClip(rect(x-2,viewportY,content+4,viewportHeight),D2D1_ANTIALIAS_MODE_ALIASED);
            drawingOverview=true;
            if(page==0)home(x,content);else overview(x,content);
            drawingOverview=false;
            rt->PopAxisAlignedClip();
            if(overviewScrollMax()>0){
                overviewTrack=rect(w-20,viewportY,14,viewportHeight);
                const float viewport=overviewTrack.bottom-overviewTrack.top;
                const float thumbHeight=std::max(36.f,viewport*viewport/(overviewBottom()-viewportY));
                const float thumbTop=viewportY+(viewport-thumbHeight)*pageScroll()/overviewScrollMax();
                overviewThumb=rect(w-15,thumbTop,5,thumbHeight);
                round(overviewThumb,2.5f,draggingScroll||hover==70?ColorF(0xA9AEBD):ColorF(0xCDD1DC));
                hit(70,overviewTrack);
            }
        }else records(x,content);
        std::wstring footer;
        if(prefneko::Clock::now()<noticeUntil)footer=notice;
        else if(!fleet.settingsError.empty())footer=wide(fleet.settingsError);
        else if(page==0)footer=fleet.error.empty()?L"默认不采样 · 点击开始后采集 · 各设备独立保存记录":wide(fleet.error);
        else if(!state.error.empty())footer=wide(state.error);
        else footer=!state.samplingStarted?L"点击“开始采样”后采集":state.paused?L"采样已暂停":L"SurfaceFlinger  ·  ADB";
        text(footer,rect(x,h-28,content-170,20),10,muted);
        text(L"PrefNeko  /  Desktop",rect(right-170,h-28,170,20),10,muted,false,DWRITE_TEXT_ALIGNMENT_TRAILING);
        drawConfirmation();
        if(focus){bool visible=false;for(const auto& b:hits)if(b.id==focus){round(b.bounds,7,purple,true);visible=true;}if(!visible)focus=0;}
        for(const auto& b:hits)if(b.id==hover&&!b.tip.empty()){
            const float px=std::min(w-245.f,pointer.x*96.f/dpi+12),py=std::min(h-30.f,pointer.y*96.f/dpi+18);
            round(rect(px,py,230,26),6,ink);text(b.tip,rect(px+8,py,214,26),10,white);break;
        }
        if(!confirmation)deviceInfoTooltip();
        const auto result=rt->EndDraw();rt=nullptr;brush.Reset();return result;
    }
    int at(float x,float y)const {for(const auto& b:hits)if(contains(b.bounds,x,y))return b.id;return 0;}
    void toast(std::wstring s){notice=std::move(s);noticeUntil=prefneko::Clock::now()+std::chrono::seconds(5);invalidate();}
    void exportFile(const std::string& serial,bool all=false){
        if(!all&&serial.empty()){toast(L"请先选择设备");return;}
        // Freeze this explicit device's records before the native dialog pumps timer messages.
        const auto samples=monitor.samples(all?std::string{}:serial);
        if(samples.empty()){toast(L"暂无可导出的采样");return;}
        auto stem=all?std::wstring(L"All"):wide(serial);
        for(auto& c:stem)if(c<32||std::wstring_view(L"<>:\"/\\|?*").find(c)!=std::wstring_view::npos)c=L'_';
        if(stem.size()>80)stem.resize(80);
        const auto title=all?std::wstring(L"导出全部设备采样记录"):L"导出设备采样记录 — "+wide(serial);
        wchar_t path[MAX_PATH]{};
        const auto name=L"PrefNeko-"+stem+L"-"+timeOf(std::chrono::system_clock::now(),L"%Y%m%d-%H%M%S")+L".csv";
        wcsncpy_s(path,name.c_str(),_TRUNCATE);
        OPENFILENAMEW dialog{sizeof(dialog)};dialog.hwndOwner=window;dialog.lpstrFilter=L"CSV (*.csv)\0*.csv\0\0";
        dialog.lpstrFile=path;dialog.nMaxFile=MAX_PATH;dialog.lpstrDefExt=L"csv";dialog.lpstrTitle=title.c_str();
        dialog.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
        if(!GetSaveFileNameW(&dialog))return;
        try{prefneko::exportCsv(path,samples);toast(L"已导出 "+std::to_wstring(samples.size())+L" 条采样");}
        catch(const std::exception& e){MessageBoxW(window,wide(e.what()).c_str(),L"导出失败",MB_ICONERROR);}
    }
    void devicesMenu(){
        HMENU menu=CreatePopupMenu();
        std::vector<std::string> serials; // A native popup pumps timers; freeze its command targets.
        if(fleet.devices.empty())AppendMenuW(menu,MF_STRING|MF_GRAYED,0,L"暂无设备");
        for(const auto& item : fleet.devices) {
            const auto& d=item.device;
            auto label=wide(item.displayName()+"   "+d.serial+(d.state=="device"?"":"  ["+d.state+"]"));
            for(size_t at=0; (at=label.find(L'&',at))!=label.npos; at+=2) label.insert(at,1,L'&');
            AppendMenuW(menu,MF_STRING|(d.serial==state.selected?MF_CHECKED:0),1000+serials.size(),label.c_str());
            serials.push_back(d.serial);
        }
        POINT p;GetCursorPos(&p);const int chosen=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,window,nullptr);
        DestroyMenu(menu);if(chosen>=1000&&chosen<1000+static_cast<int>(serials.size())){monitor.select(serials[chosen-1000]);page=1;}
    }
    void action(int id){
        if(confirmation){
            if(id==modalCancel||id==modalConfirm||id==modalDismiss)closeConfirmation(id==modalConfirm);
            return;
        }
        if(id>=1&&id<=3){
            const WPARAM command=id==1?SC_CLOSE:id==2?SC_MINIMIZE:IsZoomed(window)?SC_RESTORE:SC_MAXIMIZE;
            PostMessageW(window,WM_SYSCOMMAND,command,0);
            return;
        }
        if(id>=10&&id<=12){endEdit();page=id-10;scroll=0;focus=0;hover=0;}
        if(id==20)monitor.refresh();
        if(id==21)devicesMenu();
        if(id==22){endEdit();page=0;homeScroll=0;}
        if(id==editCancel)endEdit();
        if(id==editCommit)commitEdit();
        if(id==editField && aliasInput)SetFocus(aliasInput);
        if(id==30){if(page==0)monitor.pauseAll(!fleet.allPaused);else monitor.pause(state.selected,!state.paused);}
        if(id==31)exportFile(state.selected,page==0);
        if(id==32||id==33)monitor.enableGpuBandwidth(state.selected,!state.gpuBandwidthEnabled);
        if(id==40||id==42)range=60;
        if(id==41||id==43)range=300;
        if(id>=60&&id<=62)memoryVisible[id-60]=!memoryVisible[id-60];
        if(id>=64&&id<=66){memoryRecords=id==65;gpuRecords=id==66;scroll=0;}
        if(id==50||id==52)openClearConfirmation(state.selected,id);
        if(id==51)openClearConfirmation({},id,true);
        if(const auto found=deviceActions.find(id);found!=deviceActions.end()) {
            const auto target=found->second;
            if(target.kind==0){monitor.select(target.serial);page=1;}
            else if(target.kind==4)exportFile(target.serial); // No live fleet iterator across a native modal loop.
            else for(const auto& item:fleet.devices)if(item.device.serial==target.serial){
                if(target.kind==1)monitor.pause(target.serial,!item.state.paused);
                if(target.kind==2)monitor.enableGpuBandwidth(target.serial,!item.state.gpuBandwidthEnabled);
                if(target.kind==3)openClearConfirmation(target.serial,id);
                if(target.kind==5)beginEdit(item,EditMode::rename);
                if(target.kind==6)beginEdit(item,EditMode::forget);
                break;
            }
        }
        if(page!=0)endEdit();
        syncState();invalidate();
    }
    bool handleAliasKey(const MSG& msg) {
        if(!aliasInput||msg.hwnd!=aliasInput||msg.message!=WM_KEYDOWN)return false;
        if(msg.wParam==VK_TAB){
            SetFocus(window);focus=editField;
            SendMessageW(window,WM_KEYDOWN,VK_TAB,msg.lParam);return true;
        }
        if(msg.wParam!=VK_ESCAPE && msg.wParam!=VK_RETURN)return false;
        if(!(msg.lParam&(1LL<<30)))action(msg.wParam==VK_ESCAPE?editCancel:editCommit);
        return true;
    }
};

LRESULT CALLBACK windowProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    auto* app=reinterpret_cast<Desktop*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE){app=static_cast<Desktop*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);app->window=hwnd;SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));}
    if(!app)return DefWindowProcW(hwnd,msg,wp,lp);
    switch(msg){
    case WM_NCCALCSIZE:
        if(wp){
            // DWM hides the resize border when maximized; keep controls inside it.
            if(IsZoomed(hwnd)){
                auto& r=reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0];
                const UINT dpi=GetDpiForWindow(hwnd);
                const int pad=GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi);
                const int bx=GetSystemMetricsForDpi(SM_CXSIZEFRAME,dpi)+pad;
                const int by=GetSystemMetricsForDpi(SM_CYSIZEFRAME,dpi)+pad;
                r.left+=bx;r.right-=bx;r.top+=by;r.bottom-=by;
            }
            return 0;
        }
        break;
    case WM_NCHITTEST:{
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(hwnd,&p);
        RECT r;GetClientRect(hwnd,&r);const int edge=static_cast<int>(6*app->dpi/96);
        if(!IsZoomed(hwnd)){
            const bool left=p.x<edge,right=p.x>=r.right-edge,top=p.y<edge,bottom=p.y>=r.bottom-edge;
            if(top&&left)return HTTOPLEFT;if(top&&right)return HTTOPRIGHT;if(bottom&&left)return HTBOTTOMLEFT;if(bottom&&right)return HTBOTTOMRIGHT;
            if(left)return HTLEFT;if(right)return HTRIGHT;if(top)return HTTOP;if(bottom)return HTBOTTOM;
        }
        const float x=p.x*96.f/app->dpi,y=p.y*96.f/app->dpi;
        if(y<84&&!app->confirmation&&app->at(x,y)==0)return HTCAPTION;
        return HTCLIENT;
    }
    case WM_GETMINMAXINFO:{
        const float scale=app->dpi/96;
        auto* m=reinterpret_cast<MINMAXINFO*>(lp);m->ptMinTrackSize={static_cast<LONG>(1100*scale),static_cast<LONG>(800*scale)};
        MONITORINFO info{sizeof(info)};if(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&info)){
            m->ptMaxPosition={info.rcWork.left-info.rcMonitor.left,info.rcWork.top-info.rcMonitor.top};
            m->ptMaxSize={info.rcWork.right-info.rcWork.left,info.rcWork.bottom-info.rcWork.top};
        }return 0;
    }
    case WM_DPICHANGED:{app->dpi=HIWORD(wp);auto* r=reinterpret_cast<RECT*>(lp);SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);app->updateScreenDpi();app->layoutAlias(true);app->invalidate();return 0;}
    case WM_SIZE:{RECT r;GetClientRect(hwnd,&r);app->w=r.right*96.f/app->dpi;app->h=r.bottom*96.f/app->dpi;if(app->screen&&r.right&&r.bottom)app->screen->Resize(SizeU(r.right,r.bottom));app->layoutAlias();app->invalidate();return 0;}
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{PAINTSTRUCT paint;BeginPaint(hwnd,&paint);app->draw();EndPaint(hwnd,&paint);return 0;}
    case WM_TIMER:if(wp==timerId){app->syncState();app->invalidate();}return 0;
    case WM_MOUSEMOVE:{app->pointer={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};if(app->draggingScroll){app->dragOverviewScroll(app->pointer.y*96.f/app->dpi);return 0;}const int hit=app->at(app->pointer.x*96.f/app->dpi,app->pointer.y*96.f/app->dpi);if(hit!=app->hover){app->hover=hit;app->invalidate();}else if(app->page==1)app->invalidate();TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,hwnd,0};TrackMouseEvent(&event);return 0;}
    case WM_MOUSELEAVE:app->hover=0;app->pointer={-1,-1};app->invalidate();return 0;
    case WM_SETCURSOR:if(LOWORD(lp)==HTCLIENT){SetCursor(LoadCursorW(nullptr,app->hover==80?IDC_HELP:app->hover>3?IDC_HAND:IDC_ARROW));return TRUE;}break;
    case WM_LBUTTONDOWN:{
        if(app->aliasInput && GetFocus()==app->aliasInput)SetFocus(hwnd);
        const float x=GET_X_LPARAM(lp)*96.f/app->dpi,y=GET_Y_LPARAM(lp)*96.f/app->dpi;
        if(app->confirmation){
            const int id=app->at(x,y);
            app->modalPressed=id==Desktop::modalCancel||id==Desktop::modalConfirm||id==Desktop::modalDismiss?id:0;
            if(app->modalPressed){app->focus=id;SetCapture(hwnd);app->invalidate();}
            return 0;
        }
        const int target=app->at(x,y);
        if(app->isManagementAction(target)){
            app->managementPressed=target;SetCapture(hwnd);return 0;
        }
        if(app->page!=2&&app->overviewScrollMax()>0&&contains(app->overviewTrack,x,y)){
            app->draggingScroll=true;
            app->scrollDragOffset=y>=app->overviewThumb.top&&y<app->overviewThumb.bottom?y-app->overviewThumb.top:(app->overviewThumb.bottom-app->overviewThumb.top)/2;
            SetCapture(hwnd);app->dragOverviewScroll(y);return 0;
        }
        break;
    }
    case WM_LBUTTONUP:{
        if(app->confirmation){
            const int id=app->at(GET_X_LPARAM(lp)*96.f/app->dpi,GET_Y_LPARAM(lp)*96.f/app->dpi),pressed=app->modalPressed;
            app->modalPressed=0;if(GetCapture()==hwnd)ReleaseCapture();
            if(pressed&&pressed==id)app->action(id);
            return 0;
        }
        if(app->draggingScroll){app->draggingScroll=false;ReleaseCapture();app->invalidate();return 0;}
        const int id=app->at(GET_X_LPARAM(lp)*96.f/app->dpi,GET_Y_LPARAM(lp)*96.f/app->dpi);
        // Discovery may reorder cards during a click. Only activate the same management control on release.
        if(app->managementPressed || app->isManagementAction(id)){
            const int pressed=app->managementPressed;app->managementPressed=0;
            if(GetCapture()==hwnd)ReleaseCapture();
            if(!pressed || pressed!=id)return 0;
        }
        if(id){app->focus=0;app->action(id);}return 0;
    }
    case WM_CAPTURECHANGED:app->draggingScroll=false;app->modalPressed=0;app->managementPressed=0;app->invalidate();return 0;
    case WM_MOUSEWHEEL:
        if(app->confirmation)return 0;
        if(app->page!=2){
            POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(hwnd,&p);
            if(p.x*96.f/app->dpi>side)app->scrollOverviewTo(app->pageScroll()-GET_WHEEL_DELTA_WPARAM(wp)/static_cast<float>(WHEEL_DELTA)*72);
        }else{app->scroll=std::max(0,app->scroll-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA*3);app->invalidate();}
        return 0;
    case WM_KEYDOWN:
        // A held activation key must not reach the page after dismissing the modal.
        if((wp==VK_RETURN||wp==VK_SPACE)&&(lp&(1LL<<30)))return 0;
        if(app->confirmation){
            if(wp==VK_ESCAPE)app->closeConfirmation(false);
            else if(wp==VK_TAB){app->focus=app->focus==Desktop::modalCancel?Desktop::modalConfirm:Desktop::modalCancel;app->invalidate();}
            else if(wp==VK_RETURN||wp==VK_SPACE){
                if(app->focus==Desktop::modalCancel||app->focus==Desktop::modalConfirm)app->action(app->focus);
            }
            return 0; // No sampling/export/navigation shortcuts may leak through the modal.
        }
        if(wp==VK_TAB){std::vector<int> order;for(const auto& hit:app->hits)if(hit.id>3&&hit.id!=70&&std::find(order.begin(),order.end(),hit.id)==order.end())order.push_back(hit.id);if(!order.empty()){auto i=std::find(order.begin(),order.end(),app->focus);int at=i==order.end()?-1:static_cast<int>(i-order.begin());at=(at+((GetKeyState(VK_SHIFT)&0x8000)?-1:1)+static_cast<int>(order.size()))%static_cast<int>(order.size());app->focus=order[at];if(app->focus==Desktop::editField&&app->aliasInput)SetFocus(app->aliasInput);app->invalidate();}return 0;}
        if(wp==VK_RETURN&&app->focus){app->action(app->focus);return 0;}
        if(wp==VK_SPACE){app->action(30);return 0;}
        if(wp==VK_F5){app->action(20);return 0;}
        if(wp=='E'&&(GetKeyState(VK_CONTROL)&0x8000)){app->action(31);return 0;}
        if(wp==VK_ESCAPE){app->endEdit();app->focus=0;app->invalidate();return 0;}
        if(app->page!=2){
            if(wp==VK_HOME){app->scrollOverviewTo(0);return 0;}
            if(wp==VK_END){app->scrollOverviewTo(app->overviewScrollMax());return 0;}
            if(wp==VK_NEXT||wp==VK_PRIOR){app->scrollOverviewTo(app->pageScroll()+(wp==VK_NEXT?1:-1)*(app->h-252));return 0;}
            if(wp==VK_DOWN||wp==VK_UP){app->scrollOverviewTo(app->pageScroll()+(wp==VK_DOWN?40:-40));return 0;}
        }
        if(app->page==2&&(wp==VK_DOWN||wp==VK_UP)){app->scroll=std::max(0,app->scroll+(wp==VK_DOWN?1:-1));app->invalidate();return 0;}
        break;
    case WM_CLOSE:
        // Custom caption, Alt+F4 and the system menu all converge here.
        if (!IsWindowEnabled(hwnd)) return 0; // Native modal owner; X/Esc cancels that dialog.
        if (app->confirmation) app->closeConfirmation(false);
        else app->requestExit();
        return 0;
    case WM_DESTROY:app->endEdit();KillTimer(hwnd,timerId);PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try{
        std::string serial;int argc=0;LPWSTR* argv=CommandLineToArgvW(GetCommandLineW(),&argc);
        for(int i=1;i<argc;++i)if(std::wstring_view(argv[i])==L"--serial"&&i+1<argc)serial=narrow(argv[++i]);
        LocalFree(argv);
        Desktop app(std::move(serial));app.initialize();app.dpi=static_cast<float>(GetDpiForSystem());
        WNDCLASSEXW wc{sizeof(wc)};wc.lpfnWndProc=windowProc;wc.hInstance=instance;wc.lpszClassName=L"PrefNeko.Desktop";
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(IDI_PREFNEKO));wc.hIconSm=wc.hIcon;
        RegisterClassExW(&wc);
        MONITORINFO info{sizeof(info)};GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&info);
        const int width=std::min<int>(static_cast<int>(1280*app.dpi/96),info.rcWork.right-info.rcWork.left);
        const int height=std::min<int>(static_cast<int>(850*app.dpi/96),info.rcWork.bottom-info.rcWork.top);
        HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"PrefNeko — 性能监控",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
            info.rcWork.left+(info.rcWork.right-info.rcWork.left-width)/2,info.rcWork.top+(info.rcWork.bottom-info.rcWork.top-height)/2,
            width,height,nullptr,nullptr,instance,&app);
        if(!hwnd)throw std::runtime_error("Cannot create the desktop window.");
        int corner=2;DwmSetWindowAttribute(hwnd,33,&corner,sizeof(corner));
        MARGINS margin{1,1,1,1};DwmExtendFrameIntoClientArea(hwnd,&margin);
        SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);
        SetTimer(hwnd,timerId,500,nullptr);ShowWindow(hwnd,show);UpdateWindow(hwnd);
        MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){if(app.handleAliasKey(msg))continue;TranslateMessage(&msg);DispatchMessageW(&msg);}
    }catch(const std::exception& e){MessageBoxW(nullptr,wide(e.what()).c_str(),L"PrefNeko",MB_ICONERROR);CoUninitialize();return 1;}
    CoUninitialize();return 0;
}
