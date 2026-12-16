#include <jni.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>

typedef void* (*fn_domain_get)(void);
typedef void* (*fn_thread_current)(void);
typedef void* (*fn_thread_attach)(void* domain);
typedef const void** (*fn_domain_get_assemblies)(const void* domain, size_t* size);
typedef const void* (*fn_assembly_get_image)(const void* assembly);
typedef void* (*fn_class_from_name)(const void* image, const char* ns, const char* name);
typedef void* (*fn_class_get_method)(void* klass, const char* name, int argsCount);
typedef void* (*fn_class_get_field)(void* klass, const char* name);
typedef void  (*fn_field_static_get_value)(void* field, void* value);
typedef void  (*fn_field_set_value)(void* obj, void* field, void* value);
typedef void* (*fn_runtime_invoke)(void* method, void* obj, void** params, void** exc);
typedef void* (*fn_resolve_icall)(const char* name);

typedef float (*fn_get_axis_raw)(void* il2cpp_str);
typedef uint8_t (*fn_get_mouse_present)(void);

static int g_syms_ok = 0;
static int g_classes_ok = 0;
static int g_mouse_hooks_installed = 0;
static int g_diag_flags = 0;

static fn_domain_get s_domain_get = NULL;
static fn_thread_current s_thread_current = NULL;
static fn_thread_attach s_thread_attach = NULL;
static fn_domain_get_assemblies s_get_assemblies = NULL;
static fn_assembly_get_image s_asm_get_image = NULL;
static fn_class_from_name s_class_from_name = NULL;
static fn_class_get_method s_class_get_method = NULL;
static fn_class_get_field s_class_get_field = NULL;
static fn_field_static_get_value s_field_static_get = NULL;
static fn_field_set_value s_field_set = NULL;
static fn_runtime_invoke s_runtime_invoke = NULL;
static fn_resolve_icall s_resolve_icall = NULL;

static void* g_domain = NULL;
static void* g_shared_field = NULL;
static void* g_enabled_field = NULL;
static void* g_set_axis_method = NULL;
static void* g_shared_obj = NULL;

static pthread_mutex_t g_cam_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_mouse_hook_active = 0;
static float g_cam_dx_rw = 0.0f;
static float g_cam_dy_rw = 0.0f;
static float g_cam_dx_std = 0.0f;
static float g_cam_dy_std = 0.0f;

static fn_get_axis_raw g_orig_get_axis_raw = NULL;
static fn_get_mouse_present g_orig_get_mouse_present = NULL;

static int str_eq_ascii(void* str_obj, const char* ascii, int expected_len) {
    if (!str_obj) return 0;
    const uint8_t* p = (const uint8_t*)str_obj;
    int32_t len = *(const int32_t*)(p + 0x10);
    if (len != expected_len) return 0;
    const uint16_t* ch = (const uint16_t*)(p + 0x14);
    for (int i = 0; i < expected_len; i++) {
        if (ch[i] != (uint16_t)(uint8_t)ascii[i]) return 0;
    }
    return 1;
}

static float hook_get_axis_raw(void* str_obj) {
    __atomic_fetch_or(&g_diag_flags, 1 << 8, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_mouse_hook_active, __ATOMIC_ACQUIRE)) {
        if (str_eq_ascii(str_obj, "MouseAxis1", 10)) {
            __atomic_fetch_or(&g_diag_flags, 1 << 6, __ATOMIC_RELAXED);
            pthread_mutex_lock(&g_cam_lock);
            float d = g_cam_dx_rw;
            g_cam_dx_rw = 0.0f;
            pthread_mutex_unlock(&g_cam_lock);
            if (d != 0.0f) return d;
        } else if (str_eq_ascii(str_obj, "MouseAxis2", 10)) {
            __atomic_fetch_or(&g_diag_flags, 1 << 6, __ATOMIC_RELAXED);
            pthread_mutex_lock(&g_cam_lock);
            float d = g_cam_dy_rw;
            g_cam_dy_rw = 0.0f;
            pthread_mutex_unlock(&g_cam_lock);
            if (d != 0.0f) return d;
        } else if (str_eq_ascii(str_obj, "Mouse X", 7)) {
            __atomic_fetch_or(&g_diag_flags, 1 << 7, __ATOMIC_RELAXED);
            pthread_mutex_lock(&g_cam_lock);
            float d = g_cam_dx_std;
            g_cam_dx_std = 0.0f;
            pthread_mutex_unlock(&g_cam_lock);
            if (d != 0.0f) return d;
        } else if (str_eq_ascii(str_obj, "Mouse Y", 7)) {
            __atomic_fetch_or(&g_diag_flags, 1 << 7, __ATOMIC_RELAXED);
            pthread_mutex_lock(&g_cam_lock);
            float d = g_cam_dy_std;
            g_cam_dy_std = 0.0f;
            pthread_mutex_unlock(&g_cam_lock);
            if (d != 0.0f) return d;
        }
    }
    fn_get_axis_raw orig = __atomic_load_n(&g_orig_get_axis_raw, __ATOMIC_ACQUIRE);
    return orig ? orig(str_obj) : 0.0f;
}

