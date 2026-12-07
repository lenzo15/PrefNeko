#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "monitor_fleet.hpp"
#include "adb_win.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace std::chrono_literals;
using prefneko::Clock;
namespace {
void check(bool pass,const char* message){if(!pass)throw std::runtime_error(message);}
template<class Predicate> void until(Predicate predicate,const char* message){
    const auto deadline=Clock::now()+12s;
    while(!predicate()){if(Clock::now()>=deadline)throw std::runtime_error(message);std::this_thread::sleep_for(100ms);}
    std::cout<<"PASS "<<message<<std::endl;
}
prefneko::State get(const prefneko::MonitorFleet& fleet,const std::string& serial){
    const auto state=fleet.state(false);
    for(const auto& entry:state.devices)if(entry.device.serial==serial)return entry.state;
    return {};
}
prefneko::DeviceInfoState info(prefneko::MonitorFleet& fleet,const std::string& serial){
    for(const auto& entry:fleet.state(false).devices)if(entry.device.serial==serial)return entry.info;
    return {};
}
void set(const char* name,const char* value){check(SetEnvironmentVariableA(name,value)!=0,"set test environment");}
std::string read(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary);return {(std::istreambuf_iterator<char>(in)),{}};}
}
int main(int argc,char** argv){
    const auto start=Clock::now();
    const auto log=std::filesystem::temp_directory_path()/("prefneko-fleet-"+std::to_string(GetCurrentProcessId())+".log");
    const auto csv=log.string()+".csv";
    const auto singleCsv=log.string()+".single.csv";
    const auto commands=log.string()+".commands";
    const auto metadata=log.string()+".metadata";
    try {
        check(argc==2,"need isolated fake adb path");
        const auto path=std::filesystem::absolute(argv[1]);
        check(path.filename()=="adb.exe"&&std::filesystem::is_regular_file(path),"isolated fake adb exists");
        std::filesystem::current_path(path.parent_path());
        set("PREFNEKO_FAKE_DEVICES","AB");set("PREFNEKO_FAKE_KGSL_FAULT",nullptr);set("PREFNEKO_FAKE_LATENCY",nullptr);
        std::filesystem::remove(log);std::filesystem::remove(commands);
        set("PREFNEKO_FAKE_GPU_LOG",log.string().c_str());
        set("PREFNEKO_FAKE_COMMAND_LOG",commands.c_str());
        std::filesystem::remove(metadata);set("PREFNEKO_FAKE_INFO_LOG",metadata.c_str());
        set("PREFNEKO_FAKE_INFO_SLOW",nullptr);set("PREFNEKO_FAKE_INFO_FAIL",nullptr);set("PREFNEKO_FAKE_INFO_NEW",nullptr);
        set("PREFNEKO_FAKE_UNAUTHORIZED",nullptr);set("PREFNEKO_FAKE_SLOW",nullptr);set("PREFNEKO_FAKE_SHARED",nullptr);
        // Verify resolution before constructing workers: tests must never hit real ADB.
        check(Adb().run({"devices","-l"},{}).text.find("Simulated_A")!=std::string::npos,"resolve isolated fake adb");
        {
            prefneko::MonitorFleet fleet("A");
            until([&]{return get(fleet,"A").online&&get(fleet,"B").online;},"discover both devices without sampling");
            check(fleet.state().pending==2&&fleet.state().paused==0&&fleet.state().sampling==0&&fleet.state().allPaused,"not-started has its own status/count");
            until([&]{return info(fleet,"A").queried&&info(fleet,"B").queried;},"static metadata loads before Start");
            check(info(fleet,"A").data.soc=="Chip-A"&&info(fleet,"B").data.gpu=="Test GPU B","metadata stays serial-pinned");
            check(info(fleet,"A").data.memoryKiB==4194304ULL&&info(fleet,"B").data.memoryKiB==8388608ULL,"device capacities stay independent");
            const auto cached=read(metadata);
            std::this_thread::sleep_for(2200ms);
            check(read(metadata)==cached,"ordinary device discovery reuses metadata cache");
            fleet.select("B");fleet.refresh();fleet.enableGpuBandwidth("A",true);fleet.clear("A");
            std::this_thread::sleep_for(2500ms);
            check(fleet.samples().empty()&&!std::filesystem::exists(commands)&&!std::filesystem::exists(log),"startup/select/refresh/clear/GPU toggle issue no sampling or deployment commands");
            check(get(fleet,"A").paused&&!get(fleet,"A").samplingStarted&&get(fleet,"A").gpuBandwidthStatus=="等待开始采样","GPU waits for explicit sampling start");
            fleet.enableGpuBandwidth("A",false);
            fleet.pause("A",false);
            until([&]{return get(fleet,"A").sampleCount>=3;},"manual start begins only A");
            check(get(fleet,"A").samplingStarted&&!get(fleet,"B").samplingStarted&&get(fleet,"B").sampleCount==0&&read(commands).find("B ")==std::string::npos,"viewing B and starting A never starts B");
            fleet.pauseAll(false);
            until([&]{return get(fleet,"A").sampleCount>=3&&get(fleet,"B").sampleCount>=3;},"explicit Start All begins concurrent sampling");
            const auto a=get(fleet,"A"),b=get(fleet,"B");
            check(fleet.state().connected==2&&fleet.state().sampling==2,"aggregate live counts");
            check(a.history.size()==1&&a.sampleCount>=3,"bounded overview snapshot");
            check(a.history.back().health.memory.pss==102400&&b.history.back().health.memory.pss==204800,"memory isolation");
            check(a.history.back().fps&&b.history.back().fps,"both FPS streams available");
            check(b.history.back().hz && std::abs(*b.history.back().hz-60)<0.1 &&
                  *b.history.back().fps>0 && *b.history.back().fps<45,"wrapped --latency key reaches ADB; app FPS differs from display Hz");
            for (const auto* mode : {"frozen","header"}) {
                set("PREFNEKO_FAKE_LATENCY",mode);
                const auto before=get(fleet,"B").sampleCount;
                until([&]{return get(fleet,"B").sampleCount>=before+3;},"observe complete windows after latency input changes");
                const auto latest=get(fleet,"B").history.back();
                check(latest.hz && !latest.fps && latest.frames.frames==0,"no advancing presentations must not publish an FPS");
            }
            set("PREFNEKO_FAKE_LATENCY",nullptr);
            check(!a.gpuBandwidthEnabled&&!b.gpuBandwidthEnabled&&!std::filesystem::exists(log),"default off performs no GPU commands");
            const auto first=fleet.samples("A").front().monotonic;
            fleet.select("B");
            check(fleet.state().detail.selected=="B"&&fleet.state().detail.history.size()>=3,"detail switches only the view");
            fleet.select("A");fleet.select("B");fleet.select("A");
            check(fleet.samples("A").front().monotonic==first&&get(fleet,"B").sampleCount>=b.sampleCount,"selection preserves both histories");
            check(get(fleet,"A").averages.pss.value()==a.averages.pss.value(),"selection preserves averages");

            set("PREFNEKO_FAKE_DEVICES","ABC");fleet.refresh();
            until([&]{return get(fleet,"C").online;},"discover C while A/B are sampling");
            std::this_thread::sleep_for(1500ms);
            check(get(fleet,"C").paused&&!get(fleet,"C").samplingStarted&&get(fleet,"C").sampleCount==0&&read(commands).find("C ")==std::string::npos,"Start All never opts future hotplug into sampling");
            check(fleet.state().sampling==2&&fleet.state().pending==1,"active and not-started counts remain independent");

            set("PREFNEKO_FAKE_SHARED","1");fleet.refresh();
            until([&]{const auto sa=get(fleet,"A"),sb=get(fleet,"B");
                return sa.package=="com.test.shared"&&sb.package==sa.package&&!sa.history.empty()&&!sb.history.empty()&&
                    sa.history.back().package==sa.package&&sb.history.back().package==sb.package&&sa.history.back().fps&&sb.history.back().fps;
            },"same application can be monitored on both devices");
            check(get(fleet,"A").history.back().health.memory.pss==102400&&get(fleet,"B").history.back().health.memory.pss==204800,"same-package data remains serial-isolated");

            fleet.enableGpuBandwidth("A",true);
            until([&]{return get(fleet,"A").gpuBandwidth.has_value();},"GPU sampling on A");
            check(!get(fleet,"B").gpuBandwidthEnabled&&read(log).find("B GPU")==std::string::npos,"GPU opt-in is per device");
            fleet.enableGpuBandwidth("B",true);
            until([&]{return get(fleet,"B").gpuBandwidth.has_value();},"KGSL-only B samples concurrently with Mali A");
            check(get(fleet,"A").gpuBandwidth->readGBs==1&&get(fleet,"B").gpuBandwidth->readGBs==2,"GPU samples stay on their device");

            fleet.pause("A",true);
            const auto paused=get(fleet,"A").sampleCount,beforeB=get(fleet,"B").sampleCount;
            until([&]{return get(fleet,"B").sampleCount>=beforeB+2;},"B continues while A paused");
            check(get(fleet,"A").sampleCount==paused&&!get(fleet,"A").gpuBandwidth,"paused A rejects in-flight results");
            fleet.pause("A",false);
            until([&]{return get(fleet,"A").sampleCount>paused;},"independent resume");

            set("PREFNEKO_FAKE_DEVICES","A");fleet.refresh();
            until([&]{return !get(fleet,"B").online&&get(fleet,"B").error.find("离线")!=std::string::npos;},"disconnected B retained and marked offline");
            std::this_thread::sleep_for(2500ms);
            const auto offline=get(fleet,"B").sampleCount,live=get(fleet,"A").sampleCount;
            until([&]{return get(fleet,"A").sampleCount>=live+2;},"A continues during B disconnect");
            check(get(fleet,"B").sampleCount==offline&&offline>0,"offline history remains exportable");
            check(info(fleet,"B").data.gpu=="Test GPU B"&&!info(fleet,"B").loading,"offline metadata remains cached");
            set("PREFNEKO_FAKE_INFO_NEW","B");
            set("PREFNEKO_FAKE_DEVICES","AB");fleet.refresh();
            until([&]{return get(fleet,"B").online&&get(fleet,"B").sampleCount>offline;},"B reconnects into existing history");
            until([&]{return info(fleet,"B").data.android=="15"&&!info(fleet,"B").loading;},"reconnect updates metadata without altering manual sampling state");

            fleet.pauseAll(true);
            const auto pa=get(fleet,"A").sampleCount,pb=get(fleet,"B").sampleCount;
            set("PREFNEKO_FAKE_DEVICES","ABCD");set("PREFNEKO_FAKE_UNAUTHORIZED","D");fleet.refresh();
            until([&]{return fleet.state().devices.size()==4&&get(fleet,"C").online;},"discover new devices while globally paused");
            std::this_thread::sleep_for(1500ms);
            check(fleet.state().allPaused&&get(fleet,"C").sampleCount==0&&get(fleet,"C").paused,"new/idle device stays stopped until explicitly started");
            check(get(fleet,"A").sampleCount==pa&&get(fleet,"B").sampleCount==pb,"all paused streams frozen");
            check(!get(fleet,"D").online&&get(fleet,"D").sampleCount==0,"unauthorized devices do not sample");
            check(!info(fleet,"D").queried&&read(metadata).find("D ")==std::string::npos,"unauthorized devices issue no metadata queries");
            check(!get(fleet,"D").gpuBandwidthEnabled,"unauthorized device GPU defaults off");
            fleet.enableGpuBandwidth("D",true);
            check(get(fleet,"D").gpuBandwidthEnabled&&!get(fleet,"D").gpuBandwidth,"pending explicit GPU opt-in does not deploy before authorization");
            set("PREFNEKO_FAKE_UNAUTHORIZED",nullptr);fleet.refresh();
            until([&]{return get(fleet,"D").online;},"authorization creates a serial-pinned worker");
            check(get(fleet,"D").paused&&get(fleet,"D").sampleCount==0,"authorization respects global pause");
            check(get(fleet,"D").gpuBandwidthEnabled,"explicit GPU opt-in survives authorization");
            until([&]{return info(fleet,"D").queried&&info(fleet,"D").data.model=="Test D";},"authorization loads metadata while sampling remains stopped");
            fleet.enableGpuBandwidth("D",false);
            fleet.pauseAll(false);
            until([&]{return get(fleet,"A").sampleCount>pa&&get(fleet,"B").sampleCount>pb&&get(fleet,"C").sampleCount>0&&get(fleet,"D").sampleCount>0;},"resume all devices");
            check(!get(fleet,"C").gpuBandwidthEnabled&&!get(fleet,"D").gpuBandwidthEnabled,"new-device default / explicit off remains per device");

            fleet.pauseAll(true);
            const auto savedB=fleet.samples("B");
            const auto sessionA=get(fleet,"A").session;
            fleet.clear("A");
            check(get(fleet,"A").sampleCount==0&&get(fleet,"A").session==sessionA+1&&get(fleet,"A").samplingStarted&&get(fleet,"A").paused,"clear only A without changing started/paused state");
            check(fleet.samples("B").size()==savedB.size()&&fleet.samples("B").front().monotonic==savedB.front().monotonic,"clear preserves B");
            const auto all=fleet.samples();
            check(!all.empty()&&std::is_sorted(all.begin(),all.end(),[](const auto& l,const auto& r){return l.time<r.time;}),"merged export sorted by timestamp");
            for(const auto& sample:all) {
                check(sample.package=="com.test.shared"||sample.package=="com.test."+std::string(1,static_cast<char>(sample.serial[0]-'A'+'a')),"no cross-device contamination in exported history");
                if(sample.health.memory.pss)check(*sample.health.memory.pss==(sample.serial[0]-'A'+1)*102400,"exported metrics belong to their serial");
            }
            prefneko::exportCsv(csv,all);
            const auto text=read(csv);
            check(text.find("\"B\"")!=std::string::npos&&text.find("\"C\"")!=std::string::npos&&text.find("\"D\"")!=std::string::npos,"export contains every retained device");
            // A card exports its own full snapshot, not the selected detail or latest-only overview.
            const auto selectedBefore=fleet.state(false).detail.selected;
            const auto singleSnapshot=fleet.samples("B");
            fleet.select("D");
            prefneko::exportCsv(singleCsv,singleSnapshot);
            const auto singleText=read(singleCsv);
            check(singleSnapshot.size()==savedB.size()&&singleSnapshot.size()>1,"single-device export includes full retained history");
            check(singleText.find("\"B\"")!=std::string::npos&&singleText.find("\"A\"")==std::string::npos&&
                singleText.find("\"C\"")==std::string::npos&&singleText.find("\"D\"")==std::string::npos,"card export is serial-scoped despite another selected device");
            check(static_cast<std::size_t>(std::count(singleText.begin(),singleText.end(),'\n'))==singleSnapshot.size()+1,"single export contains one header and every retained row");
            check(get(fleet,"B").paused&&fleet.samples("B").size()==savedB.size(),"export preserves sampling state and history");
            fleet.select(selectedBefore);
            std::cout<<"PASS independent clear, scoped card snapshot and combined CSV export\n";

            // A global confirmation owns a frozen set, including offline records.
            std::vector<std::string> clearTargets;
            for(const auto& entry:fleet.state(false).devices)clearTargets.push_back(entry.device.serial);
            set("PREFNEKO_FAKE_DEVICES","ACDE");fleet.refresh();
            until([&]{return get(fleet,"E").online&&!get(fleet,"B").online;},"new hotplug and retained offline records before batch clear");
            check(!get(fleet,"E").samplingStarted&&get(fleet,"E").sampleCount==0,"new device still waits for explicit Start");
            fleet.pause("E",false);
            until([&]{return get(fleet,"E").sampleCount>=2;},"new device acquires independent records outside frozen scope");
            fleet.pause("E",true);
            const auto savedE=fleet.samples("E");
            const auto beforeClear=fleet.state(false);
            check(get(fleet,"B").sampleCount>0,"offline batch target really has records");
            clearTargets.push_back(clearTargets.front()); // Duplicate IDs clear only once.
            clearTargets.push_back("missing");
            fleet.clearDevices(clearTargets);
            for(const auto& entry:beforeClear.devices)if(entry.device.serial!="E"){
                const auto after=get(fleet,entry.device.serial);
                check(after.sampleCount==0&&after.session==entry.state.session+1,"batch clears each captured target exactly once");
                check(after.paused==entry.state.paused&&after.samplingStarted==entry.state.samplingStarted&&
                    after.gpuBandwidthEnabled==entry.state.gpuBandwidthEnabled,"batch clear preserves manual sampling and GPU switches");
                check(info(fleet,entry.device.serial).data.model=="Test "+entry.device.serial,"batch clear preserves device metadata");
            }
            check(fleet.samples("E").size()==savedE.size()&&fleet.samples("E").front().monotonic==savedE.front().monotonic,"later hotplug is never added to frozen clear scope");
            fleet.clearDevices({});fleet.clearDevices({"missing"});
            check(fleet.samples("E").size()==savedE.size(),"empty/unknown clear targets are harmless");
            set("PREFNEKO_FAKE_DEVICES","ABCDE");fleet.refresh();
            until([&]{return get(fleet,"B").online;},"batch-cleared offline device reconnects");
            std::cout<<"PASS frozen batch clear, offline records, duplicate IDs, hotplug exclusion and unchanged switches\n";

            // A failed refresh is bounded, preserves known facts and never auto-retries.
            set("PREFNEKO_FAKE_INFO_FAIL","C");fleet.refresh();
            until([&]{return !info(fleet,"C").loading&&!info(fleet,"C").error.empty();},"metadata read failure is reported");
            check(info(fleet,"C").data.model=="Test C","metadata failure preserves last known facts");
            until([&]{for(const auto& entry:fleet.state(false).devices)if(entry.info.loading)return false;return true;},"all metadata refreshes settle");
            const auto failedLog=read(metadata);
            std::this_thread::sleep_for(2200ms);
            check(read(metadata)==failedLog,"failed metadata query does not busy retry");
            set("PREFNEKO_FAKE_INFO_FAIL",nullptr);
            set("PREFNEKO_FAKE_INFO_SLOW","B");set("PREFNEKO_FAKE_INFO_NEW","B");
            fleet.refresh();
            const auto snapshotStart=Clock::now();
            fleet.state();
            check(Clock::now()-snapshotStart<200ms,"metadata IO never holds the fleet/UI snapshot lock");
            fleet.pauseAll(false);
            set("PREFNEKO_FAKE_SLOW","B");
            std::this_thread::sleep_for(400ms);
            const auto normal=get(fleet,"A").sampleCount,slow=get(fleet,"B").sampleCount;
            until([&]{return get(fleet,"A").sampleCount>=normal+2;},"a stalled ADB request on B cannot block A");
            check(get(fleet,"B").sampleCount<=slow+1,"slow test actually stalled B");
            check(info(fleet,"A").data.model=="Test A"&&!info(fleet,"A").loading,"slow B metadata does not block A metadata or sampling");
            // In-flight results must not resurrect a disconnected device or leave a spinner.
            set("PREFNEKO_FAKE_DEVICES","ACD");fleet.refresh();
            until([&]{for(const auto& entry:fleet.state(false).devices)if(entry.device.serial=="B")
                return entry.device.state=="offline"&&!entry.info.loading;return false;},"offline rejects in-flight metadata");
            check(info(fleet,"B").data.model=="Test B"&&info(fleet,"B").error.empty(),"offline retains cached metadata without stale errors");
            std::this_thread::sleep_for(5300ms); // Past the ADB deadline for the old read.
            check(!info(fleet,"B").loading&&info(fleet,"B").error.empty()&&info(fleet,"B").data.model=="Test B","late metadata timeout cannot overwrite offline cache");
            // Destructor must cancel all serial-specific workers and GPU helpers.
        }
        set("PREFNEKO_FAKE_DEVICES","AB");set("PREFNEKO_FAKE_SLOW",nullptr);set("PREFNEKO_FAKE_INFO_SLOW",nullptr);
        const auto oldCommands=std::filesystem::file_size(commands);
        {
            prefneko::MonitorFleet restarted;
            until([&]{return get(restarted,"A").online&&get(restarted,"B").online;},"restart discovers devices");
            std::this_thread::sleep_for(1500ms);
            check(restarted.state().pending==2&&restarted.samples().empty()&&std::filesystem::file_size(commands)==oldCommands,"restart always defaults to no sampling");
            set("PREFNEKO_FAKE_KGSL_FAULT","gap");
            restarted.enableGpuBandwidth("B",true);restarted.pause("B",false);
            until([&]{return get(restarted,"B").gpuBandwidthStatus.find("不连续")!=std::string::npos;},
                  "counter discontinuity is a missing window");
            check(!get(restarted,"B").gpuBandwidth,"gap is never zero");
            set("PREFNEKO_FAKE_KGSL_FAULT",nullptr);
            until([&]{return get(restarted,"B").gpuBandwidth.has_value();},"sampling resumes after a gap");
            set("PREFNEKO_FAKE_KGSL_FAULT","denied");
            until([&]{return get(restarted,"B").gpuBandwidthStatus.find("Permission denied")!=std::string::npos;},
                  "KGSL policy error reaches the monitor");
            check(!get(restarted,"B").gpuBandwidth,"KGSL failure is not a zero bandwidth sample");
        }
        std::filesystem::remove(log);std::filesystem::remove(csv);std::filesystem::remove(singleCsv);std::filesystem::remove(commands);std::filesystem::remove(metadata);
        std::cout<<"PASS fleet shutdown; elapsed "<<std::chrono::duration<double>(Clock::now()-start).count()<<"s\n";
        return 0;
    }catch(const std::exception& e){
        std::filesystem::remove(log);std::filesystem::remove(csv);std::filesystem::remove(singleCsv);std::filesystem::remove(commands);std::filesystem::remove(metadata);
        std::cerr<<"FAIL "<<e.what()<<'\n';return 1;
    }
}
