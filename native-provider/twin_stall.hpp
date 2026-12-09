#pragma once
#include <stdint.h>
#include <stddef.h>

// Read-only IORegistry payload. Fixed-width fields, Mach absolute ticks, USB frames in ms.
// Direction 0 is EP03 playback, direction 1 is EP83 capture.
constexpr char twinStallKey[]="UADUSBTwinStallSnapshot";
enum class StallPhase : uint64_t { idle, priming, playing, failed, draining };
enum class StallFault : uint64_t { none, submission, completion, packet, emptyCapture, startTimeout };
enum class StallCallback : unsigned { wrap, period, notification };
constexpr uint64_t noPacket=UINT64_MAX;

struct StallFailure {
    uint64_t epoch, tick, kind, direction, slot, frame, busFrame, packet;
    uint64_t transferStatus, packetStatus, requestedBytes, actualBytes, pending03, pending83;
};
struct StallPipe {
    uint64_t attempts, submitReturns, completions, lastCompletedFrame, lastCompletedTick;
    uint64_t pending, done, frame[8];
};
struct StallCall {
    uint64_t entered, returned, event, entryTick, returnTick;
};
struct StallRun {
    uint64_t epoch, rate, phase, head, workerVisits, lastWorkerTick;
    uint64_t pairsProcessed, lastPairSlot, lastPairFrame, samples, wrapDue, terminalStatus;
    StallPipe pipe[2];
    StallCall call[3];
    StallFailure first, latest;
};
struct TwinStallSnapshot {
    uint64_t version=2;
    StallRun live{}, beforeDrain{};
    StallFailure retainedFirst{};
    // Appended to the v1 payload. A selected frame is a scheduling decision;
    // transfer return values and completions are recorded by the pipe counters.
    struct { uint64_t epoch, refused, beforeDrain, afterDrain, selected, drainingSucceeded, priming; } recovery{};
    bool matchesSize(size_t size) const {
        return (version==1 && size==offsetof(TwinStallSnapshot,recovery)) ||
               (version==2 && size==sizeof(TwinStallSnapshot));
    }
    void begin(unsigned rate) {
        const auto epoch=live.epoch+1;
        live={}; live.epoch=epoch; live.rate=rate;
        live.phase=static_cast<uint64_t>(StallPhase::priming);
    }
    void attempt(unsigned d,unsigned slot,uint64_t frame) {
        auto& p=live.pipe[d];
        ++p.attempts; p.frame[slot]=frame;
        p.pending |= 1u<<slot; p.done &= ~(1u<<slot);
    }
    void submitted(unsigned d,unsigned slot,bool accepted) {
        auto& p=live.pipe[d];
        ++p.submitReturns;
        // Completion may have run before io() returned success.
        if (!accepted) p.pending &= ~(1u<<slot);
    }
    void complete(unsigned d,unsigned slot,uint64_t tick) {
        auto& p=live.pipe[d];
        ++p.completions; p.pending &= ~(1u<<slot); p.done |= 1u<<slot;
        p.lastCompletedFrame=p.frame[slot]; p.lastCompletedTick=tick;
    }
    void fault(StallFault kind,unsigned d,unsigned slot,uint64_t tick,uint64_t busFrame,
               uint64_t packet,int32_t status,int32_t packetStatus,unsigned requested,unsigned actual) {
        if (!live.epoch || live.phase==static_cast<uint64_t>(StallPhase::draining) ||
            live.phase==static_cast<uint64_t>(StallPhase::idle)) return;
        live.latest={live.epoch,tick,static_cast<uint64_t>(kind),d,slot,live.pipe[d].frame[slot],
                    busFrame,packet,static_cast<uint32_t>(status),static_cast<uint32_t>(packetStatus),
                    requested,actual,live.pipe[0].pending,live.pipe[1].pending};
        if (!live.first.kind) { live.first=live.latest; retainedFirst=live.first; }
    }
    void callback(StallCallback kind,unsigned event,bool enter,uint64_t tick) {
        auto& c=live.call[static_cast<unsigned>(kind)];
        if (enter) { ++c.entered; c.event=event; c.entryTick=tick; }
        else { ++c.returned; c.returnTick=tick; }
    }
    void drain() {
        if (live.phase==static_cast<uint64_t>(StallPhase::idle) ||
            live.phase==static_cast<uint64_t>(StallPhase::draining)) return;
        beforeDrain=live;
        live.phase=static_cast<uint64_t>(StallPhase::draining);
    }
};
