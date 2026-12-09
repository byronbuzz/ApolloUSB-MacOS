#include "usb_registry.h"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <libkern/OSByteOrder.h>
#include <stdio.h>
#include <string.h>

static int inspect(io_service_t service, uint16_t product)
{
    UAUsbDevice unit;
    int failed = ua_usb_read_unit(service, product, &unit);
    if (failed) {
        fprintf(stderr, "Incomplete hardware inventory for USB product %04x\n", product);
        return 1;
    }
    printf("USB product %04x, type %u, board ID present, firmware %08x, %u DSPs\n",
           product, unit.device_type, unit.firmware, unit.dsp_count);
    for (unsigned i = 0; i < unit.dsp_count; ++i) {
        UAPoolProperty p;
        if (ua_usb_dsp_property(&unit.dsps[i], 6, &p, sizeof(p))) return 1;
        printf("DSP %u, pool words [%u %u %u %u], scratch [%u %u %u]\n",
               i, p.sizes[0], p.sizes[1], p.sizes[2], p.sizes[3],
               p.scratch[0], p.scratch[1], p.scratch[2]);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[1], "octo") && strcmp(argv[1], "twin"))) {
        fputs("Usage: inventory octo|twin\n", stderr);
        return 2;
    }
    int product = strcmp(argv[1], "octo") == 0 ? UA_USB_OCTO : UA_USB_TWIN;
    int vendor = UA_USB_VENDOR;
    CFMutableDictionaryRef match = IOServiceMatching("IOUSBHostDevice");
    CFNumberRef vid = CFNumberCreate(NULL, kCFNumberIntType, &vendor);
    CFNumberRef pid = CFNumberCreate(NULL, kCFNumberIntType, &product);
    CFDictionarySetValue(match, CFSTR("idVendor"), vid);
    CFDictionarySetValue(match, CFSTR("idProduct"), pid);
    CFRelease(vid);
    CFRelease(pid);
    io_iterator_t it = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &it)) return 1;
    io_service_t service;
    unsigned count = 0;
    int failed = 0;
    while ((service = IOIteratorNext(it))) {
        ++count;
        failed |= inspect(service, product);
        IOObjectRelease(service);
    }
    IOObjectRelease(it);
    if (!count) fprintf(stderr, "No matching physical USB device\n");
    return !count || failed;
}
