#include "device_info.hpp"
#include <iostream>
#include <stdexcept>

void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){
    try {
        const auto info=perf::deviceInfo("PNINFO1\r\nmanufacturer=Example\r\nmodel=Phone A\nandroid=14\nsdk=34\n"
            "soc_vendor=Vendor\nsoc=CHIP123\nplatform=chip\nabi=arm64-v8a,armeabi-v7a\n"
            "cores=0-3,6-7\nmem_kib=7589744\nPhysical size: 1080x2412\nOverride size: 720x1608\n");
        check(info.available()&&info.manufacturer=="Example"&&info.model=="Phone A"&&info.android=="14"&&info.sdk==34u,"properties and CRLF");
        check(info.cpuCores==6u&&info.memoryKiB==7589744ULL,"static CPU count and exact MemTotal in KiB");
        check(info.physicalSize==perf::ScreenSize{1080,2412}&&info.overrideSize==perf::ScreenSize{720,1608},"physical and override sizes stay distinct");
        check(info.soc=="CHIP123"&&info.socVendor=="Vendor"&&info.platform=="chip","chip values are device-reported, not guessed");
        check(perf::deviceInfo("PNINFO1\ncores=0-3,2-5\n").cpuCores==6u,"deduplicate CPU ranges");
        check(perf::deviceInfo("PNINFO1\ncores=0\n").cpuCores==1u,"single-core CPU");
        check(perf::deviceInfo("PNINFO1\ncores=0-7\n").available()&&perf::deviceInfo("PNINFO1\nOverride size: 720x1608\n").available(),"partial metadata remains available");
        for(const auto* value:{"","bad output","PNINFO2\nmodel=bad\n","model=bad\n"})
            check(!perf::deviceInfo(value).available(),"reject invalid protocol");
        for(const auto* value:{"cores=3-1","cores=-1","cores=0-99999999","cores=0,","cores=0,x","cores=0--3"})
            check(!perf::deviceInfo(std::string("PNINFO1\n")+value).cpuCores,"invalid CPU ranges");
        const auto missing=perf::deviceInfo("PNINFO1\nmanufacturer=unknown\nmodel=N/A\nandroid=null\nsoc=none\n"
            "sdk=0\nmem_kib=0\nPhysical size: 0x2400\n");
        check(!missing.available()&&!missing.sdk&&!missing.memoryKiB&&!missing.physicalSize,"missing data never becomes zero");
        for(const auto* value:{"mem_kib=-1","mem_kib=18446744073709551616","mem_kib=123garbage"})
            check(!perf::deviceInfo(std::string("PNINFO1\n")+value).memoryKiB,"overflow/negative/partial memory values");
        check(perf::deviceGpuRenderer("PNGLES1\nGLES: ARM, Mali-G610 MC6, OpenGL ES 3.2 v1.r32\n")=="Mali-G610 MC6","Mali renderer");
        check(perf::deviceGpuRenderer("PNGLES1\n  GLES: Qualcomm, Adreno (TM) 620, OpenGL ES 3.2\r\n")=="Adreno (TM) 620","Adreno renderer");
        check(perf::deviceGpuRenderer("PNGLES1\nGLES: Google, ANGLE (Vendor, GPU), OpenGL ES 3.2\n")=="ANGLE (Vendor, GPU)","commas in renderer");
        check(perf::deviceGpuRenderer("PNGLES1\nGLES: disabled\n").empty()&&perf::deviceGpuRenderer("GLES: A, GPU, OpenGL\n").empty(),"missing/invalid renderer output");
        std::cout<<"PASS device metadata parsing, missing values, chip identity, memory and display units\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
