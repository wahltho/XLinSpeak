#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "utils.h"
#include "xplm_hook.h"

typedef void (*xplm_speak_callback)(const char *text);

#define XPLM_WRAPPER_SCAN_SIZE 64
#define XPLM_HOOK_TABLE_MAX_OFFSET (1024 * 1024)

static xplm_speak_callback *speak_slot;
static xplm_speak_callback original_speak;

static bool address_is_writable(const void *address)
{
  FILE *maps = fopen("/proc/self/maps", "r");
  if(maps == NULL){
    return false;
  }

  uintptr_t target = (uintptr_t)address;
  unsigned long start;
  unsigned long end;
  char permissions[5];
  char line[512];
  bool writable = false;

  while(fgets(line, sizeof(line), maps) != NULL){
    if(sscanf(line, "%lx-%lx %4s", &start, &end, permissions) != 3){
      continue;
    }
    if(target >= (uintptr_t)start && target < (uintptr_t)end){
      writable = permissions[1] == 'w';
      break;
    }
  }

  fclose(maps);
  return writable;
}

static bool find_speak_slot(const uint8_t *wrapper,
                            xplm_speak_callback **result)
{
  /* XPLM_64.so dispatches public API calls through its writable gHooks table. */
  static const uint8_t prefix[] = {
    0x48, 0x8d, 0x05,             /* lea disp32(%rip), %rax */
    0x00, 0x00, 0x00, 0x00,
    0x48, 0x8b, 0x00              /* mov (%rax), %rax */
  };
  size_t i;

  if(wrapper == NULL || result == NULL){
    return false;
  }

  for(i = 0; i + 16 <= XPLM_WRAPPER_SCAN_SIZE; ++i){
    if(memcmp(wrapper + i, prefix, 3) != 0 ||
       memcmp(wrapper + i + 7, prefix + 7, 3) != 0){
      continue;
    }

    size_t offset_position;
    if(i + 17 <= XPLM_WRAPPER_SCAN_SIZE &&
       memcmp(wrapper + i + 10, "\x48\x8b\x80", 3) == 0){
      offset_position = 13; /* mov disp32(%rax), %rax */
    }else if(wrapper[i + 10] == 0xff && wrapper[i + 11] == 0xa0){
      offset_position = 12; /* jmp *disp32(%rax), XPLM 4.4 */
    }else{
      continue;
    }

    int32_t global_displacement;
    int32_t slot_offset;
    memcpy(&global_displacement, wrapper + i + 3,
           sizeof(global_displacement));
    memcpy(&slot_offset, wrapper + i + offset_position, sizeof(slot_offset));

    if(slot_offset < 0 || slot_offset > XPLM_HOOK_TABLE_MAX_OFFSET){
      continue;
    }

    uintptr_t global_address = (uintptr_t)(wrapper + i + 7) +
                               (intptr_t)global_displacement;
    uint8_t **hooks_global = (uint8_t **)global_address;
    uint8_t *hooks = *hooks_global;
    if(hooks == NULL){
      continue;
    }

    xplm_speak_callback *candidate =
      (xplm_speak_callback *)(hooks + slot_offset);
    if(((uintptr_t)candidate % sizeof(void *)) != 0 ||
       !address_is_writable(candidate)){
      continue;
    }

    *result = candidate;
    return true;
  }

  return false;
}

static void xplm_speak_bridge(const char *text)
{
  if(text != NULL){
    speech_say((char *)text);
  }
  if(original_speak != NULL){
    original_speak(text);
  }
}

bool xplm_speak_hook_install(const void *xplm_speak_wrapper)
{
  if(speak_slot != NULL){
    return true;
  }

  xplm_speak_callback *slot = NULL;
  if(!find_speak_slot((const uint8_t *)xplm_speak_wrapper, &slot)){
    xcDebug("XLinSpeak: Unsupported XPLMSpeakString wrapper.\n");
    return false;
  }

  xplm_speak_callback original =
    __atomic_load_n(slot, __ATOMIC_ACQUIRE);
  if(original == NULL || original == xplm_speak_bridge){
    xcDebug("XLinSpeak: Invalid XPLMSpeakString callback.\n");
    return false;
  }

  original_speak = original;
  speak_slot = slot;
  __atomic_store_n(speak_slot, xplm_speak_bridge, __ATOMIC_RELEASE);
  return true;
}

void xplm_speak_hook_remove(void)
{
  if(speak_slot == NULL){
    return;
  }

  xplm_speak_callback expected = xplm_speak_bridge;
  if(!__atomic_compare_exchange_n(speak_slot, &expected, original_speak,
                                  false, __ATOMIC_ACQ_REL,
                                  __ATOMIC_ACQUIRE)){
    xcDebug("XLinSpeak: XPLMSpeakString callback changed; not restoring it.\n");
  }

  speak_slot = NULL;
  original_speak = NULL;
}
