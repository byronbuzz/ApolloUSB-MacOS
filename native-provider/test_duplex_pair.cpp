// Exercise the production steady-state submission method without opening USB.
#include "twin_packets.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>
#include <functional>

enum Direction { playback, capture };
struct Transfer { Direction direction; unsigned slot; uint64_t frame; };
struct Buffer {
    unsigned char data[48];
    void *getBytesNoCopy() { return data; }
    unsigned getLength() const { return sizeof(data); }
};
struct Device {
    uint64_t frame = 706971;
    Device *getDevice() { return this; }
    uint64_t getFrameNumber() const { return frame; }
};
static void IOLockLock(void *) {}
static void IOLockUnlock(void *) {}
static constexpr unsigned kMillisecondScale=1000000, THREAD_UNINT=0, THREAD_TIMED_OUT=1;
static uint64_t testNowNs=0;
static void clock_interval_to_deadline(unsigned ms,unsigned scale,uint64_t *deadline) {
    *deadline=testNowNs+static_cast<uint64_t>(ms)*scale;
}
static int IOLockSleepDeadline(void *,void *,uint64_t,unsigned);
static void IOLog(const char *, ...) {}

class TwinDuplex {
public:
    static constexpr unsigned depth=8, ring=8192;
    struct Slot { bool pending=false,done=true; Buffer storage{}; Buffer *buffer=&storage; };
    struct DirectionSlots { Slot slots[depth]; } stream[2];
    Device device;
    Device *control=&device;
    void *state=this;
    Slot *lateWaitSlot=nullptr;
    std::function<int(Slot*,uint64_t)> wake;
    bool validTail=true, validLoneCapture=true;
    unsigned captureOnlySlot=depth;
    bool validPair(unsigned i,bool captureOnly=false) const {
        if (captureOnly) {
            assert(stream[capture].slots[i].done && !stream[playback].slots[i].done);
            return validLoneCapture;
        }
        assert(stream[capture].slots[i].done && stream[playback].slots[i].done);
        return validTail;
    }
    uint64_t busBefore=0,busAfter=0,selected=0;
    void recordLateDecision(uint64_t,uint64_t before,uint64_t after,uint64_t target,bool) {
        busBefore=before; busAfter=after; selected=target;
    }
    bool awaitOutstandingPairs(unsigned,uint64_t,bool);
    bool resumeLatePair(unsigned,uint64_t,uint64_t,bool);
    bool readyToRetire(unsigned) const;
    bool running=true;
    unsigned silentRefills=0, nominalHz=44100, ioError=0;
    uint64_t nextFrame[2]={706968,706968};
    std::deque<IOReturn> script;
    std::vector<Transfer> calls;

    bool submit(Direction d,unsigned index,IOReturn *failure=nullptr) {
        auto& slot=stream[d].slots[index];
        assert(!slot.pending && !script.empty());
        calls.push_back({d,index,nextFrame[d]++});
        IOReturn rc=script.front();
        script.pop_front();
        if (failure) *failure=rc;
        else if (rc) ioError=static_cast<unsigned>(rc);
        slot.done=false; slot.pending=!rc;
        return !rc;
    }
    bool submitPair(unsigned);
};
static int IOLockSleepDeadline(void *state,void *event,uint64_t deadline,unsigned) {
    auto& t=*static_cast<TwinDuplex*>(state);
    assert(t.lateWaitSlot==event && t.wake);
    return t.wake(t.lateWaitSlot,deadline);
}
#include "twin_duplex_pair.inc"

