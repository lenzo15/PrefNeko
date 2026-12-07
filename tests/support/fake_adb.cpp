// Test-only adb.exe, built in an isolated folder. Never talks to real devices.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <iostream>
#include <string>

std::string env(const char* name) {
    std::string result(32768, '\0');
    const auto n=GetEnvironmentVariableA(name,result.data(),static_cast<DWORD>(result.size()));
    if(!n||n>=result.size())return {};
    result.resize(n);return result;
}
void appendLog(const char* variable,const std::string& row) {
    const auto log=env(variable);
    if(log.empty())return;
    const HANDLE file=CreateFileA(log.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file!=INVALID_HANDLE_VALUE){DWORD n;WriteFile(file,row.data(),static_cast<DWORD>(row.size()),&n,nullptr);CloseHandle(file);}
}
int main(int argc,char** argv) {
    const auto devices=env("PREFNEKO_FAKE_DEVICES");
    if(devices.empty()){std::cerr<<"Test environment not set";return 1;}
    if(argc>=2&&std::string(argv[1])=="devices"){
        std::cout<<"List of devices attached\n";
        for(char id:devices)if(id>='A'&&id<='Z'){
            const bool unauthorized=env("PREFNEKO_FAKE_UNAUTHORIZED").find(id)!=std::string::npos;
            std::cout<<id<<" "<<(unauthorized?"unauthorized":"device")<<" product:test model:Simulated_"<<(env("PREFNEKO_FAKE_SAME_MODEL")=="1"?'X':id)<<" device:test\n";
        }
        return 0;
    }
    if(argc<5||std::string(argv[1])!="-s")return 1;
    const std::string serial=argv[2],verb=argv[3],cmd=argv[4];
    const bool metadata=verb=="shell"&&(cmd.find("PNINFO1")!=cmd.npos||cmd.find("PNGLES1")!=cmd.npos);
    appendLog(metadata?"PREFNEKO_FAKE_INFO_LOG":"PREFNEKO_FAKE_COMMAND_LOG",serial+" "+verb+"\n");
    if(devices.find(serial)==std::string::npos||env("PREFNEKO_FAKE_UNAUTHORIZED").find(serial)!=std::string::npos)return 1;
    const int index=serial[0]-'A'+1;
    const auto package=env("PREFNEKO_FAKE_SHARED").empty()?"com.test."+std::string(1,static_cast<char>('a'+index-1)):std::string("com.test.shared");
    if(verb=="push"||cmd.find("mali0")!=cmd.npos||cmd.find("prefneko-gpu.")!=cmd.npos){
        appendLog("PREFNEKO_FAKE_GPU_LOG",serial+" GPU\n");
    }
    if(verb=="push")return 0;
    if(verb!="shell")return 1;
    if(cmd.find("PNINFO1")!=cmd.npos){
        if(env("PREFNEKO_FAKE_INFO_SLOW")==serial)Sleep(6000);
        if(env("PREFNEKO_FAKE_INFO_FAIL")==serial)return 1;
        std::cout<<"PNINFO1\nmanufacturer=Test Vendor\nmodel=Test "<<serial<<"\nandroid="<<(env("PREFNEKO_FAKE_INFO_NEW")==serial?"15":"14")
                 <<"\nsdk=34\nsoc_vendor=Test\nsoc=Chip-"<<serial<<"\nplatform=platform-"<<serial
                 <<"\nabi=arm64-v8a\ncores=0-7\nmem_kib="<<index*4194304
                 <<"\nPhysical size: 1080x2400\n";
        return 0;
    }
    if(cmd.find("PNGLES1")!=cmd.npos){
        std::cout<<"PNGLES1\nGLES: Test Vendor, Test GPU "<<serial<<", OpenGL ES 3.2\n";return 0;
    }
    if(cmd.find("mali0")!=cmd.npos){
        // B has KGSL but no /dev/mali0; the old probe would reject this device.
        std::cout<<(serial!="B"?"MALI":cmd.find("/dev/kgsl-3d0")!=cmd.npos?"KGSL":"NONE")
                 <<"\narm64-v8a,armeabi-v7a\n";return 0;
    }
    if(cmd.find("mktemp -d")!=cmd.npos){std::cout<<"/data/local/tmp/prefneko-gpu.TEST0"<<serial<<"\n";return 0;}
    if(cmd.find("; exec ")!=cmd.npos){
        const bool kgsl=cmd.find(" --kgsl")!=cmd.npos;
        if(kgsl!=(serial=="B")){std::cerr<<"GPUBW_ERROR Wrong counter backend\n";return 1;}
        if(kgsl&&env("PREFNEKO_FAKE_KGSL_FAULT")=="gap"){
            std::cerr<<"GPUBW_GAP KGSL counter discontinuity\n";return 1;
        }
        if(kgsl&&env("PREFNEKO_FAKE_KGSL_FAULT")=="denied"){
            std::cerr<<"GPUBW_ERROR KGSL baseline GBIF read: Permission denied\n";return 1;
        }
        Sleep(950);
        std::cout<<"GPUBW1 1 "<<static_cast<long long>(index)*1000000000<<" 250000000 "
                 <<(kgsl?"256 117506048":"128 2825322496")<<"\n";
        return 0;
    }
    if(cmd.find("prefneko-gpu.")!=cmd.npos)return 0;
    // A uses legacy output; B models a real Android 16 --list/--latency pair with different display/app rates.
    const bool wrapped=serial=="B";
    const auto view="SurfaceView["+package+"/.Main](BLAST)";
    const auto lookup=wrapped?"a12bc34 "+view+" 01-02 03:04:05.678#44":view+"#4";
    if(cmd.find("--list")!=cmd.npos){
        std::cout<<"mCurrentFocus=Window{abc u0 "<<package<<"/.Main}\n";
        if(wrapped)std::cout<<"RequestedLayerState{Background for "<<lookup<<" parentId=42 z=-1}\n"
                            <<"RequestedLayerState{"<<lookup<<" parentId=42}\n";
        else std::cout<<lookup<<"\n";
        return 0;
    }
    if(cmd.find("--latency")!=cmd.npos){
        if(env("PREFNEKO_FAKE_SLOW")==serial)Sleep(6000);
        const auto mode=env("PREFNEKO_FAKE_LATENCY");
        const long long period=wrapped?33333333:16666667;
        const auto end=mode=="frozen"?8000000000LL:static_cast<long long>(GetTickCount64())*1000000/period*period;
        std::cout<<"16666667\n";
        // A wrong name on-device succeeds but returns only the display period.
        if(argc!=5 || cmd!="dumpsys SurfaceFlinger --latency '"+lookup+"'" || mode=="header")return 0;
        for(int i=127;i>=0;--i)std::cout<<"0 "<<end-i*period<<" 0\n";
        return 0;
    }
    if(cmd.find("@@GP:cpu")!=cmd.npos){
        const auto tick=GetTickCount64()/10;
        std::cout<<"@@GP:cpu\nHZ 100\nUP "<<tick/100.0<<"\ncpu "<<tick*4<<" 0 0 "<<tick*4<<" 0 0 0 0\n"
                 <<"PROC 4 (test) S 0 0 0 0 0 0 0 0 0 0 "<<tick*index<<" 0 0 0 0 0 0 0 42\n";
        if(cmd.find("dumpsys meminfo")!=cmd.npos)
            std::cout<<"@@GP:mem\nTOTAL PSS: "<<index*102400<<" TOTAL RSS: "<<index*204800<<"\n"
                     <<"@@GP:proc_mem\nPROC_MEMORY 4\nVmSize: 819200 kB\nVmSwap: 1024 kB\n"
                     <<"@@GP:bat\nlevel: 80\nscale: 100\ntemperature: 300\n"
                     <<"@@GP:thermal\nThermal Status: 0\n";
        return 0;
    }
    std::cerr<<"Unknown test command";return 1;
}
