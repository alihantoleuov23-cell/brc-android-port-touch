#include <jni.h>
#include <dlfcn.h>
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
typedef void  (*fn_runtime_class_init)(void* klass);
typedef void* (*fn_runtime_invoke)(void* method, void* obj, void** params, void** exc);
typedef void* (*fn_object_unbox)(void* obj);

static int g_syms_tried = 0;
static int g_syms_ok = 0;
static int g_classes_ok = 0;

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
static fn_runtime_class_init s_runtime_class_init = NULL;
static fn_runtime_invoke s_runtime_invoke = NULL;
static fn_object_unbox s_object_unbox = NULL;

static void* g_domain = NULL;
static void* g_vinput_class = NULL;
static void* g_shared_field = NULL;
static void* g_enabled_field = NULL;
static void* g_set_axis_method = NULL;
static void* g_shared_obj = NULL;
static void* g_rendered_fc_method = NULL;
static void* g_frame_count_method = NULL;

static void ensure_attached(void* domain) {
    if (domain && s_thread_current && s_thread_attach && !s_thread_current()) {
        s_thread_attach(domain);
    }
}

static int resolve_symbols(void) {
    if (g_syms_ok) return 1;
    void* lib = dlopen("libil2cpp.so", RTLD_NOLOAD | RTLD_NOW);
    if (!lib) return 0;
    if (g_syms_tried) return g_syms_ok;
    g_syms_tried = 1;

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
    s_runtime_class_init = (fn_runtime_class_init)dlsym(lib, "il2cpp_runtime_class_init");
    s_runtime_invoke = (fn_runtime_invoke)dlsym(lib, "il2cpp_runtime_invoke");
    s_object_unbox = (fn_object_unbox)dlsym(lib, "il2cpp_object_unbox");

    g_syms_ok = (s_domain_get && s_thread_attach && s_get_assemblies && s_asm_get_image &&
                 s_class_from_name && s_class_get_method && s_class_get_field &&
                 s_field_static_get && s_field_set && s_runtime_invoke && s_object_unbox);
    return g_syms_ok;
}

static int ensure_ready(void) {
    if (!resolve_symbols()) return 0;
    if (!g_domain) g_domain = s_domain_get();
    if (!g_domain) return 0;
    ensure_attached(g_domain);

    if (!g_classes_ok) {
        size_t count = 0;
        const void** asms = s_get_assemblies(g_domain, &count);
        if (!asms || count == 0) return 0;

        void* vclass = NULL;
        void* tclass = NULL;
        for (size_t i = 0; i < count; i++) {
            const void* img = s_asm_get_image(asms[i]);
            if (!img) continue;
            if (!vclass) vclass = s_class_from_name(img, "Reptile.AndroidPort", "VirtualAndroidInput");
            if (!tclass) tclass = s_class_from_name(img, "UnityEngine", "Time");
            if (vclass && tclass) break;
        }
        if (!vclass) return 0;

        g_vinput_class = vclass;
        g_shared_field = s_class_get_field(vclass, "Shared");
        g_enabled_field = s_class_get_field(vclass, "Enabled");
        g_set_axis_method = s_class_get_method(vclass, "SetAxis", 2);
        if (tclass) {
            g_rendered_fc_method = s_class_get_method(tclass, "get_renderedFrameCount", 0);
            g_frame_count_method = s_class_get_method(tclass, "get_frameCount", 0);
        }
        if (!g_shared_field || !g_enabled_field || !g_set_axis_method) return 0;
        g_classes_ok = 1;
    }

    if (!g_shared_obj) {
        if (s_runtime_class_init) s_runtime_class_init(g_vinput_class);
        void* obj = NULL;
        s_field_static_get(g_shared_field, &obj);
        if (!obj) return 0;
        g_shared_obj = obj;

        // Pre-seed VirtualAndroidInput dictionary keys before gameplay reads/writes concurrently
        const int32_t seed_axes[6] = {
            269356042, 336596492,
            538844186, 572530204,
            100925952, 1510343682
        };
        for (int i = 0; i < 6; i++) {
            int32_t ax = seed_axes[i];
            float zero = 0.0f;
            void* args[2] = { &ax, &zero };
            void* exc = NULL;
            s_runtime_invoke(g_set_axis_method, g_shared_obj, args, &exc);
        }
    }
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

JNIEXPORT jint JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetRenderedFrameCount(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    if (!ensure_ready()) return -1;
    void* methods[2] = { g_rendered_fc_method, g_frame_count_method };
    for (int i = 0; i < 2; i++) {
        if (!methods[i]) continue;
        void* exc = NULL;
        void* boxed = s_runtime_invoke(methods[i], NULL, NULL, &exc);
        if (boxed && !exc) {
            int32_t* val = (int32_t*)s_object_unbox(boxed);
            if (val) return (jint)(*val);
        }
    }
    return -1;
}
