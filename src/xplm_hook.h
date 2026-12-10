#ifndef XPLM_HOOK__H
#define XPLM_HOOK__H

#include <stdbool.h>

bool xplm_speak_hook_install(const void *xplm_speak_wrapper);
void xplm_speak_hook_remove(void);

#endif
