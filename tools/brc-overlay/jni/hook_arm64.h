#ifndef BRC_HOOK_ARM64_H
#define BRC_HOOK_ARM64_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*a64_log_fn)(const char* tag, const char* fmt, ...);

void a64_hook_set_logger(a64_log_fn fn);
int a64_hook_function(void* target, void* detour, void** orig_out, const char* name);
int a64_hook_il2cpp_method(void* method_info, void* detour, void** orig_out, const char* name);
int a64_hook_count(void);

#ifdef __cplusplus
}
#endif

#endif
