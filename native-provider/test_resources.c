#include "usb_device.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Distinct pool sizes, bases and reserves catch accidental changes to ABI ordering. */
typedef struct { unsigned cores, family; int fail_at; unsigned reads; } Fixture;
static int read_fixture(void *ctx, uint16_t addr, uint32_t *words, unsigned count)
{
    Fixture *dev = ctx;
    if ((int)dev->reads++ == dev->fail_at) return -1;
    if (addr == 0xc00 && count == 2) {
        words[0] = 0x80000001;
        words[1] = (dev->family << 20) | (dev->cores << 8) | 0x10;
        return 0;
    }
    if (addr == 0x100c && count == 2) { words[0] = 12; words[1] = 34; return 0; }
    if (addr == 0x1001 && count == 2) { words[0] = 10; words[1] = 42; return 0; }
    if (addr == 0x1008 && count == 4) { memset(words, 65, 16); return 0; }
    assert(addr >= 0x1000);
    unsigned i = (addr - 0x1000) / 0x200;
    assert(i < dev->cores);
    switch ((addr - 0x1000) % 0x200) {
        case 0:
            assert(count == 4);
            words[0] = 0x100u | i; words[3] = i*3;
            return 0;
        case 4:
            assert(count == 4);
            for (unsigned r = 0; r < 4; ++r) words[r] = 100 + 10*i + r;
            return 0;
        case 0x61:
            assert(count == 7);
            for (unsigned r = 0; r < 7; ++r) words[r] = r + 1;
            return 0;
        case 0xf2:
            assert(count == 1 && dev->cores == 8);
            words[0] = 2000 + i;
            return 0;
        case 0x68:
            assert(count == 2);
            words[0] = 1000 + i;
            words[1] = 0x1a03;
            return 0;
    }
    return -1;
}

int main(void)
{
    for (unsigned cores = 2; cores <= 8; cores += 6) {
        uint16_t product = cores == 2 ? UA_USB_TWIN : UA_USB_OCTO;
        Fixture f = {cores, cores == 2 ? 12U : 13U, -1, 0};
        UAUsbDevice dev;
        assert(ua_usb_identify(product, read_fixture, &f, &dev) == 0);
        assert(dev.hardware_id == ((uint64_t)34 << 32 | 12));
        assert(dev.dsp_count == cores);
        uint32_t info[41];
        memset(info, 0xa5, sizeof(info));
        assert(!ua_usb_device_identity(&dev, info, sizeof(info)));
        assert(info[0] == 164 && info[1] == dev.device_type && info[2] == 1 && info[3] == cores);
        assert(info[4] == 0xa5a5a5a5 && info[5] == 12 && info[6] == 34);
        assert(info[7] == 0x0c0001d0 && info[9] == 42 && info[10] == 10);
        assert(info[0x7c / 4] == 0xa5a5a5a5);
        assert(info[0x94 / 4] == (cores == 2 ? 12u : 0u));
        assert(info[0x98 / 4] == (cores == 2 ? 34u : 0u));
        const unsigned reads = f.reads;
        for (unsigned i = 0; i < cores; ++i) {
            uint32_t base = 100 + 10*i;
            uint32_t expected[11] = {base,base+2,base+1,base+3, 1,3,2,4, 6,5,7};
            uint32_t dsp_info[20] = {80, 0, 1};
            const unsigned starts[] = {5, 7, 10, 13};
            for (unsigned pool = 0; pool < 4; ++pool) {
                unsigned start = starts[pool];
                unsigned reserve = pool ? (expected[7 + pool] + 1) & ~1u : 0;
                dsp_info[start] = (expected[pool] & ~1u) - reserve;
                if (pool) dsp_info[start + 2] = reserve;
            }
            assert(!ua_usb_verify_pool_info(&dev.dsps[i], dsp_info));
            ++dsp_info[13];
            assert(ua_usb_verify_pool_info(&dev.dsps[i], dsp_info));
            uint32_t property[11];
            assert(!ua_usb_dsp_property(&dev.dsps[i], 6, property, sizeof(property)));
            assert(!memcmp(property, expected, sizeof(property)));
            assert(ua_usb_dsp_property(&dev.dsps[i], 6, property, 40) == -22);
            assert(!ua_usb_dsp_property(&dev.dsps[i], 0, property, 4) && property[0] == i*3);
            assert(!ua_usb_dsp_property(&dev.dsps[i], 2, property, 4) && property[0] == (i ? 2u : 0u));
            assert(!ua_usb_dsp_property(&dev.dsps[i], 3, property, 4) && property[0] == i);
            assert(!ua_usb_dsp_property(&dev.dsps[i], 1, property, 4) && property[0] == 1);
            assert(!ua_usb_dsp_property(&dev.dsps[i], 12, property, 4) && property[0] == 1);
            if (cores == 8) assert(!ua_usb_dsp_property(&dev.dsps[i], 10, property, 4) && property[0] == 2000+i);
            assert(!ua_usb_dsp_property(&dev.dsps[i], 7, property, 4) && property[0] == 1000+i);
            assert(!ua_usb_dsp_property(&dev.dsps[i], 8, property, 4) && property[0] == i);
        }
        UAUsbDevice initial;
        memset(&initial, 0xa5, sizeof(initial));
        for (unsigned n = 0; n < reads; ++n) {
            memcpy(&dev, &initial, sizeof(dev));
            f.reads = 0;
            f.fail_at = (int)n;
            assert(ua_usb_identify(product, read_fixture, &f, &dev) != 0);
            assert(!memcmp(&dev, &initial, sizeof(dev)));
        }
        f.fail_at = -1;
        f.cores = 9;
        assert(ua_usb_identify(product, read_fixture, &f, &dev) != 0);
    }
    puts("Resource layout and interrupted discovery passed for OCTO and Twin");
}
