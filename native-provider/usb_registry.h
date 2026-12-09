#pragma once
#include "usb_device.h"
#include <IOKit/IOKitLib.h>
int ua_usb_read_unit(io_service_t device, uint16_t product, UAUsbDevice *result);
