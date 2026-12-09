#include "twin_stall.hpp"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main() {
    TwinStallSnapshot s;
    assert(s.matchesSize(sizeof(s)) && !s.matchesSize(sizeof(s)-1));
    auto old=s; old.version=1;
    assert(old.matchesSize(offsetof(TwinStallSnapshot,recovery)) && !old.matchesSize(sizeof(s)));
    s.begin(44100);
    s.attempt(0,3,900); s.attempt(1,3,900);
    s.complete(0,3,12); s.submitted(0,3,true); s.submitted(1,3,true);
    assert(!s.live.pipe[0].pending && s.live.pipe[0].done==8);
    assert(s.live.pipe[1].pending==8 && !s.live.pipe[1].done);
    s.callback(StallCallback::wrap,0x6c,true,13);
    assert(s.live.call[0].entered==1 && !s.live.call[0].returned);
    s.complete(1,3,14);
    s.fault(StallFault::packet,1,3,14,0,6,0,0x1234,480,17);
    const auto first=s.live.first;
    assert(first.epoch==1 && first.frame==900 && first.packet==6 && first.packetStatus==0x1234 &&
           !first.transferStatus && first.requestedBytes==480 && first.actualBytes==17);
    s.callback(StallCallback::wrap,0x6c,false,16);
    s.attempt(1,3,908); s.submitted(1,3,false);
    s.fault(StallFault::submission,1,3,17,909,noPacket,0x5678,0,0,0);
    assert(!s.live.pipe[1].pending && !s.live.pipe[1].done && s.live.pipe[1].submitReturns==2);
    assert(s.live.latest.busFrame==909 && s.live.latest.frame==908 && s.live.latest.transferStatus==0x5678);
    s.drain();
    s.fault(StallFault::completion,0,3,18,0,noPacket,0x9999,0,0,0);
    assert(s.beforeDrain.latest.tick==17 && s.live.latest.tick==17);
    s.drain(); s.begin(44100);
    assert(s.live.epoch==2 && !s.live.first.kind && !s.live.pipe[0].pending);
    assert(s.beforeDrain.call[0].returnTick==16 && !memcmp(&s.retainedFirst,&first,sizeof(first)));
    TwinStallSnapshot readback;
    memcpy(&readback,&s,sizeof(s));
    assert(readback.beforeDrain.pipe[0].lastCompletedTick==12 && readback.retainedFirst.actualBytes==17);
    puts("Twin stall snapshot: early and missing completion, refused submit, blocked callback, first and latest failure, drain and reopen passed");
}