static void checkRebase() {
    TwinDuplex t;
    t.script={kIOReturnIsoTooOld,0,0};
    for (unsigned i=0;i<=t.depth;++i) {
        unsigned slot=i%t.depth;
        // The next real completion makes this slot eligible for retirement.
        t.stream[capture].slots[slot].pending=t.stream[playback].slots[slot].pending=false;
        auto& pcm=t.stream[playback].slots[slot].storage.data;
        memset(pcm,0x55,sizeof(pcm));
        if (i) { t.script.push_back(0); t.script.push_back(0); }
        assert(t.submitPair(slot) && t.script.empty() && !t.ioError);
        auto& in=t.calls[t.calls.size()-2]; auto& out=t.calls.back();
        assert(in.direction==capture && out.direction==playback && in.slot==slot && out.slot==slot);
        assert(in.frame==t.device.frame+twin_frame_lead+i && out.frame==in.frame);
        for (auto value:pcm) assert(value==(i<t.depth ? 0 : 0x55));
    }
    assert(t.calls.front().frame==706968 && t.calls.size()==1+2*(t.depth+1));
}

static void checkRefusals() {
    for (unsigned scenario=0;scenario<10;++scenario) {
        TwinDuplex t;
        t.script={kIOReturnIsoTooOld};
        switch (scenario) {
            case 0: t.stream[playback].slots[0].pending=true; break;
            case 1: t.silentRefills=2; break;
            case 2: t.running=false; break;
            case 3: ++t.nextFrame[playback]; break;
            case 4: t.device.frame+=1000; break;
            case 5: t.script={kIOReturnAborted}; break;
            case 6: t.script={kIOReturnIsoTooOld,kIOReturnAborted}; break;
            case 7: t.script={0,kIOReturnIsoTooOld};
                    t.wake=[](auto*,uint64_t){return THREAD_TIMED_OUT;}; break;
            case 8: t.script={kIOReturnIsoTooOld,0,kIOReturnAborted}; break;
            case 9: t.script={kIOReturnIsoTooOld,0,kIOReturnIsoTooOld}; break;
        }
        assert(!t.submitPair(0) && t.script.empty() && t.ioError);
        assert(t.calls.size()==(scenario>=8 ? 3u : scenario>=6 ? 2u : 1u));
        if (scenario==9) assert(t.selected==t.device.frame+twin_frame_lead);
        if (scenario>=7) assert(t.stream[capture].slots[0].pending && t.calls.back().direction==playback);
    }
}
// Deterministic replay of 0.5.4 epoch 4, without timing a host scheduler.
// The two final completions followed the rejection by 199 and 229 Mach ticks.
static void checkCapturedTail(bool reverse,bool crossFrame) {
    TwinDuplex t;
    constexpr unsigned refused=2, tail=1;
    constexpr uint64_t frame=973398;
    t.nextFrame[capture]=t.nextFrame[playback]=t.device.frame=frame;
    auto& in=t.stream[capture].slots[tail];
    auto& out=t.stream[playback].slots[tail];
    in.pending=out.pending=true;
    t.script={kIOReturnIsoTooOld,0,0};
    memset(t.stream[playback].slots[refused].storage.data,0x55,sizeof(Buffer::data));
    unsigned events=0;
    constexpr uint64_t rejectionTick=23490781949;
    constexpr uint64_t completionTick[]={23490782148,23490782178};
    testNowNs=rejectionTick*125/3;
    const uint64_t expectedDeadline=testNowNs+169000000;
    t.wake=[&](auto *waiting,uint64_t deadline) {
        assert(deadline==expectedDeadline && t.calls.size()==1 && events<2);
        assert(waiting==(!events || reverse ? &out : &in));
        bool captureReturns=(events==0) ? reverse : !reverse;
        auto& returned=captureReturns ? in : out;
        assert(returned.pending);
        returned.pending=false; returned.done=true;
        testNowNs=completionTick[events++]*125/3;
        assert(testNowNs<deadline);
        if (crossFrame) t.device.frame=frame+1;
        return 0;
    };
    assert(t.submitPair(refused) && t.script.empty() && !t.ioError);
    assert(events==2 && testNowNs==completionTick[1]*125/3 && !t.lateWaitSlot && in.done && out.done);
    assert(t.calls[0].frame==frame && t.calls[0].direction==capture);
    uint64_t first=t.device.frame+twin_frame_lead;
    for (unsigned n=0;n<=t.depth;++n) {
        unsigned slot=(refused+n)%t.depth;
        if (n) {
            for (auto& pipe:t.stream) {
                auto& old=pipe.slots[slot]; old.pending=false; old.done=true;
                memset(old.storage.data,0x55,sizeof(old.storage.data));
            }
            t.script={0,0};
            assert(t.submitPair(slot) && t.script.empty());
        }
        const auto& a=t.calls[1+2*n]; const auto& b=t.calls[2+2*n];
        assert(a.slot==slot && b.slot==slot && a.direction==capture && b.direction==playback);
        assert(a.frame==first+n && b.frame==a.frame);
        for (auto value:t.stream[playback].slots[slot].storage.data) assert(value==(n<t.depth?0:0x55));
    }
}

