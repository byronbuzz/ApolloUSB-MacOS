#include "kernel_usb.hpp"
#include <libkern/OSByteOrder.h>

static int controlRead(IOUSBHostInterface& interface, uint8_t command, uint16_t offset,
                       uint32_t *dest, unsigned count)
{
    if (!count || count > 7) return -1;
    StandardUSB::DeviceRequest request{};
    request.bmRequestType = 0xc1;
    request.bRequest = command;
    request.wValue = OSSwapHostToLittleInt16(offset);
    request.wLength = OSSwapHostToLittleInt16(count * 4);
    uint32_t actual = 0;
    IOReturn result = interface.deviceRequest(request, dest, actual, 500);
    if (result || actual != count * 4) return -1;
    for (unsigned i = 0; i < count; ++i) dest[i] = OSSwapLittleToHostInt32(dest[i]);
    return 0;
}

static int readWords(void *context, uint16_t offset, uint32_t *dest, unsigned count)
{
    return controlRead(*static_cast<IOUSBHostInterface *>(context), 4, offset, dest, count);
}

static bool bulkEndpoint(IOUSBHostPipe *pipe, uint8_t address)
{
    const auto *desc = pipe ? pipe->getEndpointDescriptor() : nullptr;
    return desc && desc->bEndpointAddress == address && (desc->bmAttributes & 3) == 2;
}

IOReturn UsbBoardInterface::open(IOService& owner, IOUSBHostInterface& iface, UAUsbDevice& device)
{
    if (interface) return kIOReturnStillOpen;
    const auto *intf = iface.getInterfaceDescriptor();
    auto *parent = iface.getDevice();
    const auto *board = parent ? parent->getDeviceDescriptor() : nullptr;
    const auto *config = iface.getConfigurationDescriptor();
    if (!config || config->bConfigurationValue != 1 || !parent || parent->getSpeed() < kUSBHostConnectionSpeedSuper ||
        parent->getSpeed() > kUSBHostConnectionSpeedSuperPlusBy2 ||
        !intf || intf->bInterfaceNumber || intf->bAlternateSetting || intf->bInterfaceClass != 0xff ||
        !board || OSSwapLittleToHostInt16(board->idVendor) != UA_USB_VENDOR)
        return kIOReturnUnsupported;
    const uint16_t product = OSSwapLittleToHostInt16(board->idProduct);
    if (product != UA_USB_OCTO && product != UA_USB_TWIN) return kIOReturnUnsupported;
    if (!iface.open(&owner)) return kIOReturnExclusiveAccess;
    iface.retain();
    interface = &iface;
    client = &owner;
    in = iface.copyPipe(0x81);
    out = iface.copyPipe(1);
    if (!bulkEndpoint(in, 0x81) || !bulkEndpoint(out, 1)) {
        close();
        return kIOReturnUnsupported;
    }
    if (ua_usb_identify(product, readWords, interface, &device)) {
        close();
        return kIOReturnIOError;
    }
    if (product == UA_USB_TWIN) {
        // UAD2Usb.sys GetCyfx3Versions reads these three immutable words.
        // Fetch before registration so SDK reads cannot race USB teardown.
        const uint8_t requests[] = {0x0e, 0x00, 0x0f};
        versionsValid = true;
        for (unsigned i = 0; i < 3; ++i) {
            if (controlRead(iface, requests[i], 0, &versions[i], 1)) {
                versionsValid = false;
                break;
            }
        }
    }
    cores = device.dsp_count;
    failed = false;
    return kIOReturnSuccess;
}

IOReturn UsbBoardInterface::readMeter(unsigned index, uint32_t& status, uint32_t& meter)
{
    if (!interface || index >= cores) return kIOReturnBadArgument;
    return ua_usb_read_meter(index, readWords, interface, &status, &meter)
        ? kIOReturnIOError : kIOReturnSuccess;
}

IOReturn UsbBoardInterface::send(IOBufferMemoryDescriptor& buffer, const UsbCommandFrame& frame,
                                 uint32_t bytes)
{
    if (!out || failed) return kIOReturnNotReady;
    if (!frame.count || frame.magic != 0xdc || (frame.dsp & 15) || (frame.dsp >> 4) >= cores ||
        bytes != 4u + 4u * frame.count || bytes > buffer.getLength()) return kIOReturnBadArgument;
    // IOMemoryDescriptor::writeBytes requires kIODirectionIn. This private
    // OUT buffer is CPU-accessible and the previous synchronous I/O has ended.
    void *storage = buffer.getBytesNoCopy();
    if (!storage) return kIOReturnNoMemory;
    __builtin_memcpy(storage, &frame, bytes);
    uint32_t actual = 0;
    IOReturn rc = out->io(&buffer, bytes, actual, 500);
    if (!rc && actual != bytes) rc = kIOReturnUnderrun;
    if (rc) failed = true;
    return rc;
}

struct TxBuffer {
    UsbBoardInterface& board;
    IOBufferMemoryDescriptor& buffer;
};
static int submitFrame(void *context, const UsbCommandFrame& frame, size_t bytes)
{
    auto& tx = *static_cast<TxBuffer *>(context);
    return tx.board.send(tx.buffer, frame, static_cast<uint32_t>(bytes));
}

IOReturn UsbBoardInterface::sendBatch(unsigned index, CDMADescriptor *retainedList,
                                      uint8_t& sequence, IOBufferMemoryDescriptor& buffer)
{
    if (!out || failed) return kIOReturnNotReady;
    if (index >= cores || !retainedList || buffer.getLength() < 1024)
        return kIOReturnBadArgument;
    TxBuffer tx{*this, buffer};
    int rc = sendDescriptorList(index, retainedList, sequence, submitFrame, &tx);
    if (rc) failed = true; // A prior descriptor from this batch may already be on the wire.
    return rc == -8 ? kIOReturnBadArgument : rc;
}

IOReturn UsbBoardInterface::submitRead(IOBufferMemoryDescriptor& buffer, IOUSBHostCompletion& completion)
{
    if (!in || failed) return kIOReturnNotReady;
    if (buffer.getLength() != 1024) return kIOReturnBadArgument;
    // Same reply budget as the measured original-DSP hardware auth exchange.
    // A timed-out read terminates this epoch without consuming a later reply.
    return in->io(&buffer, 1024, &completion, 1500);
}

void UsbBoardInterface::abortRead()
{
    if (in) in->abort(IOUSBHostIOSource::kAbortSynchronous);
}

void UsbBoardInterface::close()
{
    if (!interface) return;
    if (in) in->release();
    if (out) out->release();
    interface->close(client);
    interface->release();
    in = out = nullptr;
    interface = nullptr;
    client = nullptr;
    cores = 0;
}
