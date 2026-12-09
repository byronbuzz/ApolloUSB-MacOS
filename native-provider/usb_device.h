#pragma once
#include <stdint.h>

enum { UA_USB_VENDOR = 0x2b5a, UA_USB_TWIN = 2, UA_USB_OCTO = 6, UA_MAX_DSPS = 8 };

/* CPcieDSP::GetProperty(6) in 12.0 build 464, ARM64e. */
typedef struct {
    uint32_t sizes[4];
    uint32_t bases[4];
    uint32_t scratch[3];
} UAPoolProperty;

typedef struct {
    UAPoolProperty pools;
    uint32_t status;
    uint32_t meter_word;
    uint32_t architecture;
    uint32_t property7;
    uint32_t property10;
    uint32_t has_property10;
    uint32_t index;
} UAUsbDSP;

typedef struct {
    uint64_t hardware_id;
    uint32_t firmware;
    uint32_t hardware_revision;
    uint8_t serial[16];
    uint32_t fpga_revision;
    uint32_t capabilities;
    uint32_t device_type;
    uint32_t dsp_count;
    UAUsbDSP dsps[UA_MAX_DSPS];
} UAUsbDevice;

/* Zero means every requested word was read, in host byte order. */
typedef int (*UAReadWords)(void *device, uint16_t address, uint32_t *words, unsigned count);
#ifdef __cplusplus
extern "C" {
#endif
int ua_usb_identify(uint16_t product, UAReadWords read_words, void *context, UAUsbDevice *result);
int ua_usb_verify_pool_info(const UAUsbDSP *chip, const uint32_t info[20]);
int ua_usb_device_identity(const UAUsbDevice *device, void *device_info, unsigned size);
int ua_usb_read_meter(unsigned dsp_index, UAReadWords read_words, void *context,
                      uint32_t *status, uint32_t *meter_word);
int ua_usb_dsp_property(const UAUsbDSP *dsp, unsigned property, void *out, unsigned size);

#ifdef __cplusplus
}
#endif
