#include "stock_board.hpp"

int UsbOctoDevice::initializeBoard(const UAUsbDevice& source, void *context)
{
    const bool octo = source.device_type == 17 && source.dsp_count == 8;
    const bool twin = source.device_type == 16 && source.dsp_count == 2;
    if (model || !context || !source.hardware_id || (!octo && !twin))
        return -8;
    int status = Initialize();
    if (status) return status;
    unit = source;
    dmaContext = context;
    model = unit.device_type;
    SetAllocationEnabled(0);
    return 0;
}

int UsbOctoDevice::adoptDSP(IUAD2DSP *chip)
{
    if (!model || !chip || cores >= unit.dsp_count || chip->Index() != cores ||
        chip->Device() != this) return -8;
    chips[cores++] = chip;
    return 0;
}

IUAD2DSP *UsbOctoDevice::DSP(unsigned index)
{
    return index < cores ? chips[index] : nullptr;
}

UsbOctoDevice::~UsbOctoDevice()
{
    while (cores) chips[--cores]->RemoveRef();
}

int UsbOctoDevice::GetDeviceInfo(UAD2DeviceInfo *out, unsigned size)
{
    if (!out || size > sizeof(*out)) return -8;
    if (!Connected() || cores != unit.dsp_count) return -92;
    UAD2DeviceInfo full{};
    if (ua_usb_device_identity(&unit, &full, sizeof(full))) return -8;
    // Stock CPcieDevice::GetDeviceInfo asks the shared CUAD2Device implementation
    // to refresh the genuine reply before reading its cached state.
    updatePluginAuthInfo(true);
    full.words[4] = authInfoState;
    full.words[0x7c/4] = static_cast<unsigned>(AllocationEnabled());
    __builtin_memcpy(out, &full, size);
    return 0;
}

// UAD2Usb.sys 0x140006010 reports the same fixed metrics as the Mac stock bus.
// CDeviceBus in UAD2System owns the plug-in bandwidth accounting.
int UsbOctoDevice::GetBandwidthMetrics(unsigned *a, unsigned *b, unsigned *c, unsigned *d, unsigned *e)
{
    if (a) *a = 0x32000000;
    if (b) *b = 0x32000000;
    if (c) *c = 0x32000000;
    if (d) *d = 0;
    if (e) *e = 0;
    return 0;
}

int UsbOctoDevice::DeviceRequest(unsigned, unsigned char *, unsigned, unsigned char *,
                                 unsigned, unsigned *returned)
{
    if (returned) *returned = 0;
    return -10;
}
