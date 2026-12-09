#pragma once
#include "twin_audio_usb.hpp"

// CUAD2DeviceMixer owns the build-464 bus, strip, routing and DSP-mapping
// state. The first bus-specific member in CPcieDeviceMixer is at 0x17f0.
enum UAD2DeviceType : unsigned;
class IUAD2DeviceMixer : public CUAD2Object {
public:
    virtual int SetBusEnable(unsigned,int)=0;
    virtual int SetMixerBusParam(unsigned,unsigned,unsigned,int)=0;
    virtual int SetInputParam(unsigned,unsigned,int)=0;
    virtual int SetOtherParam(unsigned,int)=0;
    virtual int GetReadback(unsigned,unsigned,unsigned *)=0;
    virtual int AckSampleRateChange(unsigned)=0;
    virtual void *GetPluginForSynchMapping(unsigned,unsigned)=0;
    virtual int SetPluginForSynchMapping(unsigned,unsigned,void *)=0;
    virtual int MoveInputToDSP(unsigned,unsigned,int)=0;
    virtual int GetBusEnabled(unsigned *)=0;
};
class CUAD2DeviceMixer : public IUAD2DeviceMixer {
public:
    CUAD2DeviceMixer();
    unsigned GetOtherParam(unsigned);
    void Initialize(IUAD2Device *,UAD2DeviceType);
    int SetBusEnable(unsigned,int) override;
    int SetMixerBusParam(unsigned,unsigned,unsigned,int) override;
    int SetInputParam(unsigned,unsigned,int) override;
    int SetOtherParam(unsigned,int) override;
    int AckSampleRateChange(unsigned) override;
    void *GetPluginForSynchMapping(unsigned,unsigned) override;
    int SetPluginForSynchMapping(unsigned,unsigned,void *) override;
    int MoveInputToDSP(unsigned,unsigned,int) override;
    int GetBusEnabled(unsigned *) override;
    virtual int WriteSetting(unsigned,unsigned *,int)=0;
protected:
    IUAD2Device *device;
    unsigned char stockState[0x17f0-0x18];
};
static_assert(sizeof(CUAD2DeviceMixer)==0x17f0);
class UsbTwinMixer final : public CUAD2DeviceMixer {
public:
    int initialize(IUAD2Device&,IOUSBHostInterface&);
    void disconnect();
    ~UsbTwinMixer() override;
    int AddRef() override { return device->AddRef(); }
    int RemoveRef() override { return device->RemoveRef(); }
    int GetReadback(unsigned,unsigned,unsigned *) override;
    int WriteSetting(unsigned,unsigned *,int) override;
private:
    int request(uint8_t type,uint8_t command,uint16_t address,void *data,unsigned bytes);
    IOUSBHostInterface *usb=nullptr;
    IOLock *gate=nullptr;
    TwinMixerMailbox mailbox;
};
