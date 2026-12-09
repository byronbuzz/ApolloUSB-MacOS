#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "usb_registry.h"

/* Direct client of UAD 12.0. No SDK, Audio Unit or Core Audio dependencies. */
static int read_board(uint16_t productID, UAUsbDevice *board)
{
    CFMutableDictionaryRef match = IOServiceMatching("IOUSBHostDevice");
    int vid = UA_USB_VENDOR, pid = productID;
    CFNumberRef vendor = CFNumberCreate(NULL, kCFNumberIntType, &vid);
    CFNumberRef product = CFNumberCreate(NULL, kCFNumberIntType, &pid);
    CFDictionarySetValue(match, CFSTR("idVendor"), vendor);
    CFDictionarySetValue(match, CFSTR("idProduct"), product);
    CFRelease(vendor);
    CFRelease(product);
    io_service_t usb = IOServiceGetMatchingService(kIOMainPortDefault, match);
    if (!usb) return 1;
    int rc = ua_usb_read_unit(usb, productID, board);
    IOObjectRelease(usb);
    return rc;
}

typedef struct {
    char magic[8];
    UAUsbDevice unit;
} BoardReference;

static int capture(const char *path, uint16_t productID)
{
    BoardReference ref = {.magic = "UA464v1"};
    if (read_board(productID, &ref.unit)) return 1;
    memset(ref.unit.serial, 0, sizeof(ref.unit.serial));
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) { perror(path); return 1; }
    int ok = write(fd, &ref, sizeof(ref)) == sizeof(ref);
    if (close(fd)) ok = 0;
    if (!ok) unlink(path);
    return !ok;
}

static int read_reference(const char *path, uint16_t productID, UAUsbDevice *board)
{
    FILE *file = fopen(path, "rb");
    if (!file) { perror(path); return 1; }
    BoardReference ref;
    int ok = fread(&ref, sizeof(ref), 1, file) == 1 && fgetc(file) == EOF &&
             !ferror(file) && !memcmp(ref.magic, "UA464v1", 8) &&
             ref.unit.hardware_id && ((productID == UA_USB_OCTO && ref.unit.dsp_count == 8 && ref.unit.device_type == 17) ||
             (productID == UA_USB_TWIN && ref.unit.dsp_count == 2 && ref.unit.device_type == 16));
    fclose(file);
    if (ok) *board = ref.unit;
    return !ok;
}

static int verify_board(io_connect_t c, unsigned devices, const char *reference, uint16_t productID)
{
    if (!devices || devices > 8) return 1;
    UAUsbDevice board;
    if (reference ? read_reference(reference, productID, &board) : read_board(productID, &board)) return 1;
    for (uint32_t slot = 0; slot < 8; ++slot) {
        uint32_t device[42] = {0};
        size_t size = sizeof(device);
        if (IOConnectCallStructMethod(c, 111, &slot, sizeof(slot), device, &size) ||
            size != sizeof(device) || device[0] || device[1] != 164) continue;
        uint64_t uid;
        memcpy(&uid, &device[6], sizeof(uid));
        if (uid != board.hardware_id) continue;
        if (device[2] != board.device_type || device[4] != board.dsp_count ||
            device[10] != board.firmware) return 1;
        for (unsigned core = 0; core < board.dsp_count; ++core) {
            uint32_t req[] = {slot, core, 0}, dsp[42] = {0};
            size = sizeof(dsp);
            if (IOConnectCallStructMethod(c, 112, req, sizeof(req), dsp, &size) ||
                size != sizeof(dsp) || dsp[0] || ua_usb_verify_pool_info(&board.dsps[core], dsp + 1)) {
                fprintf(stderr, "Native pool verification failed on DSP %u\n", core);
                return 1;
            }
        }
        printf("Verified physical hardware ID, model %u and %u native DSP resource records\n", board.device_type, board.dsp_count);
        if (productID == UA_USB_TWIN) {
            uint64_t mixer_guid;
            memcpy(&mixer_guid, &device[1 + 0x94 / 4], sizeof(mixer_guid));
            if (mixer_guid != board.hardware_id) {
                fprintf(stderr, "Native Twin mixer GUID %s at device-info offset 0x94\n",
                        mixer_guid ? "mismatch" : "missing");
                return 1;
            }
            puts("Native mixer GUID matches physical Twin identity");
        }
        if (!device[1 + 0x7c / 4]) {
            fputs("Board is registered but allocation is disabled\n", stderr);
            return 1;
        }
        // Per-device GetPluginAuth returns program IDs based at 0x800.
        // The aggregate form uses different fields and cannot identify this board.
        uint32_t authRequest[] = {slot, 197}, auth[5] = {0};
        size = sizeof(auth);
        if (IOConnectCallStructMethod(c, 108, authRequest, sizeof(authRequest), auth, &size) ||
            size != sizeof(auth) || auth[0] != 0x800u + authRequest[1] || auth[1] != 0) {
            fputs("Expected native Distressor authorisation on this board was not confirmed\n", stderr);
            return 1;
        }
        if (productID == UA_USB_TWIN) {
            uint32_t req[] = {slot, 0x12}, reply[4] = {0};
            size = sizeof(reply);
            if (IOConnectCallStructMethod(c, 144, req, sizeof(req), reply, &size) ||
                size != sizeof(reply) || reply[0] || reply[1] != 0x01030003 ||
                reply[2] != 0x00010002 || reply[3] != 0x010303ec) {
                fputs("Twin FX3 version reply differs from the physical reference\n", stderr);
                return 1;
            }
            puts("Twin selector 144 returned all three expected USB firmware version words");
        }
        puts("Native allocation enabled and the physical board reports Distressor authorised");
        return 0;
    }
    return 1;
}

