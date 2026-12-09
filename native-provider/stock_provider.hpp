#pragma once
#include "usb_device.h"

// UAD 12.0.0 build 464, ARM64e.
class CUAD2Object {
public:
    virtual int AddRef();
    virtual int RemoveRef();
protected:
    virtual ~CUAD2Object() = default;
    int references = 1;
};
enum UAD2DeviceInterface : unsigned;
enum UAD2DSPInterface : unsigned;
enum DSPProperty : unsigned;
struct DSPMessage;
class CDMADescriptor;
class IUAD2DSP;
class CUAOS {
public:
    class DMABuffer : public CUAD2Object {
    public:
        virtual void *VirtualAddr(unsigned) = 0;
    };
    static DMABuffer *AllocDMABuffer(unsigned, unsigned, void *, void *);
    static unsigned long long AudioTime();
};
struct UAD2PluginAuth;
struct UAD2ClockSourceInfo;
struct UAD2DanteInfo;
class CUALogger;
struct UAD2DeviceInfo { uint32_t words[41]; };
static_assert(sizeof(UAD2DeviceInfo) == 164, "build 464 device info");
enum UAD2StopTransportReason : unsigned;
class IUAD2Device : public CUAD2Object {
public:
    virtual int QueryInterface(UAD2DeviceInterface, void **) = 0;
    virtual unsigned NumDSPs() = 0;
    virtual IUAD2DSP *DSP(unsigned) = 0;
    virtual int LoadAuthorizationBlock(CUAOS::DMABuffer *, unsigned, unsigned) = 0;
    virtual int LoadTimeDemoBlock(CUAOS::DMABuffer *, unsigned, unsigned) = 0;
    virtual int LoadFirmware(CUAOS::DMABuffer *, unsigned, unsigned) = 0;
    virtual unsigned NumPlugins() = 0;
    virtual int GetPluginAuth(UAD2PluginAuth *, unsigned, unsigned) = 0;
    virtual int StartPluginDemo(unsigned) = 0;
    virtual int GetDeviceInfo(UAD2DeviceInfo *, unsigned) = 0;
    virtual void SetAllocationEnabled(int) = 0;
    virtual int AllocationEnabled() = 0;
    virtual void SetAllocationErrorDisabled() = 0;
    virtual int StartTransport(unsigned, unsigned) = 0;
    virtual void StopTransport(UAD2StopTransportReason) = 0;
    virtual unsigned long long Hwid() = 0;
    virtual unsigned long long BusID() = 0;
    virtual unsigned BusFlags() = 0;
    virtual unsigned Type() = 0;
    virtual int GetBandwidthMetrics(unsigned *, unsigned *, unsigned *, unsigned *, unsigned *) = 0;
    virtual int AddPluginBandwidth(unsigned, unsigned) = 0;
    virtual int RemovePluginBandwidth(unsigned, unsigned) = 0;
    virtual int SetMaxBusSpeed(unsigned) = 0;
    virtual int ChangeTransportBandwidth(unsigned) = 0;
    virtual int DeviceRequest(unsigned, unsigned char *, unsigned, unsigned char *, unsigned, unsigned *) = 0;
    virtual void ChangeLogger(CUALogger *) = 0;
    virtual int ClockSourceIsAvailable(UAD2ClockSourceInfo *) = 0;
    virtual void DumpStateToLog() = 0;
    virtual int DumpWatchdogTimersToLog() = 0;
    virtual void SetAudioAdditionalLatency(unsigned, unsigned) = 0;
    virtual int Connected() = 0;
    virtual void *DMAContext() = 0;
    virtual int GetAuthReceipt(unsigned char *) = 0;
    virtual int GetAuthSequenceNumber(unsigned *) = 0;
    virtual int GetDanteInfo(UAD2DanteInfo *, unsigned) = 0;
};

class IUAD2DSP : public CUAD2Object {
public:
    virtual unsigned Index() = 0;
    virtual void QueueDescriptors(CDMADescriptor *, CDMADescriptor *) = 0;
    virtual void ServiceQueues() = 0;
    virtual unsigned NumPendingMessages() = 0;
    virtual unsigned ReadMessages(DSPMessage *, unsigned) = 0;
    virtual int GetProperty(DSPProperty, void *, unsigned) = 0;
    virtual unsigned PropertySize(DSPProperty) = 0;
    virtual void ResetDSP() = 0;
    virtual IUAD2Device *Device() = 0;
    virtual int QueryInterface(UAD2DSPInterface, void **) = 0;
};

/* Queue, receive and reset remain pure virtual. UA's queue slot has no status
   return, so installing a no-op there would silently acknowledge work. */
class UsbResourceDSP : public IUAD2DSP {
public:
    UsbResourceDSP(IUAD2Device& owner, const UAUsbDSP& chip) : owner(owner), chip(chip), liveStatus(chip.status), liveMeter(chip.meter_word) {}
    void updateMeter(uint32_t status, uint32_t word);
    unsigned Index() override;
    int GetProperty(DSPProperty, void *, unsigned) override;
    unsigned PropertySize(DSPProperty) override;
    IUAD2Device *Device() override;
    int QueryInterface(UAD2DSPInterface, void **) override;
protected:
    IUAD2Device& owner;
    const UAUsbDSP chip;
private:
    uint32_t liveStatus;
    uint32_t liveMeter;
};

class CDeviceBus {
public:
    static unsigned BusTypeForDevice(IUAD2Device *);
};

struct UAD2DSPInfo { uint32_t words[20]; };
class CAllocator : public CUAD2Object {
public:
    int GetDSPInfo(IUAD2DSP *, UAD2DSPInfo *, unsigned);
};
class CDeviceManager : public CUAD2Object {
public:
    int AddDevice(IUAD2Device *);
    int RemoveDevice(IUAD2Device *);
    IUAD2Device *LockDeviceHwID(unsigned long long);
    void UnlockDevice(IUAD2Device *);
};

/* Contains no user-supplied pointers. Both arguments belong to the kernel
   owner and must outlive detach. Attach and detach run on the owner's gate. */
class UsbRegistration {
public:
    UsbRegistration() = default;
    UsbRegistration(const UsbRegistration&) = delete;
    UsbRegistration& operator=(const UsbRegistration&) = delete;
    int attach(CDeviceManager&, CAllocator&, IUAD2Device&, const UAUsbDevice&);
    int detach();
    bool attached() const { return device != nullptr; }
private:
    CDeviceManager *manager = nullptr;
    IUAD2Device *device = nullptr;
};
