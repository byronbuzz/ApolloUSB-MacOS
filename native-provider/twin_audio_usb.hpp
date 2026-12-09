#pragma once
#include "twin_duplex.hpp"
#include <IOKit/IOTimerEventSource.h>

class UsbTwinAudio final : public TwinAudioExtension {
public:
    explicit UsbTwinAudio(IUAD2Device& device) : TwinAudioExtension(device) {}
    ~UsbTwinAudio() override;
    int initialize(IOService&, IOUSBHostInterface&);
    void disconnect();
    int GetAudioDeviceInfo(UAD2AudioDeviceInfo *) override;
    unsigned GetFirmwareRate() override;
    int SetSampleClock(UAD2ClockSource,UAD2SampleRate,int) override;
    void SetTransportCallback(AudioCallback cb, void *ctx) override { duplex.setCallback(cb,ctx); }
    void SetNotificationCallback(AudioCallback,void *) override;
    void DisableNotifications() override { SetNotificationCallback(nullptr,nullptr); }
    int GetTransportInfo(UAD2AudioTransportInfo *) override;
    int PrepareTransport() override;
    int StartTransport(unsigned long long *time) override;
    int StopTransport(unsigned long long *time) override { return duplex.stop(time); }
    unsigned long long TransportPosition() override { return duplex.position(); }
    unsigned DiagnosticStatus() override { return duplex.error(); }
    void ClearDiagnosticStatus() override {} // transport errors clear at StopTransport
    void SetDiagnosticFlags(unsigned) override {}
    int SetPeriodicTimerIntervalInFrames(unsigned frames,int) override;
    void ResetPeriodicTimerInterrupt() override { duplex.enablePeriod(); }
    int GetPeerLatency(unsigned,unsigned long long *) override { return -10; }
    int SetPllPhase(unsigned) override { return -10; }
    int RouteAudioToPeer(unsigned,IUAD2AudioExtension *,unsigned) override { return -10; }
    void ClearPeerToPeerAudioRoutings() override {}
    int EnablePeerToPeer() override { return -10; }
    int DisablePeerToPeer() override { return 0; } // USB has no enabled peer DMA
    unsigned GetOutputDelayComp(unsigned) override { return 0; }
    int EnableCLI(int) override { return -10; }
    int SendCLICommand(char *) override { return -10; }
    int GetCLIResponse(char *) override { return -10; }
    static int control(void *,uint8_t,uint8_t,uint16_t,uint16_t,void *,unsigned);
private:
    static void sampleClock(OSObject *,IOTimerEventSource *);
    void refreshClockLocked();
    void publishClockLocked(int result,unsigned code,unsigned lock,uint64_t validUntil);
    IOWorkLoop *clockLoop=nullptr;
    IOTimerEventSource *clockTimer=nullptr;
    bool timerInstalled=false;
    IOLock *statusGate=nullptr;
    TwinPublishedInfo published{};
    UAD2AudioTransportInfo publishedRings{};
    unsigned configuredRate=0;
    IOService *service=nullptr;
    TwinAudioCatalog fasterLayouts[2]{};
    bool rateMatches();
    IOUSBHostInterface *iface = nullptr;
    IOLock *gate = nullptr;
    AudioCallback notify = nullptr;
    void *cookie = nullptr;
    TwinDuplex duplex;
};
