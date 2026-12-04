#include "device_info.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <sstream>

namespace perf {
namespace {
std::string clean(std::string_view value) {
    while(!value.empty()&&std::isspace(static_cast<unsigned char>(value.front())))value.remove_prefix(1);
    while(!value.empty()&&std::isspace(static_cast<unsigned char>(value.back())))value.remove_suffix(1);
    if(value.size()>160) {
        std::size_t length=160;
        while(length&&(static_cast<unsigned char>(value[length])&0xC0)==0x80)--length;
        value=value.substr(0,length);
    }
    std::string result(value);
    std::erase_if(result,[](unsigned char c){return c<32||c==127;});
    auto lower=result;
    std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    if(lower=="unknown"||lower=="null"||lower=="n/a"||lower=="none")return {};
    return result;
}
template<class T> std::optional<T> number(std::string_view text,T maximum) {
    const auto s=clean(text);
    T result{};
    const auto parsed=std::from_chars(s.data(),s.data()+s.size(),result);
    if(parsed.ec!=std::errc{}||parsed.ptr!=s.data()+s.size()||result>maximum)return {};
    return result;
}
std::optional<ScreenSize> screen(std::string_view value) {
    const auto at=value.find('x');
    if(at==value.npos)return {};
    const auto w=number<unsigned>(value.substr(0,at),65535),h=number<unsigned>(value.substr(at+1),65535);
    if(!w||!h||!*w||!*h)return {};
    return ScreenSize{*w,*h};
}
std::optional<unsigned> cores(std::string_view value) {
    const auto s=clean(value);
    if(s.empty())return {};
    std::array<bool,4096> present{};
    std::size_t start=0;
    while(start<s.size()) {
        const auto end=s.find(',',start);
        const auto part=std::string_view(s).substr(start,end==s.npos?s.size()-start:end-start);
        const auto dash=part.find('-');
        const auto first=number<unsigned>(part.substr(0,dash),4095);
        const auto last=dash==part.npos?first:number<unsigned>(part.substr(dash+1),4095);
        if(!first||!last||*first>*last)return {};
        for(unsigned i=*first;i<=*last;++i)present[i]=true;
        if(end==s.npos)break;
        start=end+1;
        if(start==s.size())return {};
    }
    return static_cast<unsigned>(std::count(present.begin(),present.end(),true));
}
}
bool DeviceInfo::available() const {
    return !manufacturer.empty()||!model.empty()||!android.empty()||!socVendor.empty()||!soc.empty()||
           !platform.empty()||!abi.empty()||!gpu.empty()||sdk||cpuCores||memoryKiB||physicalSize||overrideSize;
}
DeviceInfo deviceInfo(std::string_view text) {
    DeviceInfo result;
    if(text.size()>65536)return result;
    std::istringstream in{std::string(text)};
    std::string line;
    if(!std::getline(in,line)||clean(line)!="PNINFO1")return result;
    while(std::getline(in,line)) {
        const auto s=clean(line);
        if(s.starts_with("Physical size:")){result.physicalSize=screen(std::string_view(s).substr(14));continue;}
        if(s.starts_with("Override size:")){result.overrideSize=screen(std::string_view(s).substr(14));continue;}
        const auto at=s.find('=');
        if(at==s.npos)continue;
        const auto key=s.substr(0,at),value=clean(std::string_view(s).substr(at+1));
        if(key=="manufacturer")result.manufacturer=value;
        else if(key=="model")result.model=value;
        else if(key=="android")result.android=value;
        else if(key=="sdk") {result.sdk=number<unsigned>(value,1000);if(result.sdk==0u)result.sdk.reset();}
        else if(key=="soc_vendor")result.socVendor=value;
        else if(key=="soc")result.soc=value;
        else if(key=="platform")result.platform=value;
        else if(key=="abi")result.abi=value;
        else if(key=="cores")result.cpuCores=cores(value);
        else if(key=="mem_kib") {
            result.memoryKiB=number<std::uint64_t>(value,1ULL<<50);
            if(result.memoryKiB==0ULL)result.memoryKiB.reset();
        }
    }
    return result;
}
std::string deviceGpuRenderer(std::string_view text) {
    if(text.size()>65536)return {};
    std::istringstream in{std::string(text)};
    std::string line;
    if(!std::getline(in,line)||clean(line)!="PNGLES1")return {};
    while(std::getline(in,line)) {
        // Do not truncate before locating separators: ANGLE renderers can contain commas.
        while(!line.empty()&&std::isspace(static_cast<unsigned char>(line.front())))line.erase(line.begin());
        if(!line.starts_with("GLES:"))continue;
        const auto first=line.find(',');
        if(first==line.npos)return {};
        auto last=line.rfind(", OpenGL");
        if(last==line.npos)last=line.find(',',first+1);
        if(last==line.npos||last<=first)return {};
        return clean(std::string_view(line).substr(first+1,last-first-1));
    }
    return {};
}
} // namespace perf
