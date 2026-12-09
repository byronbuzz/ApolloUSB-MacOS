#pragma once
#include "usb_device.h"
#include "stock_transport.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/usb/IOUSBHostInterface.h>
#include <IOKit/usb/IOUSBHostPipe.h>

/* One instance per matched vendor interface. The owning service serializes
   open, transfers and close, and drains the worker before releasing a board. */
class UsbBoardInterface {
public:
    UsbBoardInterface() = default;
    UsbBoardInterface(const UsbBoardInterface&) = delete;
    UsbBoardInterface& operator=(const UsbBoardInterface&) = delete;
    IOReturn open(IOService& client, IOUSBHostInterface& interface, UAUsbDevice& device);
    IOReturn readMeter(unsigned index, uint32_t& status, uint32_t& meter);
    IOReturn send(IOBufferMemoryDescriptor& buffer, const UsbCommandFrame&, uint32_t bytes);
    IOReturn sendBatch(unsigned index, CDMADescriptor *retainedList, uint8_t& sequence,
                       IOBufferMemoryDescriptor& transferBuffer);
    IOReturn submitRead(IOBufferMemoryDescriptor&, IOUSBHostCompletion&);
    bool copyVersions(uint32_t (&out)[3]) const {
        if (!versionsValid) return false;
        __builtin_memcpy(out, versions, sizeof(versions));
        return true;
    }
    void abortRead();
    void close();
    ~UsbBoardInterface() { close(); }
private:
    IOService *client = nullptr;
    IOUSBHostInterface *interface = nullptr;
    IOUSBHostPipe *in = nullptr;
    IOUSBHostPipe *out = nullptr;
    unsigned cores = 0;
    bool failed = false, versionsValid = false;
    uint32_t versions[3]{};
};
