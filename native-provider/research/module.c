#include <mach/kmod.h>

// The kernel loader runs the IOKit metaclass constructors. Use the SDK's
// normal kmod entry points for this IOKit-only driver.
extern kmod_start_func_t _start;
extern kmod_stop_func_t _stop;
kmod_start_func_t * _realmain = 0;
kmod_stop_func_t * _antimain = 0;
KMOD_EXPLICIT_DECL(local.research.UADUSBProvider, "0.5.8", _start, _stop)
