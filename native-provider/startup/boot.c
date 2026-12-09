// One callback per USB service arrival, including services already present at launch.
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <os/log.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ROOT "/Library/Application Support/ApolloUSBResearch/Startup"
typedef struct { uint32_t address, offset; uint16_t length; } Chunk;
typedef struct {
    const char *file;
    int boot, live;
    unsigned size, entry;
    uint8_t hash[CC_SHA256_DIGEST_LENGTH];
    const Chunk *chunks;
    unsigned count;
} Model;
#include "plans.h"

typedef struct { const Model *model; bool boot; io_iterator_t iter; } Match;
static char session[64];
static os_log_t logbook;
static bool inspect;
static int firmwareDir;

static uint8_t *image(const Model *m) {
    int fd = openat(firmwareDir, m->file, O_RDONLY | O_NOFOLLOW);
    struct stat st;
    uint8_t *data = NULL, digest[CC_SHA256_DIGEST_LENGTH];
    if (fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size == m->size) {
        data = malloc(m->size);
        size_t used = 0;
        while (data && used < m->size) {
            ssize_t n = read(fd, data + used, m->size - used);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            used += (size_t)n;
        }
        if (used != m->size || memcmp(CC_SHA256(data, m->size, digest), m->hash, sizeof(digest))) {
            free(data);
            data = NULL;
        }
    }
    if (fd >= 0) close(fd);
    return data;
}

static IOReturn ram(IOUSBDeviceInterface500 **dev, uint32_t addr, void *data, uint16_t len) {
    IOUSBDevRequestTO req = {.bmRequestType=0x40, .bRequest=0xa0, .wValue=(uint16_t)addr,
        .wIndex=addr >> 16, .wLength=len, .pData=data, .noDataTimeout=4000, .completionTimeout=4000};
    IOReturn rc = (*dev)->DeviceRequestTO(dev, &req);
    return !rc && req.wLenDone != len ? kIOReturnUnderrun : rc;
}

static void initialize(io_service_t service, const Model *m, uint64_t id) {
    uint8_t *data = image(m);
    if (!data) {
        os_log_error(logbook,"Invalid or missing original image %{public}s",m->file);
        return;
    }
    IOCFPlugInInterface **plugin = NULL;
    IOUSBDeviceInterface500 **dev = NULL;
    SInt32 score;
    IOReturn rc = IOCreatePlugInInterfaceForService(service,kIOUSBDeviceUserClientTypeID,
                         kIOCFPlugInInterfaceID,&plugin,&score);
    if (!rc && plugin) {
        rc = (*plugin)->QueryInterface(plugin,CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID500),(LPVOID *)&dev);
        (*plugin)->Release(plugin);
    }
    if (!rc && dev) {
        UInt16 vid=0, pid=0;
        rc=(*dev)->GetDeviceVendor(dev,&vid);
        if (!rc) rc=(*dev)->GetDeviceProduct(dev,&pid);
        if (!rc && (vid!=vendor || pid!=m->boot)) rc=kIOReturnNoDevice;
        if (!rc) rc=(*dev)->USBDeviceOpen(dev);
    }
    if (rc || !dev) {
        os_log_error(logbook,"Bootloader %{public}s could not open exclusively: %#x",m->file,rc);
        goto done;
    }
    // Keep the claim through a job restart or a partial transfer. A physical
    // reconnection creates a new registry ID. A reboot creates a new session.
    char claim[180];
    snprintf(claim,sizeof(claim),"/private/var/run/apollo-usb-%s-%llx",session,id);
    int claimfd=open(claim,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
    if (claimfd<0) {
        os_log_error(logbook,"Skipping previously claimed or unavailable attachment %{public}s errno %d",claim,errno);
        goto closed;
    }
    close(claimfd);
    for (unsigned i=0; i<m->count && !rc; ++i) {
        const Chunk *c=&m->chunks[i];
        for (unsigned j=0; j<repetitions && !rc; ++j)
            rc=ram(dev,c->address,data+c->offset,c->length);
        if (rc) os_log_error(logbook,"RAM transfer %{public}s chunk %u failed %#x",m->file,i,rc);
    }
    if (!rc) {
        rc=ram(dev,m->entry,NULL,0);
        os_log(logbook,"Volatile entry request %{public}s id %llx returned %#x; waiting for operational arrival",m->file,id,rc);
    }
closed:
    (*dev)->USBDeviceClose(dev);
done:
    if (dev) (*dev)->Release(dev);
    free(data);
}

