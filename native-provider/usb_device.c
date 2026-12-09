#include "usb_device.h"

_Static_assert(sizeof(UAPoolProperty) == 44, "stock property 6 ABI");

int ua_usb_read_meter(unsigned index, UAReadWords read_words, void *context,
                      uint32_t *status, uint32_t *meter_word)
{
    if (index >= UA_MAX_DSPS || !read_words || !status || !meter_word) return -1;
    uint32_t words[4];
    if (read_words(context, (uint16_t)(0x1000 + 0x200 * index), words, 4) ||
        words[0] == UINT32_MAX) return -1;
    *status = words[0] & 0x7fu;
    *meter_word = words[3];
    return 0;
}

static int identify_dsp(UAReadWords read_words, void *context, unsigned index, UAUsbDSP *dsp)
{
    const uint16_t window = (uint16_t)(0x1000 + index * 0x200);
    uint32_t sizes[4], map[7], state[2];
    if (ua_usb_read_meter(index, read_words, context, &dsp->status, &dsp->meter_word) ||
        read_words(context, window + 4, sizes, 4) ||
        read_words(context, window + 0x61, map, 7) ||
        read_words(context, window + 0x68, state, 2))
        return -1;
    if (!(state[1] & 1u) || state[1] == 0xf81a3c5e || state[1] == UINT32_MAX)
        return -1;
    /* ARM64e 0x12870..0x12978. Stock property order differs from register order. */
    const unsigned order[] = {0, 2, 1, 3};
    for (unsigned i = 0; i < 4; ++i) {
        unsigned r = order[i];
        uint32_t scratch = r ? map[r + 3] : 0;
        if (!sizes[r] || sizes[r] == UINT32_MAX || scratch >= sizes[r] ||
            map[r] > UINT32_MAX - (sizes[r] - 1))
            return -1;
        dsp->pools.sizes[i] = sizes[r];
        dsp->pools.bases[i] = map[r];
        if (i) dsp->pools.scratch[i - 1] = scratch;
    }
    dsp->property7 = state[0];
    dsp->index = index;
    return 0;
}

int ua_usb_identify(uint16_t product, UAReadWords read_words, void *context, UAUsbDevice *result)
{
    UAUsbDevice device = {0};
    uint32_t id[2], board[2], revisions[2], serial[4];
    if (!read_words || !result || (product != UA_USB_OCTO && product != UA_USB_TWIN))
        return -1;
    if (read_words(context, 0x0c00, board, 2) ||
        read_words(context, 0x100c, id, 2) ||
        read_words(context, 0x1001, revisions, 2) ||
        read_words(context, 0x1008, serial, 4))
        return -1;
    device.hardware_id = ((uint64_t)id[1] << 32) | id[0];
    if (!device.hardware_id || device.hardware_id == UINT64_MAX) return -1;
    device.hardware_revision = revisions[0];
    device.firmware = revisions[1];
    __builtin_memcpy(device.serial, serial, sizeof(serial));
    device.fpga_revision = board[0];
    device.capabilities = board[1];
    unsigned family = (board[1] >> 20) & 63;
    unsigned architecture = (board[1] >> 4) & 15;
    device.dsp_count = (board[1] >> 8) & 255;
    if (!(board[0] >> 31) || architecture != 1) return -1;
    if (product == UA_USB_OCTO && family == 13 && device.dsp_count == 8)
        device.device_type = 17;
    else if (product == UA_USB_TWIN && family == 12 && device.dsp_count == 2)
        device.device_type = 16;
    else
        return -1;
    for (unsigned i = 0; i < device.dsp_count; ++i) {
        if (identify_dsp(read_words, context, i, &device.dsps[i])) return -1;
        device.dsps[i].architecture = architecture;
        if (product == UA_USB_OCTO && architecture == 1) {
            uint16_t address = (uint16_t)(0x1000 + i * 0x200 + 0xf2);
            if (read_words(context, address, &device.dsps[i].property10, 1)) return -1;
            device.dsps[i].has_property10 = 1;
        }
    }
    *result = device;
    return 0;
}