enum class TailFailure { timeout, stop, invalidCompletion, outsideRing };
static void checkTailFailure(TailFailure cause) {
    TwinDuplex t;
    t.script={kIOReturnIsoTooOld};
    auto& in=t.stream[capture].slots[1];
    auto& out=t.stream[playback].slots[1];
    in.pending=true; out.done=true;
    t.wake=[&](auto *slot,uint64_t) {
        assert(slot==&in);
        if (cause==TailFailure::timeout) return THREAD_TIMED_OUT;
        if (cause==TailFailure::stop) t.running=false;
        else { in.pending=false; in.done=true; }
        if (cause==TailFailure::invalidCompletion) t.validTail=false;
        if (cause==TailFailure::outsideRing) t.device.frame+=200;
        return 0u;
    };
    assert(!t.submitPair(2) && t.ioError && t.calls.size()==1 && !t.lateWaitSlot);
    assert(in.pending==(cause==TailFailure::timeout || cause==TailFailure::stop));
}
// 0.5.5 saved the pending masks and the final completion on each pipe.
// Earlier completion order was not sampled. Deliver those four completions
// out of order while the worker sleeps, including one pair finishing early.
static void checkThreeSlots(bool busAlreadyAdvanced) {
    TwinDuplex t;
    constexpr uint64_t frame=657783;
    constexpr uint64_t refusedTick=15905134816;
    constexpr uint64_t outTick=15905154841, inTick=15905154912;
    t.device.frame=busAlreadyAdvanced ? frame : frame-1;
    t.nextFrame[capture]=t.nextFrame[playback]=frame;
    for (auto& pipe:t.stream) {
        for (unsigned i=4;i<=6;++i) {
            pipe.slots[i].pending=true;
            pipe.slots[i].done=false;
            memset(pipe.slots[i].storage.data,0x5a,sizeof(Buffer::data));
        }
    }
    testNowNs=refusedTick*125/3;
    const uint64_t deadline=testNowNs+169000000;
    unsigned wakes=0;
    auto complete=[&](Direction dir,unsigned slot) {
        auto& s=t.stream[dir].slots[slot];
        assert(s.pending);
        s.pending=false; s.done=true;
    };
    t.wake=[&](auto *waiting,uint64_t due) {
        assert(due==deadline && t.calls.size()==1);
        if (wakes==0) {
            assert(waiting==&t.stream[playback].slots[4]);
            complete(capture,5); complete(playback,5);
            complete(capture,4); complete(playback,4);
        } else if (wakes==1) {
            assert(waiting==&t.stream[playback].slots[6]);
            testNowNs=outTick*125/3; complete(playback,6);
        } else {
            assert(waiting==&t.stream[capture].slots[6] && wakes==2);
            testNowNs=inTick*125/3; complete(capture,6);
            if (busAlreadyAdvanced) ++t.device.frame;
        }
        ++wakes;
        return 0;
    };
    t.script={kIOReturnIsoTooOld,0,0};
    assert(t.submitPair(7) && !t.ioError && t.script.empty());
    assert(wakes==3 && t.calls.size()==3 && !t.lateWaitSlot);
    assert(t.calls[0].direction==capture && t.calls[0].slot==7 && t.calls[0].frame==frame);
    const uint64_t first=(busAlreadyAdvanced ? frame+1 : frame)+twin_frame_lead;
    assert(t.busBefore==(busAlreadyAdvanced ? frame : frame-1));
    assert(t.busAfter==t.device.frame && t.selected==first);
    assert(t.calls[1].direction==capture && t.calls[2].direction==playback);
    assert(t.calls[1].slot==7 && t.calls[2].slot==7 && t.calls[1].frame==first && t.calls[2].frame==first);
    for (auto& pipe:t.stream) for (unsigned i=4;i<=6;++i) {
        assert(pipe.slots[i].done && !pipe.slots[i].pending);
        for (auto v:pipe.slots[i].storage.data) assert(v==0x5a);
    }
}
// Every other slot can still be owned, including on either side of index zero.
static void checkFullQueue(bool stopDuringDrain) {
    TwinDuplex t;
    constexpr unsigned refused=3;
    for (auto& pipe:t.stream) for (unsigned i=0;i<t.depth;++i) {
        auto& slot=pipe.slots[i];
        slot.pending=i!=refused; slot.done=!slot.pending;
    }
    unsigned wakes=0;
    uint64_t sharedDeadline=0;
    t.wake=[&](auto *slot,uint64_t deadline) {
        if (!wakes) sharedDeadline=deadline;
        assert(deadline==sharedDeadline && t.calls.size()==1);
        ++wakes;
        if (stopDuringDrain && wakes==5) t.running=false;
        else { slot->pending=false; slot->done=true; }
        return 0;
    };
    t.script={kIOReturnIsoTooOld};
    if (!stopDuringDrain) { t.script.push_back(0); t.script.push_back(0); }
    assert(t.submitPair(refused)==!stopDuringDrain);
    assert(t.script.empty() && !t.lateWaitSlot && wakes==(stopDuringDrain ? 5u : 14u));
    if (stopDuringDrain) {
        assert(t.calls.size()==1 && !t.selected && t.ioError);
        assert(t.stream[playback].slots[6].pending && t.stream[capture].slots[6].pending);
    } else assert(t.calls.size()==3 && t.selected && !t.ioError);
}
// Epoch 5 on 0.5.7: OUT refused after IN acceptance at slot 4. Only
// the final completion tick on each pipe survived. Exercise both early
// callback orders without assigning an observed order to the missing ones.
enum class LoneCaptureCase { recovered, early, badCapture, stopped, expired };
static void checkAcceptedCapture(LoneCaptureCase scenario) {
    TwinDuplex t;
    constexpr uint64_t frame=6769128, refusedTick=162588329611;
    constexpr unsigned index=4;
    t.nextFrame[capture]=t.nextFrame[playback]=frame;
    t.device.frame=frame-1;
    for (unsigned i=0;i<t.depth;++i) {
        auto& in=t.stream[capture].slots[i];
        auto& out=t.stream[playback].slots[i];
        in.pending=i!=index; in.done=!in.pending;
        out.pending=(0x0c & (1u<<i))!=0; out.done=!out.pending;
        memset(in.storage.data,i+1,sizeof(Buffer::data));
    }
    t.validLoneCapture=scenario!=LoneCaptureCase::badCapture;
    testNowNs=refusedTick*125/3;
    const uint64_t deadline=testNowNs+169000000;
    auto complete=[&](Direction d,unsigned i) {
        auto& s=t.stream[d].slots[i];
        assert(s.pending && !s.done);
        s.pending=false; s.done=true;
    };
    t.wake=[&](auto *slot,uint64_t until) {
        assert(until==deadline && t.calls.size()==2);
        assert(!t.stream[playback].slots[index].pending && !t.stream[playback].slots[index].done);
        if(scenario==LoneCaptureCase::early && t.stream[capture].slots[index].pending)
            complete(capture,index);
        if(slot==&t.stream[capture].slots[index]) {
            if(scenario==LoneCaptureCase::stopped) { t.running=false; return 0u; }
            if(scenario==LoneCaptureCase::expired) return THREAD_TIMED_OUT;
            testNowNs=162588374976ull*125/3;
            t.device.frame=frame+1;
        } else if(slot==&t.stream[playback].slots[3]) {
            testNowNs=162588350710ull*125/3;
        }
        assert(slot->pending); slot->pending=false; slot->done=true;
        return 0u;
    };
    t.script={0,kIOReturnIsoTooOld};
    bool recovered=t.submitPair(index);
    assert(t.calls.size()==2 && t.calls[0].direction==capture && t.calls[1].direction==playback);
    assert(t.calls[0].frame==frame && t.calls[1].frame==frame && t.script.empty());
    assert(!t.stream[playback].slots[index].done && !t.lateWaitSlot);
    if(scenario!=LoneCaptureCase::recovered && scenario!=LoneCaptureCase::early) {
        assert(!recovered && t.ioError && !t.readyToRetire(index));
        assert(t.stream[capture].slots[index].pending==(scenario!=LoneCaptureCase::badCapture));
        return;
    }
    assert(recovered && !t.ioError && t.silentRefills==t.depth);
    const uint64_t first=(scenario==LoneCaptureCase::early ? frame : frame+1)+twin_frame_lead;
    assert(t.selected==first);
    for(unsigned n=0;n<=t.depth;++n) {
        const unsigned i=(index+1+n)%t.depth;
        assert(t.readyToRetire(i));
        auto& in=t.stream[capture].slots[i];
        if(n<t.depth) for(auto value:in.storage.data) assert(value==i+1);
        auto& pcm=t.stream[playback].slots[i].storage.data;
        memset(pcm,0x55,sizeof(pcm));
        t.script={0,0};
        assert(t.submitPair(i));
        const auto& a=t.calls[2+2*n]; const auto& b=t.calls[3+2*n];
        assert(a.direction==capture && b.direction==playback && a.slot==i && b.slot==i);
        assert(a.frame==first+n && b.frame==first+n);
        assert(!t.readyToRetire(i));
        for(auto value:pcm) assert(value==(n<t.depth ? 0 : 0x55));
        complete(capture,i); complete(playback,i);
    }
    assert(t.captureOnlySlot==t.depth && !t.ioError && !t.silentRefills);
}
int main() {
    for(auto s:{LoneCaptureCase::recovered,LoneCaptureCase::early,LoneCaptureCase::badCapture,
                LoneCaptureCase::stopped,LoneCaptureCase::expired}) checkAcceptedCapture(s);
    std::puts("Replayed OUT refusal at 6769128: original IN retained in ring order, paired restart and silent priming verified.");
    checkThreeSlots(false);
    checkFullQueue(false);
    checkFullQueue(true);
    checkThreeSlots(true);
    checkRebase();
    checkRefusals();
    checkCapturedTail(false,false);
    checkCapturedTail(true,true);
    for (auto cause:{TailFailure::timeout,TailFailure::stop,TailFailure::invalidCompletion,TailFailure::outsideRing})
        checkTailFailure(cause);
    std::puts("Replayed frame 973398, slot 2 rejection, pending slot 1 OUT/IN at +199/+229 ticks; resumed at frame 973414. Reverse completion, cancellation, timeout, invalid completion and expired ring also passed.");
    std::puts("Replayed 657783 at bus 657782 with pending mask 0x70 on both endpoints; shared deadline, out-of-order completions and single rearm verified.");
    std::puts("Verified paired late-frame rearm, silent priming, refusal and half-pair ownership");
}
