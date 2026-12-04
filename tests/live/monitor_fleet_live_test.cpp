// Opt-in integration test. Uses the real authorized devices returned by ADB.
#include "monitor_fleet.hpp"
#include "adb_win.hpp"
#include <iostream>
#include <stdexcept>

using namespace std::chrono_literals;
int main(){
    try{
        const auto devices=prefneko::parseDevices(Adb().run({"devices","-l"},{}).text);
        std::vector<std::string> serials;
        for(const auto& d:devices)if(d.state=="device")serials.push_back(d.serial);
        if(serials.empty())throw std::runtime_error("No authorized online devices");
        prefneko::MonitorFleet fleet;
        const auto discoveryDeadline=prefneko::Clock::now()+12s;
        while(fleet.state().connected<serials.size()){
            if(prefneko::Clock::now()>discoveryDeadline)throw std::runtime_error("Could not discover devices");
            std::this_thread::sleep_for(100ms);
        }
        std::this_thread::sleep_for(2500ms);
        const auto idle=fleet.state();
        if(idle.pending!=serials.size()||idle.sampling||!fleet.samples().empty())
            throw std::runtime_error("Real devices must stay idle before Start");
        for(const auto& entry:idle.devices)
            if(entry.state.samplingStarted||!entry.state.paused||!entry.state.package.empty())
                throw std::runtime_error("Foreground must not be probed before Start");
        const auto infoDeadline=prefneko::Clock::now()+12s;
        for(;;){
            bool ready=true;
            for(const auto& entry:fleet.state(false).devices)if(entry.device.state=="device")
                ready=ready&&entry.info.queried&&!entry.info.loading;
            if(ready)break;
            if(prefneko::Clock::now()>infoDeadline)throw std::runtime_error("Real device metadata read did not finish");
            std::this_thread::sleep_for(100ms);
        }
        for(const auto& entry:fleet.state(false).devices)if(entry.device.state=="device"){
            const auto& i=entry.info.data;
            if(!i.available()||i.model.empty()||i.android.empty())
                throw std::runtime_error("Real device basic metadata missing");
            if(entry.state.samplingStarted||entry.state.gpuBandwidthEnabled||entry.state.sampleCount||!entry.state.package.empty())
                throw std::runtime_error("Metadata must not start performance, foreground or GPU counter sampling");
            std::cout<<entry.device.serial<<" | "<<i.manufacturer<<" "<<i.model<<" | Android "<<i.android
                     <<" | SoC "<<i.soc<<" | GPU renderer "<<i.gpu;
            if(i.memoryKiB)std::cout<<" | MemTotal "<<*i.memoryKiB/1048576.0<<" GiB";
            if(i.physicalSize)std::cout<<" | "<<i.physicalSize->width<<"x"<<i.physicalSize->height;
            std::cout<<'\n';
        }
        std::cout<<"PASS static metadata with default idle on real devices before explicit Start\n";
        fleet.pauseAll(false);
        const auto deadline=prefneko::Clock::now()+25s;
        for(;;){
            auto state=fleet.state();
            bool ready=true;
            for(const auto& serial:serials){
                bool found=false;
                for(const auto& entry:state.devices)if(entry.device.serial==serial)
                    found=entry.state.online&&entry.state.sampleCount>=3;
                ready=ready&&found;
            }
            if(ready)break;
            if(prefneko::Clock::now()>deadline)throw std::runtime_error("Not all real devices produced samples");
            std::this_thread::sleep_for(200ms);
        }
        fleet.pauseAll(true);
        const auto all=fleet.samples();
        for(const auto& serial:serials){
            fleet.select(serial);
            const auto state=fleet.state().detail;
            if(!state.paused||state.history.empty()||state.selected!=serial||state.gpuBandwidthEnabled)
                throw std::runtime_error("Device selection / independent history / default GPU off");
            for(const auto& sample:state.history)if(sample.serial!=serial)throw std::runtime_error("Mixed device histories");
            const auto& s=state.history.back();
            std::cout<<serial<<" | "<<state.sampleCount<<" records | package "<<state.package;
            if(s.fps)std::cout<<" | FPS "<<*s.fps;
            if(s.health.memory.pss)std::cout<<" | PSS "<<*s.health.memory.pss/1024.0<<" MiB";
            std::cout<<'\n';
        }
        std::this_thread::sleep_for(1500ms);
        if(fleet.samples().size()!=all.size())throw std::runtime_error("Global pause did not freeze every stream");
        fleet.pauseAll(false);
        const auto resumed=prefneko::Clock::now()+8s;
        while(fleet.samples().size()<all.size()+serials.size()){
            if(prefneko::Clock::now()>resumed)throw std::runtime_error("Global resume did not resume samples");
            std::this_thread::sleep_for(100ms);
        }
        std::cout<<"PASS real fleet: "<<serials.size()<<" device(s), default idle, explicit Start, view switching, retained history, global pause/resume, default GPU off\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
