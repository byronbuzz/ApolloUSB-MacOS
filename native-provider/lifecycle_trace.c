/* Linked only into the standalone client. Forward every request unchanged.
   Log transport and UA statuses, never module data or authorisation replies. */
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* This diagnostic snapshots the native allocator at
   synchronous allocation/release boundaries. No USB interface is opened. */
typedef struct { uint32_t used[8][4]; } Pools;
static Pools baseline;
static int haveBaseline;
static uint32_t boardSlot, coreCount;
static const char *boardName;

static int findTestBoard(io_connect_t c)
{
    const char *choice = getenv("UA_TEST_BOARD");
    const int twin = choice && !strcmp(choice, "twin");
    if (choice && !twin && strcmp(choice, "octo")) return 0;
    boardName = twin ? "Twin" : "OCTO";
    coreCount = twin ? 2 : 8;
    for (uint32_t slot = 0; slot < 8; ++slot) {
        uint32_t d[42] = {0};
        size_t size = sizeof(d);
        if (!IOConnectCallStructMethod(c, 111, &slot, sizeof(slot), d, &size) &&
            size == sizeof(d) && !d[0] && d[1] == 164 && d[2] == (twin ? 16u : 17u) && d[4] == coreCount) {
            boardSlot = slot;
            return 1;
        }
    }
    return 0;
}

static int snapshot(io_connect_t c, Pools *p)
{
    const unsigned fields[] = {6, 8, 11, 14};
    for (uint32_t core = 0; core < coreCount; ++core) {
        uint32_t req[] = {boardSlot, core, 0}, reply[42] = {0};
        size_t size = sizeof(reply);
        if (IOConnectCallStructMethod(c, 112, req, sizeof(req), reply, &size) ||
            size != sizeof(reply) || reply[0] || reply[1] != 80) return 0;
        for (unsigned i = 0; i < 4; ++i)
            p->used[core][i] = reply[1 + fields[i]];
    }
    return 1;
}

static void comparePools(io_connect_t c, const char *phase)
{
    Pools current;
    if (!haveBaseline || !snapshot(c, &current)) {
        fprintf(stderr, "%s: resource snapshot unavailable\n", phase);
        return;
    }
    unsigned changed = 0;
    for (unsigned core = 0; core < coreCount; ++core) {
        const uint32_t *now = current.used[core], *before = baseline.used[core];
        if (!memcmp(now, before, sizeof(current.used[core]))) continue;
        ++changed;
        fprintf(stderr, "%s: core index %u used-word deltas", phase, core);
        for (unsigned i = 0; i < 4; ++i)
            fprintf(stderr, " %+lld", (long long)now[i] - before[i]);
        fputc('\n', stderr);
    }
    fprintf(stderr, "%s: %u of %u %s cores differ from baseline\n", phase, changed, coreCount, boardName);
}

static kern_return_t observe(io_connect_t c,uint32_t s,const void *in,size_t n,
                             void *out,size_t *outSize)
{
    if (s == 113 && !haveBaseline) haveBaseline = findTestBoard(c) && snapshot(c, &baseline);
    kern_return_t kr = IOConnectCallStructMethod(c,s,in,n,out,outSize);
    if (s == 108 && !kr && in && n == 8 && out && outSize && *outSize == 20) {
        uint32_t req[2];
        memcpy(req, in, sizeof(req));
        if (req[0] == UINT32_MAX && findTestBoard(c)) {
            req[0] = boardSlot;
            uint32_t auth[5];
            size_t bytes = sizeof(auth);
            if (!IOConnectCallStructMethod(c, 108, req, sizeof(req), auth, &bytes) &&
                bytes == sizeof(auth) && auth[0] == 0x800u + req[1])
                fprintf(stderr, "Physical %s auth: index %u state %u\n", boardName, req[1], auth[1]);
        }
    }
    if (s==113 || (s>=117 && s<=119)) {
        size_t bytes = !kr && outSize ? *outSize : 0;
        size_t offset = s==113 ? 4 : 0;
        int32_t result = 0;
        if (out && bytes >= offset+4) {
            memcpy(&result,(const char*)out+offset,4);
            fprintf(stderr,"UA selector %u in %zu out %zu kernel %#x UA %d\n",s,n,bytes,kr,result);
        } else fprintf(stderr,"UA selector %u in %zu out %zu kernel %#x\n",s,n,bytes,kr);
    }
    if (s == 113 || s == 117) comparePools(c, s == 113 ? "Allocated" : "Released");
    return kr;
}
__attribute__((used,section("__DATA,__interpose")))
static const struct { const void *replacement,*original; } record =
    {(const void*)observe,(const void*)IOConnectCallStructMethod};
