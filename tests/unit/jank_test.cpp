#include "metrics.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace perf;
constexpr Tick ms = 1'000'000, second = 1'000'000'000;
void check(bool pass, const char* message) { if (!pass) throw std::runtime_error(message); }
Latency seed(Tick a = 16*ms, Tick b = 16*ms, Tick c = 16*ms) {
    return {16*ms, {second, second+a, second+a+b, second+a+b+c}};
}
void classification(Tick a, Tick b, Tick c, Tick current, int expected, const char* message) {
    Frames f;
    auto sample = seed(a,b,c);
    check(f.ingest(sample) && f.takeJanks().empty() && f.jankReady(), "seed excludes historical events");
    sample.presents.push_back(sample.presents.back()+current);
    check(f.ingest(sample), "continuous history");
    const auto events = f.takeJanks();
    const int actual = events.empty() ? 0 : events[0].big ? 2 : 1;
    check(events.size() <= 1 && actual == expected, message);
}
}
int main() {
    try {
        classification(16*ms,16*ms,16*ms,84*ms,1,"ordinary Jank");
        classification(16*ms,16*ms,16*ms,83'333'333,0,"below exact 24fps threshold");
        classification(16*ms,16*ms,16*ms,83'333'334,1,"one ns above exact 24fps threshold");
        classification(16*ms,16*ms,16*ms,125*ms,1,"125ms is Jank but not BigJank");
        classification(16*ms,16*ms,16*ms,125*ms+1,2,"strict BigJank boundary");
        classification(60*ms,60*ms,60*ms,120*ms,0,"exactly twice previous average is not Jank");
        classification(60*ms,60*ms,60*ms,120*ms+1,1,"one ns above twice previous average");
        classification(80*ms,80*ms,80*ms,160*ms,0,"BigJank also needs relative condition");
        classification(80*ms,80*ms,80*ms,160*ms+1,2,"BigJank both conditions");
        classification(100*ms,100*ms,100*ms,100*ms,0,"stable low FPS is not Jank");
        classification(50*ms,50*ms,50*ms,90*ms,0,"absolute threshold alone is insufficient");
        classification(10*ms,10*ms,10*ms,25*ms,0,"relative threshold alone is insufficient");
        classification(30*ms,60*ms,90*ms,120*ms,0,"average uses all three preceding intervals");
        classification(30*ms,60*ms,90*ms,120*ms+1,1,"uneven preceding intervals");
        classification(200*ms,10*ms,10*ms,126*ms,0,"prior slow frame participates in baseline");
        classification(30*ms,30*ms,30*ms,90*ms,1,"current frame excluded from its own baseline");

        Frames f;
        auto sample = seed(30*ms,30*ms,30*ms);
        f.ingest(sample);
        sample.presents.push_back(sample.presents.back()+200*ms);
        f.ingest(sample);
        auto events = f.takeJanks();
        check(events.size()==1 && events[0].big, "BigJank emits one inclusive Jank event");
        f.take();
        check(f.ingest(sample) && f.takeJanks().empty(), "overlapping polls cannot repeat events");
        sample.presents.push_back(sample.presents.back()+150*ms);
        f.ingest(sample);
        check(f.takeJanks().empty(), "preceding three intervals survive report boundary");
        sample.presents.push_back(sample.presents.back()+300*ms);
        f.ingest(sample);
        check(f.takeJanks().size()==1, "baseline advances after every frame, including slow ones");

        auto newHistory = seed();
        for(auto& t:newHistory.presents)t+=10*second;
        check(!f.ingest(newHistory) && f.takeJanks().empty(), "missing history is not a stall");
        newHistory.presents.push_back(newHistory.presents.back()+90*ms);
        check(f.ingest(newHistory) && f.takeJanks().size()==1, "classification resumes after rebaseline");
        check(!f.ingest({16*ms,{}}) && !f.jankReady(), "empty history clears baseline");

        Frames warm;
        Latency few{16*ms,{second,second+30*ms}};
        warm.ingest(few);
        check(!warm.jankReady(), "two timestamps provide only one previous interval");
        for(int i=0;i<2;++i){few.presents.push_back(few.presents.back()+90*ms);warm.ingest(few);}
        check(warm.takeJanks().empty() && warm.jankReady(), "warmup cannot fabricate Jank");

        JankWindow rolling;
        rolling.add(second,false);
        rolling.add(2*second,true);
        auto count=rolling.counts(3*second);
        check(count.jank==2 && count.bigJank==1, "BigJank included, short session not extrapolated");
        rolling.add(2*second,true);
        check(rolling.counts(3*second).jank==2,"duplicate event rejected");
        check(rolling.counts(601*second-1).jank==2,"inside 600 second boundary");
        count=rolling.counts(601*second);
        check(count.jank==1 && count.bigJank==1,"exactly 600 seconds old expires");
        count=rolling.counts(602*second);
        check(count.jank==0 && count.bigJank==0,"idle time expires both counters");
        for(Tick i=603;i<1803;++i){rolling.add(i*second,i%3==0);count=rolling.counts(i*second);}
        check(count.jank==600 && count.bigJank==200,"rolling counts not lifetime totals");
        rolling={};
        check(rolling.counts(1804*second).jank==0,"new session reset");
        std::cout << "PASS: dual conditions, strict boundaries, previous-3 history, warmup, dedup, resets, 10min expiry\n";
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