/* Build 464 returns a status word followed by the resource record. Slots
   can be sparse after reconnect. Only a complete inventory is comparable. */
static int print_resource_usage(io_connect_t c, unsigned expected)
{
    unsigned found=0;
    if (!expected || expected>8) return 1;
    for (uint32_t slot=0;slot<8 && found<expected;++slot) {
        uint32_t device[42]={0};
        size_t size=sizeof(device);
        if (IOConnectCallStructMethod(c,111,&slot,sizeof(slot),device,&size) ||
            size!=sizeof(device) || device[0] || device[1]!=164) continue;
        unsigned cores=device[4];
        if (!cores || cores>UA_MAX_DSPS) return 1;
        for (uint32_t core=0;core<cores;++core) {
            uint32_t req[]={slot,core,0}, reply[42]={0};
            size=sizeof(reply);
            if (IOConnectCallStructMethod(c,112,req,sizeof(req),reply,&size) ||
                size!=sizeof(reply) || reply[0] || reply[1]!=80) return 1;
            const uint32_t *record=reply+1;
            printf("slot=%u model=%u dsp=%u used=%u,%u,%u,%u\n",slot,device[2],core+1,
                   record[6],record[8],record[11],record[14]);
        }
        ++found;
    }
    return found!=expected;
}

static int verify_audio_service(io_connect_t c)
{
    // Build 464 DispatchGetAudioDeviceInfo returns the UA status first.
    int32_t status = -1;
    size_t bytes = sizeof(status);
    kern_return_t rc = IOConnectCallStructMethod(c, 158, NULL, 0, &status, &bytes);
    if (rc || bytes != sizeof(status)) {
        fprintf(stderr, "Selector 158 returned kernel status 0x%x and %zu bytes\n", rc, bytes);
        return 1;
    }
    printf("UAD2System selector 158 audio device status %d\n", status);
    return status != 0;
}

/* Slots can move after hotplug. Use the same model/count/GUID fields as
   verify_board and accept exactly one native Twin. Never probe a cached UID. */
static uint64_t registered_twin(io_connect_t c)
{
    uint64_t found = 0;
    for (uint32_t slot = 0; slot < 8; ++slot) {
        uint32_t device[42] = {0};
        size_t size = sizeof(device);
        if (IOConnectCallStructMethod(c,111,&slot,sizeof(slot),device,&size) ||
            size != sizeof(device) || device[0] || device[1] != 164 ||
            device[2] != 16 || device[4] != 2) continue;
        uint64_t uid, guid;
        memcpy(&uid, &device[6], sizeof(uid));
        memcpy(&guid, &device[1 + 0x94 / 4], sizeof(guid));
        if (!uid || uid != guid || found) return 0;
        found = uid;
    }
    return found;
}

