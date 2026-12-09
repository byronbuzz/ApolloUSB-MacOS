#include "usb_registry.h"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <libkern/OSByteOrder.h>
#include <stdio.h>
#include <string.h>

static int read_words(void *context, uint16_t address, uint32_t *words, unsigned count)
{
    IOUSBDeviceInterface500 **usb = context;
    IOUSBDevRequestTO req = {
        .bmRequestType = 0xc1, .bRequest = 4, .wValue = address,
        .wLength = count * 4, .pData = words,
        .noDataTimeout = 500, .completionTimeout = 500
    };
    IOReturn status = (*usb)->DeviceRequestTO(usb, &req);
    if (status || req.wLenDone != req.wLength) {
        fprintf(stderr, "Register 0x%04x returned 0x%x, %u/%u bytes\n",
                address, status, (unsigned)req.wLenDone, req.wLength);
        return -1;
    }
    for (unsigned i = 0; i < count; ++i) words[i] = OSSwapLittleToHostInt32(words[i]);
    return 0;
}

int ua_usb_read_unit(io_service_t service, uint16_t product, UAUsbDevice *unit)
{
    IOCFPlugInInterface **plugin = NULL;
    IOUSBDeviceInterface500 **usb = NULL;
    SInt32 score = 0;
    if (IOCreatePlugInInterfaceForService(service, kIOUSBDeviceUserClientTypeID,
            kIOCFPlugInInterfaceID, &plugin, &score) || !plugin) return 1;
    HRESULT hr = (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID500),
                                            (LPVOID *)&usb);
    (*plugin)->Release(plugin);
    if (hr || !usb) return 1;
    UInt16 actualVendor = 0, actualProduct = 0;
    int failed = (*usb)->GetDeviceVendor(usb, &actualVendor) ||
                 (*usb)->GetDeviceProduct(usb, &actualProduct) ||
                 actualVendor != UA_USB_VENDOR || actualProduct != product ||
                 ua_usb_identify(product, read_words, usb, unit);
    (*usb)->Release(usb);
    return failed;
}
