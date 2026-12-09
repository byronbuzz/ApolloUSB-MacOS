#include <mach/kmod.h>

/* Offline linker fixture. There is no matched service for this bundle. */
static kern_return_t start(kmod_info_t *info, void *argument)
{
    (void) info;
    (void) argument;
    return KERN_NOT_SUPPORTED;
}
static kern_return_t stop(kmod_info_t *info, void *argument)
{
    (void) info;
    (void) argument;
    return KERN_SUCCESS;
}
KMOD_EXPLICIT_DECL(local.research.UADUSBProvider, "0.1.0", start, stop)