static uint8_t hook_get_mouse_present(void) {
    if (__atomic_load_n(&g_mouse_hook_active, __ATOMIC_ACQUIRE)) {
        return 1;
    }
    fn_get_mouse_present orig = __atomic_load_n(&g_orig_get_mouse_present, __ATOMIC_ACQUIRE);
    return orig ? orig() : 1;
}

static void** find_icall_slot(void* method) {
    if (!method) return NULL;
    uintptr_t code = *(const uintptr_t*)method;
    if (code < 0x10000u) return NULL;
    const uint32_t* ins = (const uint32_t*)code;
    uintptr_t adrp_page[32];
    int adrp_valid[32];
    for (int r = 0; r < 32; r++) adrp_valid[r] = 0;

    for (int i = 0; i < 16; i++) {
        uint32_t w = ins[i];
        if ((w & 0x9F000000u) == 0x90000000u) {
            int rd = (int)(w & 31u);
            int64_t immlo = (w >> 29) & 3u;
            int64_t immhi = (w >> 5) & 0x7FFFFu;
            int64_t imm = (immhi << 2) | immlo;
            if (imm & (1LL << 20)) imm |= ~((1LL << 21) - 1);
            uintptr_t pc = code + (uintptr_t)i * 4u;
            adrp_page[rd] = (pc & ~(uintptr_t)0xFFFull) + (uintptr_t)(imm << 12);
            adrp_valid[rd] = 1;
        } else if ((w & 0xFFC00000u) == 0xF9400000u) {
            int rn = (int)((w >> 5) & 31u);
            int imm12 = (int)((w >> 10) & 0xFFFu);
            if (adrp_valid[rn] && imm12 != 0) {
                return (void**)(adrp_page[rn] + (uintptr_t)imm12 * 8u);
            }
        }
    }
    return NULL;
}

static void install_mouse_hooks(const void** asms, size_t count) {
    if (g_mouse_hooks_installed) return;
    void* input_klass = NULL;
    for (size_t i = 0; i < count; i++) {
        const void* img = s_asm_get_image(asms[i]);
        if (!img) continue;
        input_klass = s_class_from_name(img, "UnityEngine", "Input");
        if (input_klass) break;
    }
    if (!input_klass) return;
    __atomic_fetch_or(&g_diag_flags, 1 << 2, __ATOMIC_RELAXED);

    void* m_axis = s_class_get_method(input_klass, "GetAxisRaw", 1);
    void** slot_axis = find_icall_slot(m_axis);
    if (slot_axis && (uintptr_t)slot_axis > 0x10000u) {
        __atomic_fetch_or(&g_diag_flags, 1 << 3, __ATOMIC_RELAXED);
        void* cur = __atomic_load_n(slot_axis, __ATOMIC_ACQUIRE);
        if (!cur && s_resolve_icall) {
            cur = s_resolve_icall("UnityEngine.Input::GetAxisRaw(System.String)");
        }
        if (cur && cur != (void*)hook_get_axis_raw) {
            __atomic_store_n(&g_orig_get_axis_raw, (fn_get_axis_raw)cur, __ATOMIC_RELEASE);
            __atomic_store_n(slot_axis, (void*)hook_get_axis_raw, __ATOMIC_RELEASE);
        }
    }

    void* m_pres = s_class_get_method(input_klass, "get_mousePresent", 0);
    void** slot_pres = find_icall_slot(m_pres);
    if (slot_pres && (uintptr_t)slot_pres > 0x10000u) {
        void* cur = __atomic_load_n(slot_pres, __ATOMIC_ACQUIRE);
        if (!cur && s_resolve_icall) {
            cur = s_resolve_icall("UnityEngine.Input::get_mousePresent()");
        }
        if (cur && cur != (void*)hook_get_mouse_present) {
            __atomic_store_n(&g_orig_get_mouse_present, (fn_get_mouse_present)cur, __ATOMIC_RELEASE);
            __atomic_store_n(slot_pres, (void*)hook_get_mouse_present, __ATOMIC_RELEASE);
        }
    }

    g_mouse_hooks_installed = (g_orig_get_axis_raw != NULL);
    if (g_mouse_hooks_installed) {
        __atomic_fetch_or(&g_diag_flags, 1 << 4, __ATOMIC_RELAXED);
    }
}