int ua_usb_dsp_property(const UAUsbDSP *dsp, unsigned property, void *out, unsigned size)
{
    if (!dsp || !out || size < 4) return -8;
    switch (property) {
        case 0:
            __builtin_memcpy(out, &dsp->meter_word, 4);
            return 0;
        case 2: {
            uint32_t state = dsp->status ? 2 : 0;
            __builtin_memcpy(out, &state, 4);
            return 0;
        }
        case 9: {
            uint32_t value = 0;
            __builtin_memcpy(out, &value, sizeof(value));
            return 0;
        }
        case 10:
            if (!dsp->has_property10) return -17;
            __builtin_memcpy(out, &dsp->property10, 4);
            return 0;
        case 12: {
            // UAD2Usb.sys 0x140008640, queried by CUAD2Device::_connectToDsps.
            uint32_t value = 1;
            __builtin_memcpy(out, &value, sizeof(value));
            return 0;
        }
        case 3:
            __builtin_memcpy(out, &dsp->status, 4);
            return 0;
        case 1:
            __builtin_memcpy(out, &dsp->architecture, sizeof(uint32_t));
            return 0;
        case 6:
            if (size < sizeof(dsp->pools)) return -22;
            __builtin_memcpy(out, &dsp->pools, sizeof(dsp->pools));
            return 0;
        case 7:
            __builtin_memcpy(out, &dsp->property7, sizeof(uint32_t));
            return 0;
        case 8:
            __builtin_memcpy(out, &dsp->index, sizeof(uint32_t));
            return 0;
        default:
            return -8;
    }
}

/* Populate only the hardware/ABI fields. The caller owns the runtime fields,
   including real authorisation state and the allocator-enable flag. */
int ua_usb_device_identity(const UAUsbDevice *device, void *device_info, unsigned size)
{
    if (!device || !device_info || size != 0xa4 || !device->hardware_id ||
        (device->device_type != 16 && device->device_type != 17) ||
        !device->dsp_count || device->dsp_count > UA_MAX_DSPS)
        return -8;
    uint8_t *record = device_info;
    uint32_t head[] = {0xa4, device->device_type, device->dsps[0].architecture, device->dsp_count};
    uint32_t version[] = {0x0c0001d0, device->fpga_revision, device->firmware, device->hardware_revision};
    __builtin_memcpy(record, head, sizeof(head));
    __builtin_memcpy(record + 0x14, &device->hardware_id, 8);
    __builtin_memcpy(record + 0x1c, version, sizeof(version));
    __builtin_memset(record + 0x2c, 0, 40);
    if (device->device_type == 17)
        __builtin_memcpy(record + 0x2c, "UAD-2 Satellite USB OCTO", sizeof("UAD-2 Satellite USB OCTO"));
    else
        __builtin_memcpy(record + 0x2c, "Apollo Twin USB DUO", sizeof("Apollo Twin USB DUO"));
    __builtin_memcpy(record + 0x54, device->serial, sizeof(device->serial));
    __builtin_memcpy(record + 0x90, &device->capabilities, 4);
    // Mixer Engine indexes Apollo audio units by this second identity field.
    // CPcieDevice::_readHwid reads the same low/high words as USB 0x100c/d.
    uint64_t mixer_guid = device->device_type == 16 ? device->hardware_id : 0;
    __builtin_memcpy(record + 0x94, &mixer_guid, sizeof(mixer_guid));
    return 0;
}

/* CResourcePool::Initialize rounds capacity down and the scratch reservation
   up to even words. GetDSPInfo reports usable, used and scratch separately. */
int ua_usb_verify_pool_info(const UAUsbDSP *chip, const uint32_t info[20])
{
    if (!chip || !info || info[0] != 80 || info[2] != chip->architecture) return -1;
    const unsigned starts[4] = {5, 7, 10, 13};
    for (unsigned i = 0; i < 4; ++i) {
        unsigned start = starts[i];
        uint32_t total = chip->pools.sizes[i] & ~1u;
        uint32_t reserve = i ? info[start + 2] : 0;
        if (reserve > total || info[start] != total - reserve ||
            info[start + 1] > info[start]) return -1;
    }
    return 0;
}