static void arrived(void *context, io_iterator_t iterator) {
    Match *m=context;
    io_service_t service;
    while ((service=IOIteratorNext(iterator))) {
        uint64_t id=0;
        int location=0;
        CFTypeRef loc=IORegistryEntryCreateCFProperty(service,CFSTR("locationID"),kCFAllocatorDefault,0);
        if (loc && CFGetTypeID(loc)==CFNumberGetTypeID()) CFNumberGetValue(loc,kCFNumberIntType,&location);
        if (loc) CFRelease(loc);
        if (!IORegistryEntryGetRegistryEntryID(service,&id)) {
            unsigned pid=m->boot?m->model->boot:m->model->live;
            os_log(logbook,"USB arrival PID %04x port %08x registry %llx",pid,location,id);
            if (inspect) printf("PID %04x port %08x registry %llx\n",pid,location,id);
            else if (m->boot) initialize(service,m->model,id);
        }
        IOObjectRelease(service);
    }
}

int main(int argc,char **argv) {
    bool check=argc==3 && !strcmp(argv[1],"--check-images");
    inspect=argc==2 && !strcmp(argv[1],"--inventory");
    if (argc!=1 && !inspect && !check) return 2;
    logbook=os_log_create("local.research.ApolloUSBBoot","startup");
    if (!inspect) {
        firmwareDir=open(check?argv[2]:ROOT "/Firmware",O_RDONLY|O_DIRECTORY|O_NOFOLLOW);
        if (firmwareDir<0) { perror("firmware directory"); return 1; }
    }
    if (check) {
        for (size_t i=0;i<sizeof(models)/sizeof(*models);i++) {
            uint8_t *data=image(&models[i]);
            if (!data) return 1;
            free(data);
            printf("Verified %s (%u chunks)\n",models[i].file,models[i].count);
        }
        return 0;
    }
    if (!inspect) {
        size_t n=sizeof(session);
        if (sysctlbyname("kern.bootsessionuuid",session,&n,NULL,0) || !n || n>sizeof(session)) return 1;
        int fd=open(ROOT "/loader.lock",O_RDONLY|O_NOFOLLOW);
        if (fd<0 || flock(fd,LOCK_EX|LOCK_NB)) { perror("loader ownership"); return 1; }
    }
    IONotificationPortRef port=IONotificationPortCreate(kIOMainPortDefault);
    if (!port) return 1;
    CFRunLoopAddSource(CFRunLoopGetCurrent(),IONotificationPortGetRunLoopSource(port),kCFRunLoopDefaultMode);
    Match matches[2*sizeof(models)/sizeof(*models)]={0};
    for (size_t i=0; i<sizeof(matches)/sizeof(*matches); ++i) {
        Match *m=&matches[i]; m->model=&models[i/2]; m->boot=(i%2)==0;
        int pid=m->boot?m->model->boot:m->model->live;
        CFMutableDictionaryRef match=IOServiceMatching("IOUSBHostDevice");
        CFNumberRef vid=CFNumberCreate(NULL,kCFNumberIntType,&vendor);
        CFNumberRef product=CFNumberCreate(NULL,kCFNumberIntType,&pid);
        CFDictionarySetValue(match,CFSTR("idVendor"),vid);
        CFDictionarySetValue(match,CFSTR("idProduct"),product);
        CFRelease(vid); CFRelease(product);
        if (IOServiceAddMatchingNotification(port,kIOFirstMatchNotification,match,arrived,m,&m->iter)) return 1;
        arrived(m,m->iter);
    }
    if (!inspect) CFRunLoopRun();
    for (size_t i=0;i<sizeof(matches)/sizeof(*matches);++i) IOObjectRelease(matches[i].iter);
    IONotificationPortDestroy(port);
    return 0;
}