static int resolve_symbols(void) {
    if (g_syms_ok) return 1;
    void* lib = dlopen("libil2cpp.so", RTLD_NOLOAD);
    if (!lib) return 0;

    s_domain_get = (fn_domain_get)dlsym(lib, "il2cpp_domain_get");
    s_thread_current = (fn_thread_current)dlsym(lib, "il2cpp_thread_current");
    s_thread_attach = (fn_thread_attach)dlsym(lib, "il2cpp_thread_attach");
    s_get_assemblies = (fn_domain_get_assemblies)dlsym(lib, "il2cpp_domain_get_assemblies");
    s_asm_get_image = (fn_assembly_get_image)dlsym(lib, "il2cpp_assembly_get_image");
    s_class_from_name = (fn_class_from_name)dlsym(lib, "il2cpp_class_from_name");
    s_class_get_method = (fn_class_get_method)dlsym(lib, "il2cpp_class_get_method_from_name");
    s_class_get_field = (fn_class_get_field)dlsym(lib, "il2cpp_class_get_field_from_name");
    s_field_static_get = (fn_field_static_get_value)dlsym(lib, "il2cpp_field_static_get_value");
    s_field_set = (fn_field_set_value)dlsym(lib, "il2cpp_field_set_value");
    s_runtime_invoke = (fn_runtime_invoke)dlsym(lib, "il2cpp_runtime_invoke");
    s_resolve_icall = (fn_resolve_icall)dlsym(lib, "il2cpp_resolve_icall");

    g_syms_ok = (s_domain_get && s_thread_current && s_thread_attach && s_get_assemblies &&
                 s_asm_get_image && s_class_from_name && s_class_get_method &&
                 s_class_get_field && s_field_static_get && s_field_set && s_runtime_invoke);
    if (g_syms_ok) {
        __atomic_fetch_or(&g_diag_flags, 1 << 0, __ATOMIC_RELAXED);
        if (s_resolve_icall) __atomic_fetch_or(&g_diag_flags, 1 << 1, __ATOMIC_RELAXED);
    }
    return g_syms_ok;
}

static int ensure_ready(void) {
    if (!resolve_symbols()) return 0;
    if (!g_domain) g_domain = s_domain_get();
    if (!g_domain) return 0;

    size_t count = 0;
    const void** asms = s_get_assemblies(g_domain, &count);
    if (!asms || count < 20) return 0;

    if (!s_thread_current()) {
        s_thread_attach(g_domain);
    }

    if (!g_classes_ok) {
        void* vclass = NULL;
        for (size_t i = 0; i < count; i++) {
            const void* img = s_asm_get_image(asms[i]);
            if (!img) continue;
            vclass = s_class_from_name(img, "Reptile.AndroidPort", "VirtualAndroidInput");
            if (vclass) break;
        }
        if (!vclass) return 0;

        g_shared_field = s_class_get_field(vclass, "Shared");
        g_enabled_field = s_class_get_field(vclass, "Enabled");
        g_set_axis_method = s_class_get_method(vclass, "SetAxis", 2);
        if (!g_shared_field || !g_enabled_field || !g_set_axis_method) return 0;
        g_classes_ok = 1;
    }

    if (!g_shared_obj) {
        void* obj = NULL;
        s_field_static_get(g_shared_field, &obj);
        if (!obj) return 0;
        g_shared_obj = obj;

        const int32_t seed_axes[6] = { 0, 1, 5, 6, 13, 14 };
        for (int i = 0; i < 6; i++) {
            int32_t ax = seed_axes[i];
            float zero = 0.0f;
            void* args[2] = { &ax, &zero };
            void* exc = NULL;
            s_runtime_invoke(g_set_axis_method, g_shared_obj, args, &exc);
        }
    }

    install_mouse_hooks(asms, count);
    return 1;
}

JNIEXPORT jboolean JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeIsIl2CppReady(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    return ensure_ready() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetVirtualEnabled(JNIEnv* env, jclass cls, jboolean enabled) {
    (void)env; (void)cls;
    if (!ensure_ready()) return;
    uint8_t b = enabled ? 1 : 0;
    s_field_set(g_shared_obj, g_enabled_field, &b);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetVirtualAxis(JNIEnv* env, jclass cls, jint axisId, jfloat value) {
    (void)env; (void)cls;
    if (!ensure_ready()) return;
    int32_t ax = (int32_t)axisId;
    float v = (float)value;
    void* args[2] = { &ax, &v };
    void* exc = NULL;
    s_runtime_invoke(g_set_axis_method, g_shared_obj, args, &exc);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetMouseHookEnabled(JNIEnv* env, jclass cls, jboolean enabled) {
    (void)env; (void)cls;
    if (enabled && !ensure_ready()) return;
    int active = (enabled && g_mouse_hooks_installed) ? 1 : 0;
    __atomic_store_n(&g_mouse_hook_active, active, __ATOMIC_RELEASE);
    if (active) {
        __atomic_fetch_or(&g_diag_flags, 1 << 5, __ATOMIC_RELAXED);
    } else {
        __atomic_fetch_and(&g_diag_flags, ~(1 << 5), __ATOMIC_RELAXED);
    }
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeAddCameraDelta(JNIEnv* env, jclass cls, jfloat dx, jfloat dy) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_cam_lock);
    g_cam_dx_rw += (float)dx;
    g_cam_dy_rw += (float)dy;
    g_cam_dx_std += (float)dx;
    g_cam_dy_std += (float)dy;
    pthread_mutex_unlock(&g_cam_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeResetCameraDelta(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_cam_lock);
    g_cam_dx_rw = 0.0f;
    g_cam_dy_rw = 0.0f;
    g_cam_dx_std = 0.0f;
    g_cam_dy_std = 0.0f;
    pthread_mutex_unlock(&g_cam_lock);
}

JNIEXPORT jint JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetMouseHookDiag(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    return (jint)__atomic_load_n(&g_diag_flags, __ATOMIC_RELAXED);
}
