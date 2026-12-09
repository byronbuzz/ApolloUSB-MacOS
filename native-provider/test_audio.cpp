#include "twin_audio.hpp"
#include "twin_packets.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct MailboxTest {
    unsigned written=11, acknowledged=11;
    unsigned groups[3][32]{}, count=0, commits=0;
    int bad=-1;
};
static int transfer(void *ctx,uint8_t type,uint8_t cmd,uint16_t addr,uint16_t index,void *data,unsigned n)
{
    auto& m=*static_cast<MailboxTest *>(ctx);
    assert(!index);
    if (addr==m.bad) return -1;
    if (type==0xc1 && cmd==4 && n==4) {
        assert(addr==0x602 || addr==0x603);
        memcpy(data,addr==0x602 ? &m.written : &m.acknowledged,n);
    } else if (type==0x41 && cmd==3 && addr==0x602) {
        assert(n==4); memcpy(&m.written,data,4); ++m.commits;
    } else {
        assert(type==0x41 && cmd==3);
        unsigned g=addr==0x62d ? 0 : (addr==0x64f ? 1 : 2);
        assert((g!=2 || addr==0x670) && n==(g==2 ? 48 : 128));
        memcpy(m.groups[g],data,n); ++m.count;
    }
    return (int)n;
}
static int readback(void *ctx,uint8_t type,uint8_t cmd,uint16_t value,uint16_t index,void *out,unsigned bytes)
{
    assert(type==0xc1 && cmd==0x10 && !value && !index && bytes==160);
    memcpy(out,ctx,bytes); return (int)bytes;
}
struct DescriptorFixture {
    unsigned clockReads=0;
    bool shortClock=false, unknownName=false;
};
static int descriptors(void *ctx,uint8_t type,uint8_t cmd,uint16_t value,uint16_t,
                       void *dst,unsigned capacity)
{
    auto& f=*static_cast<DescriptorFixture *>(ctx);
    if (type==0xc1 && cmd==6) {
        unsigned status[]={0x2a2b4b4a,2,48000,1,1,1,0,0,0};
        assert(capacity==sizeof(status)); memcpy(dst,status,capacity); return capacity;
    }
    if (type==0xc1 && cmd==8) {
        struct { unsigned magic; UAD2ClockSourceInfo entry; } r{0x3b3c4b4a,{0,12,"Internal"}};
        ++f.clockReads; assert(capacity==sizeof(r));
        memcpy(dst,&r,capacity); return f.shortClock ? 12 : static_cast<int>(capacity);
    }
    if (type!=0x80 || cmd!=6) return -1;
    auto *out=static_cast<unsigned char *>(dst);
    if (value==0x300) {
        const unsigned char lang[]={4,3,9,4}; memcpy(out,lang,4); return 4;
    }
    const char *name=(value==0x310) ? "MON L" : (f.unknownName ? "unknown" : "S/PDIF L");
    unsigned bytes=2+2*static_cast<unsigned>(strlen(name));
    assert(bytes<=capacity); memset(out,0,bytes);
    out[0]=bytes; out[1]=3;
    for (unsigned i=0;name[i];++i) out[2+i*2]=name[i];
    return bytes;
}
static void checkDescriptors()
{
    unsigned char cfg[]={
        9,2,114,0,4,1,0,0,0,
        9,4,1,0,1,1,1,32,6, 8,0x24,0x0a,0x80,3,3,0,7,
        9,4,2,1,1,1,2,32,0, 16,0x24,1,2,0,1,1,0,0,0,1,0,0,0,0,16,
        6,0x24,2,1,4,24, 7,5,3,5,0,4,1, 6,0x30,0,0,0,4,
        9,4,3,1,1,1,2,32,0, 16,0x24,1,5,0,1,1,0,0,0,1,0,0,0,0,17,
        6,0x24,2,1,4,24, 7,5,0x83,0x25,0,4,1, 6,0x30,2,0,0xf0,8
    };
    static_assert(sizeof(cfg)==114);
    TwinAudioCatalog catalog{}; DescriptorFixture f{};
    auto read=[&]() { return catalog.read(descriptors,&f,cfg,sizeof(cfg),1234); };
    assert(!read() && catalog.hwid==1234 && catalog.formats[capture].intervalBytes==2288);
    assert(catalog.streamClockIndex==0x8001);
    cfg[23]=1; // read-only frequency control
    assert(!read() && !catalog.streamClockIndex);
    cfg[23]=3;
    assert(catalog.channel(playback,0)->id==0x901 && catalog.channel(capture,0)->id==0x501);
    assert(!catalog.channel(capture,1) && !catalog.channel(2,0));
    f.shortClock=true; assert(read()<0 && !catalog.hwid); f.shortClock=false;
    f.unknownName=true; assert(read()<0 && !catalog.hwid); f.unknownName=false;
    cfg[104]=5; // capture endpoint loses implicit-feedback usage
    assert(read()<0 && !catalog.hwid);
    cfg[9]=0; assert(read()<0 && !catalog.hwid);
}
struct StreamClockFixture {
    unsigned hz, calls=0;
    int writeBytes=4, readBytes=4;
    unsigned readback=0;
};
static int streamClockTransfer(void *ctx,uint8_t type,uint8_t request,uint16_t value,uint16_t index,
                               void *data,unsigned bytes)
{
    auto& f=*static_cast<StreamClockFixture *>(ctx);
    assert(request==1 && value==0x0100 && index==0x8001 && bytes==4);
    auto& hz=*static_cast<uint32_t *>(data);
    if (!f.calls++) {
        assert(type==0x21 && hz==f.hz);
        return f.writeBytes;
    }
    assert(f.calls==2 && type==0xa1);
    hz=f.readback ? f.readback : f.hz;
    return f.readBytes;
}
static void checkStreamClock()
{
    for (unsigned code=1;code<=6;++code) {
        StreamClockFixture f{twin_nominal_hz(code)};
        assert(!twin_set_stream_frequency(streamClockTransfer,&f,0x8001,f.hz) && f.calls==2);
    }
    StreamClockFixture f{48000};
    assert(twin_set_stream_frequency(streamClockTransfer,&f,0,f.hz)<0 && !f.calls);
    f.writeBytes=2;
    assert(twin_set_stream_frequency(streamClockTransfer,&f,0x8001,f.hz)<0 && f.calls==1);
    f={48000}; f.readBytes=2;
    assert(twin_set_stream_frequency(streamClockTransfer,&f,0x8001,f.hz)<0 && f.calls==2);
    f={48000}; f.readback=47900;
    assert(!twin_set_stream_frequency(streamClockTransfer,&f,0x8001,f.hz) && f.calls==2);
    f={48000}; f.readback=47899;
    assert(twin_set_stream_frequency(streamClockTransfer,&f,0x8001,f.hz)<0 && f.calls==2);
}
struct BootClock {
    int rateResult = 0, sourceResult = 0;
    unsigned rateWrites = 0, sourceWrites = 0, reads = 0, settleOn = 2;
    unsigned initialRate = 10, measured = 48000, requestedSource = 12;
};
static int bootTransfer(void *ctx,uint8_t type,uint8_t cmd,uint16_t value,uint16_t index,void *out,unsigned n)
{
    auto& f = *static_cast<BootClock *>(ctx);
    assert(index == 0);
    if (type == 0xc1 && cmd == 6) {
        assert(n == 36);
        ++f.reads;
        unsigned rate = f.reads==1 ? f.initialRate : (f.reads>=f.settleOn ? 2u : 10u);
        unsigned words[] = {0x2a2b4b4a,rate,f.measured,3,22,10,0,0,0};
        memcpy(out,words,n);
        return n;
    }
    assert(type == 0x41 && !n && !out);
    if (cmd == 5 && value == 2) { assert(f.reads==1 && !f.sourceWrites); ++f.rateWrites; return f.rateResult; }
    assert(cmd == 7 && value == f.requestedSource && f.rateWrites==1);
    ++f.sourceWrites;
    return f.sourceResult;
}
static void checkColdClock()
{
    TwinAudioCatalog c{};
    c.hwid=1; c.count[capture]=22; c.count[playback]=10; c.clockCount=3; c.clocks[0].code=12;
    c.rate=10; c.measuredHz=48000;
    auto noWait=[](){};
    BootClock f{};
    f.rateResult=twinRateWriteTimedOut;
    assert(!c.selectInternal48k(bootTransfer,&f,noWait));
    assert(c.rate==2 && f.rateWrites==1 && f.sourceWrites==1 && f.reads==2);
    // The descriptor scan reported 2, the fresh status already reports 10.
    f={}; assert(!c.selectInternal48k(bootTransfer,&f,noWait) && f.rateWrites==1);
    f={}; f.initialRate=2; assert(!c.selectInternal48k(bootTransfer,&f,noWait) && f.rateWrites==1);
    c.rate=0; c.measuredHz=0; f={}; f.settleOn=100;
    assert(c.selectInternal48k(bootTransfer,&f,noWait)==-92 && c.rate==0);
    assert(f.rateWrites==1 && f.sourceWrites==1 && f.reads==22);
    f={}; f.sourceResult=-92;
    assert(c.selectInternal48k(bootTransfer,&f,noWait)==-92 && f.reads==1);
    f={}; f.rateResult=-92;
    assert(c.selectInternal48k(bootTransfer,&f,noWait)==-92 && !f.sourceWrites);
    c.rate=2; f={}; f.initialRate=7;
    assert(c.selectInternal48k(bootTransfer,&f,noWait)==-10 && !f.rateWrites && !f.sourceWrites);
    // Live external-clock mismatch: physical enumeration must remain
    // readable and an explicit request for the measured band must converge.
    f={}; f.initialRate=1; f.measured=48025;
    unsigned code=0,hz=0;
    assert(!c.readClockStatus(bootTransfer,&f,code,hz) && code==1 && hz==48025);
    assert(!twin_valid_frequency(code,hz) && !f.rateWrites && !f.sourceWrites);
    f.reads=0; f.requestedSource=5; c.clocks[2].code=5;
    assert(!c.configureClock(bootTransfer,&f,noWait,2,5,true,true));
    assert(f.rateWrites==1 && f.sourceWrites==1 && c.rate==2 && c.measuredHz==48025);
    f={}; f.measured=44100;
    assert(c.selectInternal48k(bootTransfer,&f,noWait)==-10 && !f.rateWrites);
}
static void checkLatePair()
{
    const uint64_t requested=706968;
    assert(twin_resume_frame(requested,requested,requested+3,44100,8192)==requested+19);
    assert(!twin_resume_frame(requested,requested-1,requested+3,44100,8192));
    assert(!twin_resume_frame(requested,requested+1,requested+3,44100,8192));
    assert(twin_resume_frame(requested,requested,requested-1,44100,8192)==requested+16);
    assert(!twin_resume_frame(requested,requested,requested-2,44100,8192));
    assert(!twin_resume_frame(UINT64_MAX-15,UINT64_MAX-15,UINT64_MAX-16,44100,8192));
    assert(!twin_resume_frame(requested,requested,requested+170,44100,8192));
    assert(twin_resume_frame(requested,requested,requested+169,44100,8192)==requested+185);
    assert(!twin_resume_frame(requested,requested,UINT64_MAX,44100,8192));
}

