#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include "xplm_hook.h"

typedef void (*xplm_speak_callback)(const char *text);

struct wrapper_fixture {
  uint8_t wrapper[64];
  uint8_t *hooks;
  uint8_t table[0x500];
};

static int failures;
static int backend_calls;
static int original_calls;
static char last_text[64];

void xcDebug(const char *format, ...)
{
  (void)format;
}

void speech_say(char *text)
{
  ++backend_calls;
  snprintf(last_text, sizeof(last_text), "%s", text);
}

static void original_speak(const char *text)
{
  ++original_calls;
  snprintf(last_text, sizeof(last_text), "%s", text);
}

static xplm_speak_callback *build_wrapper(struct wrapper_fixture *fixture,
                                          int32_t slot_offset, int tail_jump)
{
  static const uint8_t first_bytes[] = {
    0x55, 0x48, 0x89, 0xe5, 0x48, 0x83, 0xec, 0x10,
    0x48, 0x89, 0x7d, 0xf8
  };
  const size_t pattern = tail_jump ? 0 : sizeof(first_bytes);
  int64_t displacement;
  int32_t displacement32;

  memset(fixture, 0, sizeof(*fixture));
  memset(fixture->wrapper, 0x90, sizeof(fixture->wrapper));
  if(!tail_jump){
    memcpy(fixture->wrapper, first_bytes, sizeof(first_bytes));
  }
  fixture->hooks = fixture->table;

  fixture->wrapper[pattern] = 0x48;
  fixture->wrapper[pattern + 1] = 0x8d;
  fixture->wrapper[pattern + 2] = 0x05;
  displacement = (uint8_t *)&fixture->hooks -
                 (fixture->wrapper + pattern + 7);
  displacement32 = (int32_t)displacement;
  if((int64_t)displacement32 != displacement){
    fprintf(stderr, "fixture displacement does not fit in disp32\n");
    ++failures;
    return NULL;
  }
  memcpy(fixture->wrapper + pattern + 3, &displacement32,
         sizeof(displacement32));

  fixture->wrapper[pattern + 7] = 0x48;
  fixture->wrapper[pattern + 8] = 0x8b;
  fixture->wrapper[pattern + 9] = 0x00;
  if(tail_jump){
    fixture->wrapper[pattern + 10] = 0xff;
    fixture->wrapper[pattern + 11] = 0xa0;
    memcpy(fixture->wrapper + pattern + 12, &slot_offset,
           sizeof(slot_offset));
  }else{
    fixture->wrapper[pattern + 10] = 0x48;
    fixture->wrapper[pattern + 11] = 0x8b;
    fixture->wrapper[pattern + 12] = 0x80;
    memcpy(fixture->wrapper + pattern + 13, &slot_offset,
           sizeof(slot_offset));
  }

  return (xplm_speak_callback *)(fixture->table + slot_offset);
}

static void expect_supported_wrapper(int32_t slot_offset, int tail_jump)
{
  struct wrapper_fixture fixture;
  xplm_speak_callback *slot = build_wrapper(&fixture, slot_offset, tail_jump);
  if(slot == NULL){
    return;
  }
  *slot = original_speak;

  backend_calls = 0;
  original_calls = 0;
  last_text[0] = '\0';

  if(!xplm_speak_hook_install(fixture.wrapper)){
    fprintf(stderr, "wrapper with slot 0x%x was not accepted\n", slot_offset);
    ++failures;
    return;
  }

  (*slot)("XLinSpeak hook test");
  if(backend_calls != 1 || original_calls != 1 ||
     strcmp(last_text, "XLinSpeak hook test") != 0){
    fprintf(stderr, "hook did not call backend and original callback\n");
    ++failures;
  }

  xplm_speak_hook_remove();
  if(*slot != original_speak){
    fprintf(stderr, "original callback was not restored\n");
    ++failures;
  }
}

int main(void)
{
  uint8_t unsupported[64] = {0};

  expect_supported_wrapper(0x1c8, 0); /* XPLM 4.2 */
  expect_supported_wrapper(0x410, 0); /* XPLM 4.3 */
  expect_supported_wrapper(0x488, 1); /* XPLM 4.4 / X-Plane 12.4.5b1 */

  if(xplm_speak_hook_install(unsupported)){
    fprintf(stderr, "unsupported wrapper was accepted\n");
    ++failures;
    xplm_speak_hook_remove();
  }

  if(failures != 0){
    return 1;
  }

  puts("XPLMSpeakString hook regression tests passed");
  return 0;
}
