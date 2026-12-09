#pragma once
#include "stock_provider.hpp"
#include <stddef.h>

enum UAD2AudioDirection : unsigned { playback, capture };
enum UAD2ClockSource : unsigned;
enum UAD2SampleRate : unsigned;
struct UAD2ClockSourceInfo { uint32_t index, code; char name[32]; };
struct UAD2ChannelInfo { uint32_t direction, index, group, id; char name[32]; };
struct UAD2AudioDeviceInfo {
    uint64_t hwid;
    char name[32];
    uint32_t clocks, source, lockState, rate, clockInfo, supportedRates;
    uint32_t inputs, inputReserved, outputs, outputReserved;
    uint32_t latencies[2], aggregateLatencies[2], reserved, units;
    uint64_t members[8];
};
static_assert(sizeof(UAD2AudioDeviceInfo) == 0xa8);
// A successful inventory read can still carry unknown clock lock. Never
// present an expired hardware observation as a current lock indication.
struct TwinPublishedInfo {
    UAD2AudioDeviceInfo info{};
    uint64_t validUntil=0;
    int status=-92;
    int read(uint64_t now,UAD2AudioDeviceInfo *out) const {
        if (!out) return -28;
        *out=info;
        if (now>=validUntil) out->lockState=2;
        return status;
    }
};
static_assert(offsetof(UAD2AudioDeviceInfo, supportedRates) == 0x3c);
static_assert(offsetof(UAD2AudioDeviceInfo, inputs) == 0x40);
static_assert(sizeof(UAD2ChannelInfo) == 48 && sizeof(UAD2ClockSourceInfo) == 40);
struct UAD2AudioTransportInfo {
    CUAOS::DMABuffer *output, *input;
    uint32_t outputs, outputStride, inputs, inputStride;
    uint32_t ringFrames, transportConfig, outputLatency, inputLatency;
};
static_assert(sizeof(UAD2AudioTransportInfo) == 0x30);
class IUAD2AudioExtension;
using AudioCallback = void (*)(IUAD2AudioExtension *, unsigned, unsigned long long, void *);
class IUAD2AudioExtension : public CUAD2Object {
public:
    virtual int GetAudioDeviceInfo(UAD2AudioDeviceInfo *) = 0;
    virtual int GetClockSourceInfo(unsigned, UAD2ClockSourceInfo *) = 0;
    virtual int GetChannelInfo(UAD2AudioDirection, unsigned, UAD2ChannelInfo *) = 0;
    virtual int SetSampleClock(UAD2ClockSource, UAD2SampleRate, int) = 0;
    virtual void SetNotificationCallback(AudioCallback, void *) = 0;
    virtual void SetTransportCallback(AudioCallback, void *) = 0;
    virtual int GetTransportInfo(UAD2AudioTransportInfo *) = 0;
    virtual int PrepareTransport() = 0;
    virtual int StartTransport(unsigned long long *) = 0;
    virtual int StopTransport(unsigned long long *) = 0;
    virtual unsigned long long TransportPosition() = 0;
    virtual void SetDiagnosticFlags(unsigned) = 0;
    virtual unsigned DiagnosticStatus() = 0;
    virtual void ClearDiagnosticStatus() = 0;
    virtual unsigned long long HWID() = 0;
    virtual unsigned Type() = 0;
    virtual int FindIndexForChannelID(UAD2AudioDirection, unsigned) = 0;
    virtual int EnableCLI(int) = 0;
    virtual int SendCLICommand(char *) = 0;
    virtual int GetCLIResponse(char *) = 0;
    virtual int RouteAudioToPeer(unsigned, IUAD2AudioExtension *, unsigned) = 0;
    virtual void ClearPeerToPeerAudioRoutings() = 0;
    virtual int EnablePeerToPeer() = 0;
    virtual int DisablePeerToPeer() = 0;
    virtual int GetPeerLatency(unsigned, unsigned long long *) = 0;
    virtual int SetPllPhase(unsigned) = 0;
    virtual int SetPeriodicTimerIntervalInFrames(unsigned, int) = 0;
    virtual void ResetPeriodicTimerInterrupt() = 0;
    virtual int IsConnected() = 0;
    virtual void DisableNotifications() = 0;
    virtual unsigned GetOutputDelayComp(unsigned) = 0;
    virtual unsigned GetFirmwareRate() = 0;
};

// A single synchronous EP0 request. Return the byte count or a negative error.
// All integers on the wire and both supported Mac targets are little endian.
using TwinRead = int (*)(void *, uint8_t, uint8_t, uint16_t, uint16_t, void *, unsigned);
int twin_set_stream_frequency(TwinRead, void *, uint16_t clockIndex, unsigned hz);
constexpr int twinRateWriteTimedOut = -10001;
struct TwinMixerSnapshot {
    uint32_t words[40];
    int read(TwinRead, void *);
    unsigned lockState() const;
};
struct TwinMixerMailbox {
    unsigned seq=0;
    int set(unsigned index,unsigned value,unsigned mask);
    int flush(TwinRead,void *,void (*waitForAck)()=nullptr);
private:
    bool uncertain=false;
    unsigned values[38]{}, masks[38]{};
    // Clear prior-owner masks in every group on our first actual change.
    bool clearGroup[3]{true,true,true};
};
struct TwinStreamFormat {
    uint8_t interfaceNumber, alternate, endpoint;
    uint16_t intervalBytes;
};
struct TwinAudioCatalog {
    uint64_t hwid;
    unsigned rate, measuredHz, count[2], clockCount;
    TwinStreamFormat formats[2];
    uint16_t streamClockIndex;
    UAD2ClockSourceInfo clocks[16];
    UAD2ChannelInfo play[10], record[22];
    uint8_t ringChannel[2][22]{};
    bool mapRingChannels(const TwinAudioCatalog& native);
    int read(TwinRead, void *, const uint8_t *config, unsigned bytes, uint64_t hardwareId,unsigned layoutRate=0);
    int readClockStatus(TwinRead,void *,unsigned& nominalCode,unsigned& measured) const;
    int configureClock(TwinRead,void *,void (*waitForClock)(),unsigned newRate,unsigned newSource,
                       bool writeRate,bool writeSource);
    int selectInternal48k(TwinRead transfer,void *ctx,void (*waitForClock)()) {
        return configureClock(transfer,ctx,waitForClock,2,12,true,true);
    }
    const UAD2ChannelInfo *channel(unsigned direction, unsigned index) const;
};

// Descriptions are populated before publication and immutable for this attachment.
class TwinAudioExtension : public IUAD2AudioExtension {
public:
    explicit TwinAudioExtension(IUAD2Device& parent) : parent(parent) {}
    int AddRef() override { return parent.AddRef(); }
    int RemoveRef() override { return parent.RemoveRef(); }
    int GetAudioDeviceInfo(UAD2AudioDeviceInfo *) override;
    int GetClockSourceInfo(unsigned, UAD2ClockSourceInfo *) override;
    int GetChannelInfo(UAD2AudioDirection, unsigned, UAD2ChannelInfo *) override;
    int FindIndexForChannelID(UAD2AudioDirection, unsigned) override;
    unsigned long long HWID() override { return catalog.hwid; }
    unsigned Type() override { return parent.Type(); }
    int IsConnected() override { return catalog.hwid && parent.Connected(); }
    unsigned GetFirmwareRate() override { return catalog.rate; }
    TwinAudioCatalog catalog{};
protected:
    IUAD2Device& parent;
    // Publish a configured source only after the board accepts SET_CLOCK.
    unsigned source = ~0u;
};