static int twin_monitor_level(io_connect_t c,const char *reference)
{
    uint64_t uid;
    if (reference) {
        UAUsbDevice twin;
        if (read_reference(reference,UA_USB_TWIN,&twin)) return 1;
        uid = twin.hardware_id;
    } else {
        uid = registered_twin(c);
        if (!uid) return 1;
    }
    struct { uint64_t hwid; uint32_t count, offset; } request={uid,40,0};
    struct { int32_t status; uint32_t words[40]; } reply;
    size_t bytes=sizeof(reply);
    if (IOConnectCallStructMethod(c,136,&request,sizeof(request),&reply,&bytes) ||
        bytes!=sizeof(reply) || reply.status) return 1;
    uint32_t check=0;
    for (unsigned i=0;i<38;++i) check^=reply.words[i];
    unsigned raw=reply.words[2]&255u;
    if (check!=reply.words[38] || ~check!=reply.words[39] || raw>192) return 1;
    printf("%.1f\n",((int)raw-192)*0.5);
    return 0;
}

int main(int argc, char **argv)
{
    uint16_t productID = UA_USB_OCTO;
    if (argc > 1 && (!strcmp(argv[1], "--capture-twin") || !strcmp(argv[1], "--verify-twin")))
        productID = UA_USB_TWIN;
    if (argc == 3 && (!strcmp(argv[1], "--capture-octo") || !strcmp(argv[1], "--capture-twin")))
        return capture(argv[2], productID);
    int audio = argc == 2 && !strcmp(argv[1], "--audio-status");
    int usage = argc == 2 && !strcmp(argv[1], "--resource-usage");
    int monitor = (argc == 2 || argc == 3) && !strcmp(argv[1], "--twin-monitor-level");
    if (argc > 3 || (argc > 1 && !usage && !audio && !monitor && strcmp(argv[1], "--verify-octo") && strcmp(argv[1], "--verify-twin"))) return 2;
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault,
        IOServiceMatching("com_uaudio_driver_UAD2System"));
    if (!service) return 1;
    io_connect_t c = IO_OBJECT_NULL;
    kern_return_t rc = IOServiceOpen(service, mach_task_self(), 0, &c);
    IOObjectRelease(service);
    if (rc) {
        fprintf(stderr, "IOServiceOpen returned 0x%x\n", rc);
        return 1;
    }
    uint32_t info[10] = {0}, status = UINT32_MAX;
    char name[40] = "USB provider inventory";
    size_t bytes = sizeof(status);
    rc = IOConnectCallScalarMethod(c, 0, NULL, 0, NULL, NULL);
    if (!rc) rc = IOConnectCallStructMethod(c, 142, name, sizeof(name), &status, &bytes);
    if (!rc && (bytes != sizeof(status) || status)) rc = kIOReturnError;
    bytes = sizeof(info);
    if (!rc) rc = IOConnectCallStructMethod(c, 109, NULL, 0, info, &bytes);
    if (rc || bytes != sizeof(info) || info[0] != sizeof(info)) {
        IOServiceClose(c);
        fprintf(stderr, "Invalid system inventory, status 0x%x, bytes %zu\n", rc, bytes);
        return 1;
    }
    if (!monitor) printf("UAD2System selector 109: %u registered devices, API 0x%08x\n", info[1], info[2]);
    int failed = 0;
    if (monitor) failed = twin_monitor_level(c,argv[2]);
    else if (usage) failed = print_resource_usage(c,info[1]);
    else if (audio) failed = verify_audio_service(c);
    else if (argc > 1) {
        failed = verify_board(c, info[1], argc == 3 ? argv[2] : NULL, productID);
        if (failed) fputs("Native USB registration and resource records unverified\n", stderr);
    }
    IOServiceClose(c);
    return failed;
}