int main()
{
    TwinPublishedInfo observed{};
    UAD2AudioDeviceInfo reportedInfo{};
    assert(observed.read(1,&reportedInfo)==-92 && reportedInfo.lockState==2);
    observed.info.rate=1;
    observed.info.source=5;
    observed.info.lockState=0;
    observed.status=0;
    observed.validUntil=100;
    assert(!observed.read(99,&reportedInfo) && reportedInfo.lockState==0 && reportedInfo.source==5);
    assert(!observed.read(100,&reportedInfo) && reportedInfo.lockState==2 && reportedInfo.rate==1);
    observed.info.lockState=1;
    assert(!observed.read(99,&reportedInfo) && reportedInfo.lockState==1);
    observed.info.lockState=2;
    assert(!observed.read(99,&reportedInfo) && reportedInfo.lockState==2);
    assert(observed.read(99,nullptr)==-28);
    checkDescriptors();
    checkStreamClock();
    checkColdClock();
    checkLatePair();
    for (unsigned code=1;code<=6;++code) {
        unsigned hz=twin_nominal_hz(code), total=0;
        for (unsigned i=0;i<8000;++i) {
            unsigned frames=twin_initial_frames(hz,i);
            assert(frames*40<=1024 && frames*88<=2288);
            total+=frames;
        }
        assert(total==hz && twin_valid_frequency(code,hz));
    }
    // Ordered event/argument pairs from the genuine Twin Windows cold start.
    const unsigned events[][2]={{102,0},{101,0},{103,0},{100,0},{103,2},{103,2},
                                {100,0},{103,2},{103,2},{100,0},{103,2},{102,0},{101,0}};
    uint32_t irq[8]={0x044b464a,5,0,0,1,2,3,4};
    unsigned event=0,arg=0;
    for (const auto& pair:events) {
        irq[2]=pair[0]; irq[3]=pair[1];
        assert(twin_audio_event(irq,sizeof(irq),&event,&arg) && event==pair[0] && arg==pair[1]);
    }
    assert(!twin_audio_event(irq,16,&event,&arg));
    irq[1]=4; assert(!twin_audio_event(irq,32,&event,&arg));
    irq[1]=5; irq[0]=0; assert(!twin_audio_event(irq,32,&event,&arg));
    assert(twin_capture_frames(kIOReturnUnderrun,0,2288,88,1024,40)==0);
    assert(twin_capture_frames(kIOReturnUnderrun,440,2288,88,1024,40)==5);
    assert(twin_capture_frames(0,616,2288,88,1024,40)==7);
    assert(twin_capture_frames(0,529,2288,88,1024,40)<0);
    assert(twin_capture_frames(kIOReturnAborted,528,2288,88,1024,40)<0);
    assert(twin_capture_frames(0,2288,2288,88,1024,40)<0);
    unsigned char ring[32]{}, packet[12]={1,2,3,4,5,6,7,8,9,10,11,12}, copy[12]{};
    twin_move_samples(1,ring,7,8,packet,3,4);
    assert(!memcmp(ring+28,packet,4) && !memcmp(ring,packet+4,8));
    twin_move_samples(0,ring,7,8,copy,3,4);
    assert(!memcmp(copy,packet,12));

    TwinAudioCatalog full{}, compact{};
    full.count[capture]=3;
    compact.count[capture]=2;
    full.record[0].id=3; full.record[1].id=5; full.record[2].id=7;
    compact.record[0].id=7; compact.record[1].id=3;
    assert(compact.mapRingChannels(full));
    uint32_t wide[6]={9,9,9,9,9,9}, wire[4]={11,12,21,22}, returned[4]={};
    const auto map=compact.ringChannel[capture];
    twin_route_samples(true,(unsigned char*)wide,1,2,(unsigned char*)wire,2,8,12,map);
    const uint32_t expected[]={22,0,21,12,0,11};
    assert(!memcmp(wide,expected,sizeof(wide)));
    twin_route_samples(false,(unsigned char*)wide,1,2,(unsigned char*)returned,2,8,12,map);
    assert(!memcmp(returned,wire,sizeof(wire)));
    compact.record[1].id=9;
    assert(!compact.mapRingChannels(full));

    unsigned words[40]{}; words[6]=words[38]=0xc0000000; words[39]=~words[38];
    TwinMixerSnapshot snap{}; assert(!snap.read(readback,words) && snap.lockState()==0);
    words[0]^=1; assert(snap.read(readback,words)<0 && snap.words[0]==0);
    TwinMixerMailbox mailbox{};
    MailboxTest hw{}; mailbox.seq=11;
    assert(!mailbox.set(2,1u<<16,1u<<16));
    assert(hw.count==0 && hw.commits==0);
    assert(!mailbox.flush(transfer,&hw));
    assert(hw.count==3 && hw.commits==1 && hw.written==12);
    assert(hw.groups[0][4]==0 && hw.groups[0][5]==0x10001);
    assert(!mailbox.set(2,128,255));
    assert(!mailbox.set(2,0,0x10000));
    assert(!mailbox.flush(transfer,&hw) && hw.commits==1);
    static unsigned waits=0;
    assert(!mailbox.flush(transfer,&hw,[](){ ++waits; }));
    assert(waits==5 && hw.commits==1);
    hw.acknowledged=12;
    assert(!mailbox.flush(transfer,&hw) && hw.written==13);
    assert(hw.groups[0][4]==0xff0080 && hw.groups[0][5]==0x10000);
    hw.acknowledged=13; hw.bad=0x670;
    assert(!mailbox.set(37,1,1));
    assert(mailbox.flush(transfer,&hw)<0 && hw.commits==2);
    hw.bad=-1;
    assert(mailbox.flush(transfer,&hw)<0 && hw.commits==2);
    TwinMixerMailbox stolen{};
    assert(!stolen.set(1,1,1));
    assert(stolen.flush(transfer,&hw)<0 && hw.commits==2);
    puts("Twin packet framing, ring wrap, readback checksum, masked settings, acknowledgement and partial-write isolation passed");
}
