#pragma once
#include "octo_transport.hpp"

class UsbTwinAudio;
class UsbTwinMixer;

class NativeOcto final : public UsbOctoDevice {
public:
    int attach(IOService&, IOUSBHostInterface&, CDeviceManager&, CAllocator&);
    int disconnect();
    int ClockSourceIsAvailable(UAD2ClockSourceInfo *) override;
    int QueryInterface(UAD2DeviceInterface, void **) override;
    bool registered() const { return registration.attached(); }
    int LoadFirmware(CUAOS::DMABuffer *, unsigned, unsigned) override { return -10; }
    int DeviceRequest(unsigned, unsigned char *, unsigned, unsigned char *, unsigned, unsigned *) override;
    int StartTransport(unsigned, unsigned flags) override;
    void StopTransport(UAD2StopTransportReason) override;
    void DumpStateToLog() override;
    int DumpWatchdogTimersToLog() override { return -10; }
private:
    ~NativeOcto() override;
    UsbTwinMixer *mixer = nullptr;
    UsbTwinAudio *audio = nullptr;
    UsbRegistration registration;
    OctoTransport transport{*this};
    IOService *serviceOwner = nullptr;
    IOUSBHostInterface *dmaOwner = nullptr;
};
