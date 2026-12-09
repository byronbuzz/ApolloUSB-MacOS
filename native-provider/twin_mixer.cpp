#include "twin_mixer.hpp"

int UsbTwinMixer::request(uint8_t type,uint8_t command,uint16_t address,void *data,unsigned bytes)
{
    return UsbTwinAudio::control(usb,type,command,address,0,data,bytes)==static_cast<int>(bytes) ? 0 : -92;
}
int UsbTwinMixer::initialize(IUAD2Device& board,IOUSBHostInterface& iface)
{
    gate=IOLockAlloc();
    if (!gate) return -1;
    Initialize(&board,static_cast<UAD2DeviceType>(board.Type()));
    usb=&iface;
    unsigned written=0;
    // Adopt only a settled mailbox. Never overwrite a predecessor's pending batch.
    if (request(0xc1,4,0x602,&written,4) || request(0xc1,4,0x603,&mailbox.seq,4) || written!=mailbox.seq)
        return -92;
    return 0;
}
int UsbTwinMixer::WriteSetting(unsigned index,unsigned *pair,int immediate)
{
    if (index>=38 || !pair) return -8;
    IOLockLock(gate);
    int result=usb ? mailbox.set(index,pair[0],pair[1]) : -92;
    if (!result && immediate)
        result=mailbox.flush(UsbTwinAudio::control,usb,[](){ IOSleep(40); });
    IOLockUnlock(gate);
    return result;
}
int UsbTwinMixer::GetReadback(unsigned count,unsigned offset,unsigned *out)
{
    if (!out || offset>40 || count>40-offset) return -8;
    IOLockLock(gate);
    TwinMixerSnapshot snap{};
    int result=snap.read(UsbTwinAudio::control,usb);
    if (!result) {
        __builtin_memcpy(out,snap.words+offset,count*sizeof(*out));
        result=mailbox.flush(UsbTwinAudio::control,usb);
    }
    IOLockUnlock(gate);
    return result;
}
void UsbTwinMixer::disconnect()
{
    if (gate) { IOLockLock(gate); usb=nullptr; IOLockUnlock(gate); }
}
UsbTwinMixer::~UsbTwinMixer()
{
    if (gate) IOLockFree(gate);
}
