#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <jni.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <ucontext.h>
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <time.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <errno.h>
#include <math.h>
#include "cbb_convert.h"

typedef void* (*fn_ab_get_names)(void* ab_self);

#define DIAG_RING_LINES 240
#define DIAG_LINE_CAP 320
static pthread_mutex_t g_diag_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE* g_diag_fp = NULL;
static int g_diag_recording = 0;
static char g_diag_path[1024] = {0};
static char g_diag_ring[DIAG_RING_LINES][DIAG_LINE_CAP];
static int g_diag_ring_head = 0;
static int g_diag_ring_count = 0;

static void diag_format_line(char* out, size_t cap, const char* tag, const char* msg) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tmb;
    localtime_r(&ts.tv_sec, &tmb);
    snprintf(out, cap, "[%02d:%02d:%02d.%03ld] [%s] %s",
             tmb.tm_hour, tmb.tm_min, tmb.tm_sec, (long)(ts.tv_nsec / 1000000L),
             (tag && tag[0]) ? tag : "LOG", msg ? msg : "");
}

static void diag_emit_raw(const char* tag, const char* msg) {
    char line[DIAG_LINE_CAP];
    diag_format_line(line, sizeof(line), tag, msg);
    pthread_mutex_lock(&g_diag_lock);
    snprintf(g_diag_ring[g_diag_ring_head], DIAG_LINE_CAP, "%s", line);
    g_diag_ring_head = (g_diag_ring_head + 1) % DIAG_RING_LINES;
    if (g_diag_ring_count < DIAG_RING_LINES) g_diag_ring_count++;
    if (g_diag_fp) {
        fputs(line, g_diag_fp);
        fputc('\n', g_diag_fp);
        fflush(g_diag_fp);
    }
    pthread_mutex_unlock(&g_diag_lock);
}

static void diag_log(const char* tag, const char* fmt, ...) {
    char msg[512];
    msg[0] = '\0';
    if (fmt && fmt[0]) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(msg, sizeof(msg), fmt, ap);
        va_end(ap);
    }
    diag_emit_raw(tag, msg);
}

static void diag_log_cb(const char* tag, const char* msg) {
    diag_emit_raw(tag, msg);
}

/* --- Async-signal-safe crash dump recorder --- */
static volatile const char* g_last_crash_step = "init";
static char g_crash_log_path[1024] = {0};
static int g_crash_handler_installed = 0;
static uint8_t g_crash_sigstack[32768];
static struct sigaction g_prev_sa[32];
static const int g_crash_sigs[] = { SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGTRAP };
static volatile sig_atomic_t g_in_crash_handler = 0;

static void set_crash_step(const char* step) {
    g_last_crash_step = step ? step : "unknown";
}

static size_t crash_strlen(const char* s) {
    size_t n = 0;
    if (s) { while (s[n]) n++; }
    return n;
}

static void crash_write_all(int fd, const char* buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w <= 0) break;
        off += (size_t)w;
    }
}

static void crash_ws(int fd, const char* s) {
    if (fd >= 0 && s) crash_write_all(fd, s, crash_strlen(s));
}

static void crash_wu64_hex(int fd, uint64_t v) {
    char buf[18];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 16; i++) {
        uint64_t nib = (v >> ((15 - i) * 4)) & 0xfu;
        buf[2 + i] = (char)(nib < 10 ? ('0' + nib) : ('a' + nib - 10));
    }
    crash_write_all(fd, buf, 18);
}

static void crash_wi64_dec(int fd, int64_t v) {
    char buf[32];
    int pos = 0;
    uint64_t u;
    if (v < 0) { buf[pos++] = '-'; u = (uint64_t)(-(v + 1)) + 1u; } else { u = (uint64_t)v; }
    char tmp[24];
    int tn = 0;
    if (u == 0) tmp[tn++] = '0';
    while (u > 0 && tn < 24) { tmp[tn++] = (char)('0' + (u % 10u)); u /= 10u; }
    while (tn > 0) buf[pos++] = tmp[--tn];
    crash_write_all(fd, buf, (size_t)pos);
}

static const char* crash_sig_name(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV";
        case SIGABRT: return "SIGABRT";
        case SIGBUS:  return "SIGBUS";
        case SIGFPE:  return "SIGFPE";
        case SIGILL:  return "SIGILL";
        case SIGTRAP: return "SIGTRAP";
        default:      return "SIG?";
    }
}

static void crash_write_addr_sym(int fd, const char* label, uintptr_t addr) {
    crash_ws(fd, label);
    crash_wu64_hex(fd, (uint64_t)addr);
#if defined(__aarch64__) || defined(__x86_64__)
    Dl_info di;
    if (addr != 0 && dladdr((void*)addr, &di) != 0) {
        crash_ws(fd, " (");
        crash_ws(fd, di.dli_fname ? di.dli_fname : "?");
        if (di.dli_fbase) {
            crash_ws(fd, "+");
            crash_wu64_hex(fd, (uint64_t)(addr - (uintptr_t)di.dli_fbase));
        }
        if (di.dli_sname) {
            crash_ws(fd, " ");
            crash_ws(fd, di.dli_sname);
        }
        crash_ws(fd, ")");
    }
#endif
    crash_ws(fd, "\n");
}

static uint32_t g_skin_diag_shadow = 0;
static const char* volatile g_late_hook_desc = "none";
static char g_skin_err_shadow[256] = {0};
static char g_skin_path_shadow[512] = {0};

static void crash_dump_to_fd(int fd, int sig, const siginfo_t* si, const void* uctx) {
    if (fd < 0) return;
    crash_ws(fd, "=== BRC NATIVE CRASH ===\n");
    crash_ws(fd, "signal="); crash_ws(fd, crash_sig_name(sig));
    crash_ws(fd, " ("); crash_wi64_dec(fd, sig); crash_ws(fd, ") code=");
    crash_wi64_dec(fd, si ? si->si_code : 0);
    crash_ws(fd, " fault_addr=");
    crash_wu64_hex(fd, si ? (uint64_t)(uintptr_t)si->si_addr : 0);
    crash_ws(fd, " pid="); crash_wi64_dec(fd, (int64_t)getpid());
    crash_ws(fd, "\n");
#if defined(__aarch64__)
    if (uctx) {
        const ucontext_t* uc = (const ucontext_t*)uctx;
        crash_write_addr_sym(fd, "pc=", (uintptr_t)uc->uc_mcontext.pc);
        crash_write_addr_sym(fd, "lr=", (uintptr_t)uc->uc_mcontext.regs[30]);
        crash_ws(fd, "sp="); crash_wu64_hex(fd, (uint64_t)uc->uc_mcontext.sp);
        crash_ws(fd, " fp="); crash_wu64_hex(fd, (uint64_t)uc->uc_mcontext.regs[29]);
        crash_ws(fd, "\n");
    }
#else
    (void)uctx;
#endif
    const char* step = (const char*)g_last_crash_step;
    crash_ws(fd, "step="); crash_ws(fd, step ? step : "?");
    crash_ws(fd, " late_hook="); crash_ws(fd, (const char*)g_late_hook_desc);
    crash_ws(fd, " skin_diag="); crash_wu64_hex(fd, (uint64_t)g_skin_diag_shadow);
    crash_ws(fd, "\nskin_err="); crash_ws(fd, g_skin_err_shadow);
    crash_ws(fd, "\nskin_path="); crash_ws(fd, g_skin_path_shadow);
    crash_ws(fd, "\n=== RING BUFFER ===\n");
    int cnt = g_diag_ring_count;
    if (cnt < 0) cnt = 0;
    if (cnt > DIAG_RING_LINES) cnt = DIAG_RING_LINES;
    int head = g_diag_ring_head;
    if (head < 0 || head >= DIAG_RING_LINES) head = 0;
    int start = (head - cnt + DIAG_RING_LINES) % DIAG_RING_LINES;
    for (int i = 0; i < cnt; i++) {
        int idx = (start + i) % DIAG_RING_LINES;
        size_t len = 0;
        while (len < DIAG_LINE_CAP - 1 && g_diag_ring[idx][len]) len++;
        if (len > 0) {
            crash_write_all(fd, g_diag_ring[idx], len);
            crash_ws(fd, "\n");
        }
    }
    crash_ws(fd, "=== END NATIVE CRASH ===\n");
}

static void brc_crash_signal_handler(int sig, siginfo_t* si, void* uctx) {
    if (g_in_crash_handler) {
        signal(sig, SIG_DFL);
        raise(sig);
        return;
    }
    g_in_crash_handler = 1;
    if (g_crash_log_path[0]) {
        int fd = open(g_crash_log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            crash_dump_to_fd(fd, sig, si, uctx);
            fsync(fd);
            close(fd);
        }
    }
    /* Best-effort direct write to Download too (app-private copy above is always migrated on next launch) */
    {
        int dfd = open("/sdcard/Download/brc-crash-last.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (dfd >= 0) {
            crash_dump_to_fd(dfd, sig, si, uctx);
            fsync(dfd);
            close(dfd);
        }
    }
    if (g_diag_fp) {
        int rfd = fileno(g_diag_fp);
        if (rfd >= 0) crash_dump_to_fd(rfd, sig, si, uctx);
    }
    if (sig >= 0 && sig < 32) {
        struct sigaction* prev = &g_prev_sa[sig];
        sigaction(sig, prev, NULL);
        if ((prev->sa_flags & SA_SIGINFO) && prev->sa_sigaction) {
            prev->sa_sigaction(sig, si, uctx);
            return;
        }
        if (prev->sa_handler != SIG_DFL && prev->sa_handler != SIG_IGN && prev->sa_handler != NULL) {
            prev->sa_handler(sig);
            return;
        }
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

static void install_native_crash_handler(const char* path) {
    if (path && path[0]) {
        snprintf(g_crash_log_path, sizeof(g_crash_log_path), "%s", path);
    }
    if (g_crash_handler_installed) return;
    stack_t ss;
    memset(&ss, 0, sizeof(ss));
    ss.ss_sp = g_crash_sigstack;
    ss.ss_size = sizeof(g_crash_sigstack);
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = brc_crash_signal_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (size_t i = 0; i < sizeof(g_crash_sigs) / sizeof(g_crash_sigs[0]); i++) {
        int sig = g_crash_sigs[i];
        if (sig >= 0 && sig < 32) {
            sigaction(sig, &sa, &g_prev_sa[sig]);
        }
    }
    g_crash_handler_installed = 1;
}

typedef void* (*fn_domain_get)(void);
typedef void* (*fn_thread_current)(void);
typedef void* (*fn_thread_attach)(void* domain);
typedef const void** (*fn_domain_get_assemblies)(const void* domain, size_t* size);
typedef const void* (*fn_assembly_get_image)(const void* assembly);
typedef void* (*fn_class_from_name)(const void* image, const char* ns, const char* name);
typedef void* (*fn_class_get_method)(void* klass, const char* name, int argsCount);
typedef void* (*fn_class_get_field)(void* klass, const char* name);
typedef void* (*fn_class_get_property)(void* klass, const char* name);
typedef void* (*fn_property_get_get_method)(void* prop);
typedef void  (*fn_field_get_value)(void* obj, void* field, void* value);
typedef void  (*fn_field_set_value)(void* obj, void* field, void* value);
typedef void  (*fn_field_static_get_value)(void* field, void* value);
typedef void* (*fn_runtime_invoke)(void* method, void* obj, void** params, void** exc);
typedef void* (*fn_resolve_icall)(const char* name);
typedef void* (*fn_object_new)(void* klass);
typedef void* (*fn_string_new)(const char* str);
typedef uint32_t (*fn_gchandle_new)(void* obj, uint8_t pinned);
typedef void  (*fn_gchandle_free)(uint32_t handle);
typedef void* (*fn_array_new)(void* elem_klass, uintptr_t len);
typedef void* (*fn_class_get_type)(void* klass);
typedef void* (*fn_type_get_object)(void* type);
typedef void* (*fn_class_get_methods)(void* klass, void** iter);
typedef const char* (*fn_method_get_name)(void* method);
typedef uint32_t (*fn_method_get_param_count)(void* method);
typedef void* (*fn_method_get_param)(void* method, uint32_t index);
typedef char* (*fn_type_get_name)(void* type);
typedef void  (*fn_free)(void* ptr);
typedef void* (*fn_object_get_class)(void* obj);
typedef uint8_t (*fn_class_is_subclass_of)(void* klass, void* klassc, uint8_t check_interfaces);
typedef void* (*fn_object_unbox)(void* obj);
typedef void* (*fn_field_get_type)(void* field);
typedef void* (*fn_class_from_type)(void* type);
typedef uint8_t (*fn_class_is_valuetype)(void* klass);
typedef void* (*fn_class_get_fields)(void* klass, void** iter);
typedef const char* (*fn_field_get_name)(void* field);
typedef size_t (*fn_field_get_offset)(void* field);
typedef int32_t (*fn_class_instance_size)(void* klass);

typedef float (*fn_get_axis_raw)(void* il2cpp_str);
typedef uint8_t (*fn_get_mouse_present)(void);
typedef int32_t (*fn_get_touch_count)(void);

typedef void (*fn_mod_init)(void);
typedef void (*fn_mod_update)(void);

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
static fn_class_get_property s_class_get_prop = NULL;
static fn_property_get_get_method s_prop_get_getter = NULL;
static fn_field_get_value s_field_get = NULL;
static fn_field_set_value s_field_set = NULL;
static fn_field_static_get_value s_field_static_get = NULL;
static fn_runtime_invoke s_runtime_invoke = NULL;
static fn_resolve_icall s_resolve_icall = NULL;
static fn_object_new s_object_new = NULL;
static fn_string_new s_string_new = NULL;
static fn_gchandle_new s_gchandle_new = NULL;
static fn_gchandle_free s_gchandle_free = NULL;
static fn_array_new s_array_new = NULL;
static fn_class_get_type s_class_get_type = NULL;
static fn_type_get_object s_type_get_object = NULL;
static fn_class_get_methods s_class_get_methods = NULL;
typedef uint32_t (*fn_method_get_flags)(void* method, uint32_t* iflags);
static fn_method_get_flags s_method_get_flags = NULL;
static fn_method_get_name s_method_get_name = NULL;
static fn_method_get_param_count s_method_get_param_count = NULL;
static fn_method_get_param s_method_get_param = NULL;
static fn_type_get_name s_type_get_name = NULL;
static fn_free s_il2cpp_free = NULL;
static fn_object_get_class s_object_get_class = NULL;
static fn_class_is_subclass_of s_class_is_subclass_of = NULL;
static fn_object_unbox s_object_unbox = NULL;
static fn_field_get_type s_field_get_type = NULL;
static fn_class_from_type s_class_from_type = NULL;
static fn_class_is_valuetype s_class_is_valuetype = NULL;
static fn_class_get_fields s_class_get_fields = NULL;
static fn_field_get_name s_field_get_name = NULL;
static fn_field_get_offset s_field_get_offset = NULL;
static fn_class_instance_size s_class_instance_size = NULL;

enum {
    UI_STATE_UNKNOWN = 0,
    UI_STATE_MENU = 1,
    UI_STATE_TITLE = 2,
    UI_STATE_SEQUENCE = 3,
    UI_STATE_GAMEPLAY = 4
};
static int g_ui_state = UI_STATE_UNKNOWN;
static int32_t g_last_tick_frame = -1;
static int32_t g_fps_prev_fc = -1;
static uint64_t g_fps_last_frame_ns = 0;
static uint64_t g_fps_last_ns_atomic = 0;
static uint64_t g_fps_win_start_ns = 0;
static uint64_t g_fps_win_max_dt_ns = 0;
static int32_t g_fps_win_frames = 0;
static uint64_t g_unity_fps_packed = 0;
static fn_get_touch_count g_orig_get_touch_count = NULL;

static void* g_domain = NULL;
static const void* g_asm_csharp_img = NULL;

/* VirtualAndroidInput */
static void* g_shared_field = NULL;
static void* g_enabled_field = NULL;
static void* g_set_axis_method = NULL;
static void* g_set_btn_method = NULL;
static void* g_press_btn_method = NULL;
static void* g_release_btn_method = NULL;
static void* g_clear_held_method = NULL;
static void* g_shared_obj = NULL;
static void* g_late_frame_method = NULL;
static void* g_k_al = NULL;
static void* g_m_al_set_virtual_active = NULL;

/* Mod engine classes/fields/methods */
static int g_mod_syms_resolved = 0;
static void* g_f_unity_cached_ptr = NULL;
static void* g_m_cam_get_main = NULL;
static void* g_m_cam_get_fov = NULL;
static void* g_m_cam_set_fov = NULL;
static void* g_m_cam_get_far = NULL;
static void* g_m_cam_set_far = NULL;

/* Graphics & optimization overrides */
static void* g_k_qs = NULL;
static void* g_m_qs_get_vsync = NULL;
static void* g_m_qs_set_vsync = NULL;
static void* g_m_qs_get_aa = NULL;
static void* g_m_qs_set_aa = NULL;
static void* g_m_qs_get_sh = NULL;
static void* g_m_qs_set_sh = NULL;
static void* g_m_qs_get_shres = NULL;
static void* g_m_qs_set_shres = NULL;
static void* g_m_qs_get_shcas = NULL;
static void* g_m_qs_set_shcas = NULL;
static void* g_m_qs_get_shdist = NULL;
static void* g_m_qs_set_shdist = NULL;
static void* g_m_qs_get_lod = NULL;
static void* g_m_qs_set_lod = NULL;
static void* g_m_qs_get_aniso = NULL;
static void* g_m_qs_set_aniso = NULL;
static void* g_m_qs_set_queued = NULL;
static void* g_m_app_get_tfps = NULL;
static void* g_m_app_set_tfps = NULL;
static void* g_m_si_gfx_ver = NULL;
static void* g_m_si_gfx_name = NULL;
static void* g_m_beh_get_en = NULL;
static void* g_m_beh_set_en = NULL;
static void* g_t_ppl = NULL;
static void* g_f_ppl_aa_mode = NULL;
static void* g_f_dbm_instance = NULL;
static void* g_m_asi_notify = NULL;
static void* g_m_scr_get_w = NULL;
static void* g_m_scr_get_h = NULL;
static void* g_m_app_get_pdp = NULL;

static void* g_k_base_module = NULL;
static void* g_f_bm_instance = NULL;
static void* g_f_bm_music_player = NULL;
static void* g_f_bm_music_lib_player = NULL;
static void* g_f_bm_is_paused = NULL;

static void* g_k_world_handler = NULL;
static void* g_f_wh_instance = NULL;
static void* g_f_wh_cur_player = NULL;

static void* g_k_wanted_mgr = NULL;
static void* g_f_wm_instance = NULL;
static void* g_f_wm_wanted = NULL;
static void* g_f_wm_blocked = NULL;
static void* g_m_wm_stop = NULL;

static void* g_f_pl_boost_charge = NULL;
static void* g_f_pl_max_boost = NULL;
static void* g_f_pl_normal_boost_spd = NULL;
static void* g_f_pl_jump_spd = NULL;
static void* g_f_pl_stats = NULL;
static void* g_f_pl_char = NULL;
static void* g_f_pl_char_visual = NULL;
static void* g_f_pl_move_style = NULL;
static void* g_f_pl_move_style_eq = NULL;
static void* g_f_pl_height_to_head = NULL;
static void* g_f_pl_boost_trail = NULL;
static void* g_f_pl_head_tf = NULL;
static void* g_f_pl_phone_dir = NULL;
static void* g_m_pl_set_char = NULL;
static void* g_m_pl_set_outfit = NULL;
static void* g_m_pl_set_style = NULL;
static void* g_m_pl_set_eq_style = NULL;
static void* g_m_pl_switch_eq_style = NULL;
static void* g_m_pl_set_move_style = NULL;
static void* g_m_pl_init_visual = NULL;
static void* g_m_pl_init_anim = NULL;
static void* g_f_pl_h_pdx = NULL;
static void* g_f_pl_h_pdy = NULL;
static void* g_f_pl_h_tdx = NULL;
static void* g_f_pl_h_tdx2 = NULL;
static void* g_f_pl_h_tdx3 = NULL;
static void* g_f_pl_h_tdsk = NULL;
static void* g_f_cv_tf = NULL;
static void* g_f_cv_anim = NULL;
static void* g_f_cv_char_obj = NULL;
static void* g_f_cv_main_rend = NULL;
static void* g_f_cv_move_style_props = NULL;
static void* g_f_cv_handl = NULL;
static void* g_f_cv_handr = NULL;
static void* g_f_cv_footl = NULL;
static void* g_f_cv_footr = NULL;
static void* g_f_cv_boostbone = NULL;
static void* g_f_cv_vfx = NULL;
static void* g_f_cv_can_blink = NULL;
static void* g_f_cv_hand_ik_l = NULL;
static void* g_f_cv_hand_ik_r = NULL;
static void* g_f_cv_feet_ik = NULL;
static void* g_m_cv_get_freestyle = NULL;
static void* g_m_cv_get_bounce = NULL;
/* CrewBoom single-Animator CharacterVisual replacement parity symbols */
static void* g_k_cv = NULL;
static void* g_t_cv = NULL;
static void* g_f_cv_is_girl = NULL;
static void* g_f_cv_fs_hash = NULL;
static void* g_f_cv_bn_hash = NULL;
static void* g_m_cv_init = NULL;
static void* g_m_cv_init_vfx = NULL;
static void* g_m_cv_init_msp = NULL;
static void* g_m_cc_set_ms_skins = NULL;
static void* g_t_aer = NULL;
static void* g_m_aer_init = NULL;
static void* g_f_pl_visual_tf = NULL;
static void* g_f_pl_char_mesh = NULL;
static void* g_f_pl_is_girl = NULL;
static void* g_f_pl_anim = NULL;
static void* g_f_pl_anim_ctrl = NULL;
static void* g_f_pl_char_ctor = NULL;
static void* g_f_pl_motor = NULL;
static void* g_f_pl_is_ai = NULL;
static void* g_f_pl_cur_anim = NULL;
static void* g_f_pl_vfx_prefabs = NULL;
static void* g_f_pl_msp_prefabs = NULL;
static void* g_f_pl_bp_trail_w = NULL;
static void* g_f_pl_bp_trail_t = NULL;
static void* g_f_pl_spray_ps = NULL;
static void* g_f_pl_ring_ps = NULL;
static void* g_f_pl_using_eq_ms = NULL;
static void* g_f_pl_tf = NULL;
static void* g_m_pl_play_anim = NULL;
static void* g_m_pl_set_dust = NULL;
static void* g_m_pl_set_ring = NULL;
static void* g_m_go_ctor1 = NULL;
static void* g_m_go_add_comp = NULL;
static void* g_m_tf_get_fwd = NULL;
static void* g_m_quat_look_rot = NULL;
static void* g_m_rend_set_recv_sh = NULL;
static void* g_t_trail_rend = NULL;
static void* g_m_trail_get_sw = NULL;
static void* g_m_trail_get_time = NULL;
static void* g_t_particle_sys = NULL;
static void* g_f_stats_run_spd = NULL;
static void* g_f_stats_grind_spd = NULL;

/* Skin / Texture / Bundle runtime swap */
static void* g_k_byte = NULL;
static void* g_k_tex2d = NULL;
static void* g_m_tex2d_ctor2 = NULL;
static void* g_m_img_load = NULL;
static void* g_m_comp_get_go = NULL;
static void* g_m_go_get_comps_children = NULL;
static void* g_k_smr = NULL;
static void* g_k_mesh_rend = NULL;
static void* g_k_psr = NULL;
static void* g_k_trail = NULL;
static void* g_k_line = NULL;
static void* g_k_sprite = NULL;
static void* g_t_skinned_rend = NULL;
static void* g_t_renderer = NULL;
static void* g_t_mesh = NULL;
static void* g_t_tex2d = NULL;
static void* g_t_gameobject = NULL;
static void* g_m_rend_get_mat = NULL;
static void* g_m_mat_get_tex = NULL;
static void* g_m_mat_set_tex = NULL;
static void* g_m_smr_get_mesh = NULL;
static void* g_m_smr_set_mesh = NULL;
static void* g_m_ab_load_file = NULL;
static void* g_m_ab_load_asset = NULL;
static void* g_m_ab_load_all = NULL;
static void* g_m_ab_load_all0 = NULL;
static fn_ab_get_names g_icall_ab_get_names = NULL;
static void* g_k_component = NULL;
static void* g_k_gameobject = NULL;
static void* g_m_ats_get_mode = NULL;
static void* g_m_ats_set_mode = NULL;
static void* g_f_ato_instance = NULL;
static void* g_m_ato_set_orbit = NULL;
static void* g_f_atoui_instance = NULL;
static void* g_f_sbui_instance = NULL;
static void* g_f_sbui_touch_btn = NULL;
static void* g_hidden_sbui_touch_btn = NULL;
static int g_ats_mode_forced = 0;
static void* g_k_unity_obj = NULL;
static void* g_m_time_frame_count = NULL;
static void* g_m_setup_is_showing = NULL;
static void* g_m_splash_any_key = NULL;
static void* g_m_core_get_instance = NULL;
static void* g_f_core_instance = NULL;
static void* g_m_core_get_ui = NULL;
static void* g_m_core_get_bm = NULL;
/* [PATCH:voices-graffiti-runtime] */
static void* g_m_core_get_audio = NULL;
static void* g_k_graf_loader = NULL;
static void* g_t_graf_loader = NULL;
static void* g_f_gl_info = NULL;
static void* g_k_graf_art_info = NULL;
static void* g_t_graf_art_info = NULL;
static void* g_m_gai_find_char = NULL;
static void* g_k_graf_art = NULL;
static void* g_f_ga_mat = NULL;
static void* g_f_ga_title = NULL;
static void* g_f_ga_artist = NULL;
static void* g_k_audio_mgr = NULL;
static void* g_t_audio_mgr = NULL;
static void* g_f_am_sfx_lib = NULL;
static void* g_m_am_get_voice_col = NULL;
static void* g_k_sfx_lib = NULL;
static void* g_t_sfx_lib = NULL;
static void* g_m_sl_get_col = NULL;
static void* g_k_sfx_col = NULL;
static void* g_f_sc_containers = NULL;
static void* g_k_audioclip = NULL;
static void* g_t_audioclip = NULL;
static void* g_m_ac_load_data = NULL;
static void* g_f_pl_audio_mgr = NULL;
static int32_t g_cb_voice_clip_ids[7] = { -9999, -9999, -9999, -9999, -9999, -9999, -9999 };
static void* g_m_bm_is_loading = NULL;
static void* g_m_bm_is_playing = NULL;
static void* g_m_bm_is_paused_m = NULL;
static void* g_m_ui_is_init = NULL;
static void* g_m_ui_get_overlay = NULL;
static void* g_m_ovl_is_loading = NULL;
static void* g_m_ui_is_showing_menu = NULL;
static void* g_m_ui_is_top_menu = NULL;
static void* g_f_ui_dance_ui = NULL;
static void* g_f_ui_notif_ui = NULL;
static void* g_f_seq_instance = NULL;
static void* g_m_seq_is_in = NULL;
static void* g_m_wh_get_cur_player = NULL;
static void* g_m_pl_is_busy_seq = NULL;
static void* g_m_tf_get_parent = NULL;
static void* g_m_ab_unload = NULL;
static void* g_m_uobj_inst1 = NULL;
static void* g_m_uobj_destroy1 = NULL;
static void* g_m_uobj_destroy_imm1 = NULL;
static void* g_m_uobj_get_name = NULL;
static void* g_k_transform = NULL;
static void* g_m_tf_set_parent = NULL;
static void* g_m_tf_set_lpos = NULL;
static void* g_m_tf_set_lrot = NULL;
static void* g_m_tf_set_lscale = NULL;
static void* g_m_tf_child_cnt = NULL;
static void* g_m_tf_get_child = NULL;
static void* g_m_comp_get_tf = NULL;
static void* g_m_go_get_tf = NULL;
static void* g_m_go_get_comp = NULL;
static void* g_m_go_set_active = NULL;
static void* g_m_go_get_active_self = NULL;
static void* g_m_go_get_active_hier = NULL;
static void* g_m_go_get_layer = NULL;
static void* g_m_go_set_layer = NULL;
static void* g_m_tf_get_lpos = NULL;
static void* g_m_tf_get_lrot = NULL;
static void* g_m_tf_get_lscale = NULL;
static void* g_m_tf_get_pos = NULL;
static void* g_m_tf_get_rot = NULL;
static void* g_m_tf_set_pos = NULL;
static void* g_m_tf_set_rot = NULL;
static void* g_m_tf_get_lossy_scale = NULL;
static void* g_t_animator = NULL;
static void* g_m_anim_get_bone = NULL;
static void* g_m_anim_get_is_human = NULL;
static void* g_m_anim_get_hscale = NULL;
static void* g_m_anim_set_root_mot = NULL;
static void* g_m_anim_set_cull = NULL;
static void* g_m_anim_get_ctrl = NULL;
static void* g_m_anim_set_ctrl = NULL;
static void* g_m_anim_get_speed = NULL;
static void* g_m_anim_set_speed = NULL;
static void* g_m_anim_get_layers = NULL;
static void* g_m_anim_get_lw = NULL;
static void* g_m_anim_set_lw = NULL;
static void* g_m_anim_get_state = NULL;
static void* g_m_anim_play_hash = NULL;
static void* g_m_anim_update = NULL;
static void* g_m_anim_get_float = NULL;
static void* g_m_anim_set_float = NULL;
static void* g_m_anim_get_bool = NULL;
static void* g_m_anim_set_bool = NULL;
static void* g_m_anim_get_int = NULL;
static void* g_m_anim_set_int = NULL;
static void* g_m_anim_get_layer_name = NULL;
static void* g_m_anim_is_in_trans = NULL;
static void* g_m_anim_get_params = NULL;
static void* g_m_anim_str_hash = NULL;
static void* g_m_acp_get_hash = NULL;
static void* g_m_acp_get_type = NULL;
static void* g_m_behav_get_en = NULL;
static void* g_m_behav_set_en = NULL;
static void* g_m_asi_short_hash = NULL;
static void* g_m_asi_full_hash = NULL;
static void* g_m_asi_norm_time = NULL;
static void* g_m_asi_loop = NULL;
static void* g_m_rend_get_en = NULL;
static void* g_m_rend_set_en = NULL;
static void* g_m_rend_get_shmat = NULL;
static void* g_m_rend_get_shmats = NULL;
static void* g_m_rend_set_shmats = NULL;
static void* g_m_rend_get_bounds = NULL;
/* [PATCH:skate-verts-or-cy+board-diag] */
static void* g_t_mesh_filter = NULL;
static void* g_m_mf_get_shmesh = NULL;
static void* g_m_mesh_get_readable = NULL;
static void* g_m_mesh_get_verts = NULL;
static void* g_m_mesh_get_bounds = NULL;
static void* g_m_smr_get_bones = NULL;
static void* g_m_smr_set_bones = NULL;
static void* g_m_smr_get_root = NULL;
static void* g_m_smr_set_root = NULL;
static void* g_m_smr_set_offscr = NULL;
static void* g_k_mat = NULL;
static void* g_t_material = NULL;
static void* g_m_mat_ctor_sh = NULL;
static void* g_m_mat_get_sh = NULL;
static void* g_m_mat_get_col = NULL;
static void* g_m_mat_set_col = NULL;
static void* g_m_mat_get_col_n = NULL;
static void* g_m_mat_set_col_n = NULL;
static void* g_m_mat_get_flt_n = NULL;
static void* g_m_mat_set_flt_n = NULL;
static void* g_m_mat_has_prop_n = NULL;
static void* g_m_mat_get_tex_n = NULL;
static void* g_m_mat_set_tex_n = NULL;
static void* g_m_mat_en_kw = NULL;
static void* g_m_tex2d_set_px = NULL;
static void* g_m_tex2d_apply0 = NULL;
static void* g_m_mat_get_rq = NULL;
static void* g_m_mat_get_tscale = NULL;
static void* g_m_mat_set_tscale = NULL;
static void* g_m_mat_get_toff = NULL;
static void* g_m_mat_set_toff = NULL;
static void* g_t_shader = NULL;
static void* g_m_sh_find = NULL;
static void* g_m_sh_get_name = NULL;
static void* g_m_sh_get_supported = NULL;
static void* g_m_res_find_all = NULL;
static int g_mat_clone_log_count = 0;
static int g_shaders_dumped = 0;
static int g_has_orig_cv_blink = 0;
static uint8_t g_orig_cv_blink = 0;
static void* g_orig_blink_cv = NULL;
static void* g_custom_skate_off_l_tf = NULL;
static void* g_custom_skate_off_r_tf = NULL;
static void* g_custom_foot_l_tf = NULL;
static void* g_custom_foot_r_tf = NULL;
static void* g_orig_skate_l_tf = NULL;
static void* g_orig_skate_r_tf = NULL;
static int g_orig_skate_l_saved = 0;
static int g_orig_skate_r_saved = 0;
static float g_orig_skate_l_lpos[3], g_orig_skate_l_lrot[4], g_orig_skate_l_lscale[3];
static float g_orig_skate_r_lpos[3], g_orig_skate_r_lrot[4], g_orig_skate_r_lscale[3];
static int g_skate_sync_logged_l = 0;
static int g_skate_sync_logged_r = 0;
static void* g_orig_jetpack_tf = NULL;
static void* g_custom_jetpack_tf = NULL;
static int g_orig_jetpack_saved = 0;
static float g_orig_jetpack_lpos[3];
static int g_jetpack_sync_logged = 0;
static int g_custom_jetpack_is_fallback = 0;
static float g_custom_jetpack_base_up = 0.0f;
static float g_custom_jetpack_base_back = 0.0f;
static float g_custom_rig_scale = 1.0f;
static const char* g_custom_jetpack_mode = "none";
static void* g_custom_head_tf = NULL;
static void* g_orig_hth_pl = NULL;
static float g_orig_height_to_head = 0.0f;
static int g_has_orig_hth = 0;
static int g_hide_boost_vfx = 0;
static int g_hide_boost_burst = 0;
static float g_boost_off_y = 0.0f;
static float g_boost_off_z = 0.0f;
#define MAX_BOOST_VFX 32
static void* g_boost_vfx_rends[MAX_BOOST_VFX];
static uint8_t g_boost_vfx_orig_en[MAX_BOOST_VFX];
static uint8_t g_boost_vfx_is_trail[MAX_BOOST_VFX];
static uint8_t g_boost_vfx_forced_off[MAX_BOOST_VFX];
static int g_boost_vfx_count = 0;
static int g_boost_vfx_was_hidden = 0;
static int g_boost_vfx_logged = 0;
#define MAX_BOOST_SYNC_TFS 8
static void* g_boost_sync_tfs[MAX_BOOST_SYNC_TFS];
static int g_boost_sync_saved[MAX_BOOST_SYNC_TFS];
static float g_boost_sync_lpos[MAX_BOOST_SYNC_TFS][3];
static int g_boost_sync_tf_count = 0;
static int g_boost_sync_tf_logged = 0;
static void* g_orig_skateboard_tf = NULL;
static void* g_custom_skateboard_tf = NULL;
static int g_board_late_logged = 0;
/* Post-Animator LateUpdate invoker hook (fixes Animator overwriting prop sync) */
typedef void* (*fn_il2cpp_invoker)(void* mp, const void* mi, void* obj, void** args, void* ret);
static fn_il2cpp_invoker g_orig_late_invoker = NULL;
static void* g_late_hook_mi = NULL;
static int g_late_hook_installed = 0;
static int g_late_hook_attempted = 0;
static int g_late_hook_is_cv = 0;
static int g_late_hook_is_global = 0;
static uint32_t g_late_hook_hits = 0;
static int g_late_sync_logged = 0;
static __thread int g_in_late_hook = 0;
/* Hand/prop world-space sync (spraycan/phone) + phoneDirection + headTf */
static void* g_orig_prop_l_tf = NULL;
static void* g_orig_prop_r_tf = NULL;
static void* g_orig_hand_l_tf = NULL;
static void* g_orig_hand_r_tf = NULL;
static void* g_custom_prop_l_tf = NULL;
static void* g_custom_prop_r_tf = NULL;
static void* g_custom_hand_l_tf = NULL;
static void* g_custom_hand_r_tf = NULL;
static void* g_custom_l_upper_tf = NULL;
static void* g_custom_l_lower_tf = NULL;
static void* g_custom_r_upper_tf = NULL;
static void* g_custom_r_lower_tf = NULL;
static int g_bmx_ik_logged_l = 0;
static int g_bmx_ik_logged_r = 0;
static int g_has_last_jp_target = 0;
static float g_last_jp_target[3] = {0.0f, 0.0f, 0.0f};
static int g_anim_layer_sync_hits[8];
static float g_anim_layer_last_w[8];
static int g_anim_layers_logged = 0;
static int g_anim_sync_log_count = 0;
static void* g_anim_params_ctrl = NULL;
static int g_anim_param_count = 0;
static int32_t g_anim_param_hash[64];
static int32_t g_anim_param_type[64];
static int g_orig_hand_l_saved = 0;
static int g_orig_hand_r_saved = 0;
static float g_orig_hand_l_lpos[3], g_orig_hand_l_lrot[4], g_orig_hand_l_lscale[3];
static float g_orig_hand_r_lpos[3], g_orig_hand_r_lrot[4], g_orig_hand_r_lscale[3];
static void* g_orig_hand_l_tgt = NULL;
static void* g_orig_hand_r_tgt = NULL;
static int g_hand_sync_logged_l = 0;
static int g_hand_sync_logged_r = 0;
static void* g_orig_head_tf_pl = NULL;
static void* g_orig_head_tf_val = NULL;
static int g_has_orig_head_tf = 0;
static void* g_orig_phone_dir_pl = NULL;
static void* g_orig_phone_dir_val = NULL;
static int g_has_orig_phone_dir = 0;
/* CrewBoom freestyleAnim / bounceAnim hash overrides */
static int32_t g_cb_orig_fs_hash = 0;
static int32_t g_cb_cust_fs_hash = 0;
static int32_t g_cb_orig_bn_hash = 0;
static int32_t g_cb_cust_bn_hash = 0;
static int g_cb_anim_logged = 0;
/* Active CrewBoom single-Animator CharacterVisual swap state */
static int g_cb_swapped_active = 0;
static void* g_cb_swap_pl = NULL;
static void* g_cb_orig_cv = NULL;
static uint32_t g_cb_orig_cv_gc = 0;
static void* g_cb_orig_cv_go = NULL;
static uint32_t g_cb_orig_cv_go_gc = 0;
static void* g_cb_new_cv = NULL;
static uint32_t g_cb_new_cv_gc = 0;
static void* g_cb_new_cv_go = NULL;
static uint32_t g_cb_new_cv_go_gc = 0;
static void* g_cb_orig_visual_tf = NULL;
static void* g_cb_orig_anim = NULL;
static void* g_cb_orig_head_tf = NULL;
static void* g_cb_orig_phone_dir = NULL;
static void* g_cb_orig_char_mesh = NULL;
static uint8_t g_cb_orig_is_girl = 0;
static float g_cb_orig_hth = 0.0f;
static void* g_cb_orig_bp_trail = NULL;
static float g_cb_orig_bp_w = 0.0f;
static float g_cb_orig_bp_t = 0.0f;
static void* g_cb_orig_spray_ps = NULL;
static void* g_cb_orig_ring_ps = NULL;
static void* g_cb_skate_off_l_tf = NULL;
static void* g_cb_skate_off_r_tf = NULL;
static int g_cb_skate_off_logged = 0;
static void* g_cb_skate_l_go = NULL;
static void* g_cb_skate_r_go = NULL;
static int g_cb_bmx_rig_logged = 0;
static int g_cb_skate_diag_logged = 0;
static int g_cb_spec_skate_diag_logged = 0;
static int g_cb_spec_skate_tried = 0;
static int g_cb_spec_skate_fix_logged = 0;
#define MAX_CB_OWN_RENDS 128
static void* g_cb_own_rends[MAX_CB_OWN_RENDS];
static uint32_t g_cb_own_rend_gcs[MAX_CB_OWN_RENDS];
static int g_cb_own_rend_count = 0;
static void* g_cb_jp_move_tf = NULL;
static void* g_cb_jp_back_tf = NULL;
static int g_cb_jp_is_fallback = 0;
static float g_cb_jp_base_up = 0.0f;
static float g_cb_jp_base_back = 0.0f;
static int g_cb_jp_logged = 0;
static void* g_skate_search_cv_tf = NULL;
static void* g_skate_skip_inst_tf = NULL;
#define MAX_MSP_TFS 32
static void* g_msp_tfs[MAX_MSP_TFS];
static int g_msp_tf_count = 0;
static int g_msp_dumped_once = 0;
static int g_hide_check_tick = 0;
static int g_prop_watch_tick = 0;
static int g_anim_phase_tick = 0;

/* Music injection classes/methods */
static int g_music_syms_resolved = 0;
static void* g_m_uwr_get_audio = NULL;
static void* g_m_uwr_send = NULL;
static void* g_m_uwr_is_done = NULL;
static void* g_m_uwr_dispose = NULL;
static void* g_m_dl_get_content = NULL;
static void* g_k_music_track = NULL;
static void* g_m_mt_ctor = NULL;
static void* g_f_mt_clip = NULL;
static void* g_f_mt_title = NULL;
static void* g_f_mt_artist = NULL;
static void* g_f_mt_repeatable = NULL;
static void* g_m_mp_add_track = NULL;
static void* g_m_mp_add_buf = NULL;
static void* g_m_mp_clear = NULL;
static void* g_m_mp_play = NULL;
static void* g_m_mp_play_next = NULL;
static void* g_m_mp_play_prev = NULL;
static void* g_m_mp_cur_idx = NULL;
static void* g_m_mp_get_track = NULL;
static void* g_m_mlp_add_track = NULL;
static void* g_m_mlp_start_track = NULL;

/* Camera / mouse hook state */
static pthread_mutex_t g_cam_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_mouse_hook_active = 0;
static float g_cam_dx_rw = 0.0f;
static float g_cam_dy_rw = 0.0f;
static float g_cam_dx_std = 0.0f;
static float g_cam_dy_std = 0.0f;

static fn_get_axis_raw g_orig_get_axis_raw = NULL;
static fn_get_mouse_present g_orig_get_mouse_present = NULL;

/* Live gameplay mod state */
static pthread_mutex_t g_mod_lock = PTHREAD_MUTEX_INITIALIZER;
static float g_mod_fov = 0.0f;
static int g_mod_inf_boost = 0;
static float g_mod_speed_mult = 1.0f;
static float g_mod_jump_mult = 1.0f;
static int g_mod_no_police = 0;
typedef struct {
    int target_fps;
    int vsync;
    int msaa;
    int shadows;
    int shadow_res;
    int shadow_cascades;
    float shadow_dist;
    float lod_bias;
    int aniso;
    int max_queued;
    int post_process;
    int dyn_bones;
    float far_clip;
} GfxCfg;
static GfxCfg g_gfx_cfg = { 0, -1, -1, -1, -1, -1, 0.0f, 0.0f, -1, -1, 0, 0, 0.0f };
static int g_gfx_dirty = 0;
static int g_gfx_tick_ctr = 0;
static void* g_gfx_last_cam = NULL;
static char g_gfx_info_buf[160] = "";
static int g_gfx_info_ready = 0;
static int g_has_orig_vsync = 0; static int32_t g_orig_vsync = 1;
static int g_has_orig_msaa = 0; static int32_t g_orig_msaa = 2;
static int g_has_orig_sh = 0; static int32_t g_orig_sh = 2;
static int g_has_orig_shres = 0; static int32_t g_orig_shres = 2;
static int g_has_orig_shcas = 0; static int32_t g_orig_shcas = 2;
static int g_has_orig_shdist = 0; static float g_orig_shdist = 25.0f;
static int g_has_orig_lod = 0; static float g_orig_lod = 2.0f;
static int g_has_orig_aniso = 0; static int32_t g_orig_aniso = 1;
static int g_has_orig_tfps = 0; static int32_t g_orig_tfps = 60;
static int g_has_orig_queued = 0;
static int g_has_orig_far = 0; static float g_orig_far = 500.0f;
static void* g_ppl_cached = NULL;
static int g_has_orig_ppl = 0; static uint8_t g_orig_ppl_en = 1; static int32_t g_orig_ppl_aa = 0;
static int g_dbm_overridden = 0;
static int g_asi_overridden = 0;
static int g_req_res_w = 0;
static int g_req_res_h = 0;
static int32_t g_orig_scr_w = 0;
static int32_t g_orig_scr_h = 0;
static int32_t g_live_scr_w = 0;
static int32_t g_live_scr_h = 0;
static int g_mod_skip_track_req = 0;
static int g_mod_prev_track_req = 0;
static int g_mod_clear_music_req = 0;
static char g_cur_track_title[256] = "";
static int g_cur_track_poll_tick = 0;
static int g_last_track_idx = -999;

static void* g_orig_player_ptr = NULL;
static float g_orig_jump_speed = 0.0f;
static float g_orig_boost_speed = 0.0f;
typedef struct {
    void* ptr;
    float run_spd;
    float grind_spd;
} StatsOrigEntry;
#define MAX_STATS_ORIG 16
static StatsOrigEntry g_stats_orig[MAX_STATS_ORIG];
static int g_stats_orig_count = 0;
static float g_orig_fov = 60.0f;
static void* g_orig_fov_cam = NULL;
static int g_fov_was_overridden = 0;
static uint8_t g_prev_no_police = 0;

/* Main-thread synchronized virtual buttons (eliminates stuck tricks/buttons) */
#define MAX_VBTNS 32
typedef struct {
    int used;
    int32_t action_id;
    int desired_held;
    int applied_held;
    int pending_press;
    int pending_release;
} VBtnSlot;
static pthread_mutex_t g_vbtn_lock = PTHREAD_MUTEX_INITIALIZER;
static VBtnSlot g_vbtns[MAX_VBTNS];
static int g_vbtn_clear_req = 0;
static int g_virtual_enabled_req = 0;
static int g_virtual_enabled_val = 0;
static int g_virtual_enabled_desired = 0;

/* Pending character / outfit / movestyle / custom skin requests */
static pthread_mutex_t g_skin_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_look_req_pending = 0;
static int g_look_char_id = -1;
static int g_look_outfit_id = -1;
static int g_look_style_id = -1;

static int g_skin_req_pending = 0;
static int g_skin_clear_req = 0;
static char* g_skin_req_path = NULL;
static char* g_skin_req_mesh = NULL;
static char* g_skin_req_tex = NULL;
static char* g_skin_req_prefab = NULL;
static char* g_skin_req_rends = NULL;
static int g_skin_req_outfit = 0;

static int g_manual_skin_active = 0;
static char* g_manual_skin_path = NULL;
static char* g_manual_skin_prefab = NULL;
static char* g_manual_skin_mesh = NULL;
static char* g_manual_skin_tex = NULL;
static char* g_manual_skin_rends = NULL;
static int g_manual_skin_outfit = 0;

static int g_desired_outfit_id = 0;
static uint32_t g_skin_gen = 1;
static uint32_t g_skin_diag = 0;
static pthread_mutex_t g_skin_err_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_skin_err_detail[256] = "";
static void set_skin_err(const char* fmt, ...) {
    char tmp[256];
    tmp[0] = '\0';
    if (fmt && fmt[0]) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(tmp, sizeof(tmp), fmt, ap);
        va_end(ap);
    }
    pthread_mutex_lock(&g_skin_err_lock);
    snprintf(g_skin_err_detail, sizeof(g_skin_err_detail), "%s", tmp);
    snprintf(g_skin_err_shadow, sizeof(g_skin_err_shadow), "%s", tmp);
    pthread_mutex_unlock(&g_skin_err_lock);
    if (tmp[0]) diag_emit_raw("SKIN_ERR", tmp);
}
static int g_skin_is_bound = 0;
static void* g_applied_pl = NULL;
static void* g_applied_cv = NULL;
static int g_applied_cc = -999;
static int g_applied_outfit = -1;
static uint32_t g_applied_skin_gen = 0;
static int g_skin_apply_failed = 0;
static int g_skin_retry_count = 0;
static char g_applied_skin_path[1024] = {0};

#define MAX_BOUND_CHARS 32
typedef struct {
    int enabled;
    int outfit;
    char* path;
    char* prefab;
    char* mesh;
    char* tex;
    char* rends;
} BoundSkinSlot;
static BoundSkinSlot g_bound_skins[MAX_BOUND_CHARS];

static uint32_t g_custom_tex_gc = 0;
static void* g_custom_tex_obj = NULL;
static uint32_t g_custom_mesh_gc = 0;
static void* g_custom_mesh_obj = NULL;
static void* g_active_bundle = NULL;
static uint32_t g_active_bundle_gc = 0;

typedef struct {
    void* mat;
    void* orig_tex;
} OrigMatTex;
#define MAX_ORIG_MAT_TEX 32
static OrigMatTex g_orig_mat_tex[MAX_ORIG_MAT_TEX];
static int g_orig_mat_tex_count = 0;
static void* g_orig_smr = NULL;
static void* g_orig_smr_mesh = NULL;
static void* g_custom_prefab_go = NULL;
static uint32_t g_custom_prefab_gc = 0;
static void* g_custom_anim = NULL;
static uint32_t g_custom_anim_gc = 0;
static int g_anim_is_human = 0;
static void* g_last_anim_ctrl = NULL;
static int32_t g_last_anim_state[8];
static int32_t g_anim_param_hashes[6];
static int g_anim_hashes_init = 0;

#define MAX_ORIG_RENDS 128
static void* g_orig_rends[MAX_ORIG_RENDS];
static uint8_t g_orig_rend_en[MAX_ORIG_RENDS];
static int g_orig_rend_count = 0;

#define MAX_CUSTOM_MATS 128
static void* g_custom_mats[MAX_CUSTOM_MATS];
static uint32_t g_custom_mat_gcs[MAX_CUSTOM_MATS];
static int g_custom_mat_count = 0;

#define MAX_SOLID_TEX_CACHE 32
typedef struct {
    uint32_t rgba;
    void* tex;
    uint32_t gc;
} SolidTexEntry;
static SolidTexEntry g_solid_tex_cache[MAX_SOLID_TEX_CACHE];
static int g_solid_tex_count = 0;

/* Pending custom music requests + active async UWR */
#define MAX_PENDING_MUSIC 64
typedef struct {
    char* uri;
    char* title;
    int audio_type;
    int play_now;
} MusicReq;

static pthread_mutex_t g_music_lock = PTHREAD_MUTEX_INITIALIZER;
static MusicReq g_music_queue[MAX_PENDING_MUSIC];
static int g_music_q_head = 0;
static int g_music_q_tail = 0;

static void* g_active_uwr = NULL;
static uint32_t g_active_uwr_gc = 0;
static char* g_active_title = NULL;
static int g_active_play_now = 0;

#define MAX_LOADED_TRACKS 128
static uint32_t g_track_gchandles[MAX_LOADED_TRACKS];
static int g_track_gc_count = 0;

#define MAX_MOD_PLUGINS 32
static fn_mod_update g_plugin_updates[MAX_MOD_PLUGINS];
static int g_plugin_count = 0;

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

static void* find_class_any(const void** asms, size_t count, const char* ns, const char* name) {
    for (size_t i = 0; i < count; i++) {
        const void* img = s_asm_get_image(asms[i]);
        if (!img) continue;
        void* k = s_class_from_name(img, ns, name);
        if (k) return k;
    }
    return NULL;
}

static int is_unity_obj_alive(void* obj) {
    if (!obj) return 0;
    if (g_f_unity_cached_ptr && s_field_get) {
        void* ptr = NULL;
        s_field_get(obj, g_f_unity_cached_ptr, &ptr);
        return ptr != NULL;
    }
    return *(void* const*)((const uint8_t*)obj + 0x10) != NULL;
}

static int is_obj_alive(void* obj) {
    if (!obj) return 0;
    if (g_k_unity_obj && s_object_get_class && s_class_is_subclass_of) {
        void* k = s_object_get_class(obj);
        if (k && s_class_is_subclass_of(k, g_k_unity_obj, 0)) {
            return is_unity_obj_alive(obj);
        }
    }
    return 1;
}

static void* find_method_sig(void* klass, const char* name, int expected_argc, const char* p0_sub, const char* p1_sub) {
    if (!klass) return NULL;
    if (s_class_get_methods && s_method_get_name && s_method_get_param_count && s_method_get_param && s_type_get_name) {
        void* iter = NULL;
        void* m = NULL;
        while ((m = s_class_get_methods(klass, &iter)) != NULL) {
            const char* mn = s_method_get_name(m);
            if (!mn || strcmp(mn, name) != 0) continue;
            if ((int)s_method_get_param_count(m) != expected_argc) continue;
            int ok = 1;
            if (p0_sub && expected_argc >= 1) {
                void* pt = s_method_get_param(m, 0);
                char* tn = pt ? s_type_get_name(pt) : NULL;
                if (!tn || !strstr(tn, p0_sub)) ok = 0;
                if (tn && s_il2cpp_free) s_il2cpp_free(tn);
            }
            if (ok && p1_sub && expected_argc >= 2) {
                void* pt = s_method_get_param(m, 1);
                char* tn = pt ? s_type_get_name(pt) : NULL;
                if (!tn || !strstr(tn, p1_sub)) ok = 0;
                if (tn && s_il2cpp_free) s_il2cpp_free(tn);
            }
            if (ok) return m;
        }
    }
    return s_class_get_method ? s_class_get_method(klass, name, expected_argc) : NULL;
}

static void* get_refl_type(void* klass) {
    if (!klass || !s_class_get_type || !s_type_get_object) return NULL;
    void* t = s_class_get_type(klass);
    return t ? s_type_get_object(t) : NULL;
}

static void resolve_mod_syms(const void** asms, size_t count) {
    if (g_mod_syms_resolved || !g_asm_csharp_img) return;
    g_mod_syms_resolved = 1;

    void* k_uobj = find_class_any(asms, count, "UnityEngine", "Object");
    if (k_uobj) {
        g_k_unity_obj = k_uobj;
        g_f_unity_cached_ptr = s_class_get_field(k_uobj, "m_CachedPtr");
        g_m_uobj_inst1 = find_method_sig(k_uobj, "Instantiate", 1, "UnityEngine.Object", NULL);
        g_m_uobj_destroy1 = find_method_sig(k_uobj, "Destroy", 1, "UnityEngine.Object", NULL);
        g_m_uobj_destroy_imm1 = find_method_sig(k_uobj, "DestroyImmediate", 1, "UnityEngine.Object", NULL);
        g_m_uobj_get_name = s_class_get_method(k_uobj, "get_name", 0);
    }

    void* k_cam = find_class_any(asms, count, "UnityEngine", "Camera");
    if (k_cam) {
        g_m_cam_get_main = s_class_get_method(k_cam, "get_main", 0);
        g_m_cam_get_fov = s_class_get_method(k_cam, "get_fieldOfView", 0);
        g_m_cam_set_fov = s_class_get_method(k_cam, "set_fieldOfView", 1);
        g_m_cam_get_far = s_class_get_method(k_cam, "get_farClipPlane", 0);
        g_m_cam_set_far = s_class_get_method(k_cam, "set_farClipPlane", 1);
    }

    g_k_qs = find_class_any(asms, count, "UnityEngine", "QualitySettings");
    if (g_k_qs) {
        g_m_qs_get_vsync = s_class_get_method(g_k_qs, "get_vSyncCount", 0);
        g_m_qs_set_vsync = s_class_get_method(g_k_qs, "set_vSyncCount", 1);
        g_m_qs_get_aa = s_class_get_method(g_k_qs, "get_antiAliasing", 0);
        g_m_qs_set_aa = s_class_get_method(g_k_qs, "set_antiAliasing", 1);
        g_m_qs_get_sh = s_class_get_method(g_k_qs, "get_shadows", 0);
        g_m_qs_set_sh = s_class_get_method(g_k_qs, "set_shadows", 1);
        g_m_qs_get_shres = s_class_get_method(g_k_qs, "get_shadowResolution", 0);
        g_m_qs_set_shres = s_class_get_method(g_k_qs, "set_shadowResolution", 1);
        g_m_qs_get_shcas = s_class_get_method(g_k_qs, "get_shadowCascades", 0);
        g_m_qs_set_shcas = s_class_get_method(g_k_qs, "set_shadowCascades", 1);
        g_m_qs_get_shdist = s_class_get_method(g_k_qs, "get_shadowDistance", 0);
        g_m_qs_set_shdist = s_class_get_method(g_k_qs, "set_shadowDistance", 1);
        g_m_qs_get_lod = s_class_get_method(g_k_qs, "get_lodBias", 0);
        g_m_qs_set_lod = s_class_get_method(g_k_qs, "set_lodBias", 1);
        g_m_qs_get_aniso = s_class_get_method(g_k_qs, "get_anisotropicFiltering", 0);
        g_m_qs_set_aniso = s_class_get_method(g_k_qs, "set_anisotropicFiltering", 1);
        g_m_qs_set_queued = s_class_get_method(g_k_qs, "set_maxQueuedFrames", 1);
    }
    void* k_scr = find_class_any(asms, count, "UnityEngine", "Screen");
    if (k_scr) {
        g_m_scr_get_w = s_class_get_method(k_scr, "get_width", 0);
        g_m_scr_get_h = s_class_get_method(k_scr, "get_height", 0);
    }
    void* k_si = find_class_any(asms, count, "UnityEngine", "SystemInfo");
    if (k_si) {
        g_m_si_gfx_ver = s_class_get_method(k_si, "get_graphicsDeviceVersion", 0);
        g_m_si_gfx_name = s_class_get_method(k_si, "get_graphicsDeviceName", 0);
    }
    void* k_beh = find_class_any(asms, count, "UnityEngine", "Behaviour");
    if (k_beh) {
        g_m_beh_get_en = s_class_get_method(k_beh, "get_enabled", 0);
        g_m_beh_set_en = s_class_get_method(k_beh, "set_enabled", 1);
    }
    void* k_ppl = find_class_any(asms, count, "UnityEngine.Rendering.PostProcessing", "PostProcessLayer");
    if (k_ppl) {
        g_t_ppl = get_refl_type(k_ppl);
        g_f_ppl_aa_mode = s_class_get_field(k_ppl, "antialiasingMode");
    }
    void* k_dbm = s_class_from_name(g_asm_csharp_img, "Reptile.AndroidPort", "DynamicBoneManager");
    if (k_dbm) {
        g_f_dbm_instance = s_class_get_field(k_dbm, "s_Instance");
    }
    void* k_asi = s_class_from_name(g_asm_csharp_img, "Reptile.AndroidPort", "AndroidShadowIlluminationV2");
    if (k_asi) {
        g_m_asi_notify = s_class_get_method(k_asi, "NotifyQualitySettingsChanged", 0);
    }

    void* k_app = find_class_any(asms, count, "UnityEngine", "Application");
    if (k_app) {
        g_m_app_get_pdp = s_class_get_method(k_app, "get_persistentDataPath", 0);
        g_m_app_get_tfps = s_class_get_method(k_app, "get_targetFrameRate", 0);
        g_m_app_set_tfps = s_class_get_method(k_app, "set_targetFrameRate", 1);
    }

    g_k_base_module = s_class_from_name(g_asm_csharp_img, "Reptile", "BaseModule");
    if (g_k_base_module) {
        g_f_bm_instance = s_class_get_field(g_k_base_module, "instance");
        g_f_bm_music_player = s_class_get_field(g_k_base_module, "musicPlayer");
        g_f_bm_music_lib_player = s_class_get_field(g_k_base_module, "musicLibraryPlayer");
        g_f_bm_is_paused = s_class_get_field(g_k_base_module, "isGamePaused");
    }

    g_k_world_handler = s_class_from_name(g_asm_csharp_img, "Reptile", "WorldHandler");
    if (g_k_world_handler) {
        g_f_wh_instance = s_class_get_field(g_k_world_handler, "instance");
        g_f_wh_cur_player = s_class_get_field(g_k_world_handler, "currentPlayer");
    }

    g_k_wanted_mgr = s_class_from_name(g_asm_csharp_img, "Reptile", "WantedManager");
    if (g_k_wanted_mgr) {
        g_f_wm_instance = s_class_get_field(g_k_wanted_mgr, "instance");
        g_f_wm_wanted = s_class_get_field(g_k_wanted_mgr, "wanted");
        g_f_wm_blocked = s_class_get_field(g_k_wanted_mgr, "wantedBlocked");
        g_m_wm_stop = s_class_get_method(g_k_wanted_mgr, "StopPlayerWantedStatus", 0);
    }

    void* k_player = s_class_from_name(g_asm_csharp_img, "Reptile", "Player");
    if (k_player) {
        g_f_pl_boost_charge = s_class_get_field(k_player, "boostCharge");
        g_f_pl_max_boost = s_class_get_field(k_player, "maxBoostCharge");
        g_f_pl_normal_boost_spd = s_class_get_field(k_player, "normalBoostSpeed");
        g_f_pl_jump_spd = s_class_get_field(k_player, "jumpSpeed");
        g_f_pl_stats = s_class_get_field(k_player, "stats");
        g_f_pl_char = s_class_get_field(k_player, "character");
        g_f_pl_char_visual = s_class_get_field(k_player, "characterVisual");
        g_f_pl_move_style = s_class_get_field(k_player, "moveStyle");
        g_f_pl_move_style_eq = s_class_get_field(k_player, "moveStyleEquipped");
        g_f_pl_height_to_head = s_class_get_field(k_player, "heightToHead");
        g_f_pl_boost_trail = s_class_get_field(k_player, "boostpackTrail");
        g_f_pl_head_tf = s_class_get_field(k_player, "headTf");
        g_f_pl_phone_dir = s_class_get_field(k_player, "phoneDirBone");
        g_m_pl_set_char = s_class_get_method(k_player, "SetCharacter", 2);
        g_m_pl_set_outfit = s_class_get_method(k_player, "SetOutfit", 1);
        g_m_pl_set_style = s_class_get_method(k_player, "ChangeMoveStyleForTests", 1);
        g_m_pl_set_eq_style = find_method_sig(k_player, "SetCurrentMoveStyleEquipped", 3, "MoveStyle", "Boolean");
        if (!g_m_pl_set_eq_style) g_m_pl_set_eq_style = s_class_get_method(k_player, "SetCurrentMoveStyleEquipped", 3);
        g_m_pl_switch_eq_style = find_method_sig(k_player, "SwitchToEquippedMovestyle", 4, "Boolean", "Boolean");
        if (!g_m_pl_switch_eq_style) g_m_pl_switch_eq_style = s_class_get_method(k_player, "SwitchToEquippedMovestyle", 4);
        g_m_pl_set_move_style = find_method_sig(k_player, "SetMoveStyle", 4, "MoveStyle", "Boolean");
        if (!g_m_pl_set_move_style) g_m_pl_set_move_style = s_class_get_method(k_player, "SetMoveStyle", 4);
        g_m_pl_init_visual = s_class_get_method(k_player, "InitVisual", 0);
        g_m_pl_init_anim = s_class_get_method(k_player, "InitAnimation", 0);
        g_f_pl_h_pdx = s_class_get_field(k_player, "phoneDirectionXHash");
        g_f_pl_h_pdy = s_class_get_field(k_player, "phoneDirectionYHash");
        g_f_pl_h_tdx = s_class_get_field(k_player, "turnDirectionXHash");
        g_f_pl_h_tdx2 = s_class_get_field(k_player, "turnDirectionX2Hash");
        g_f_pl_h_tdx3 = s_class_get_field(k_player, "turnDirectionX3Hash");
        g_f_pl_h_tdsk = s_class_get_field(k_player, "turnDirectionSkateboardHash");
        g_f_pl_visual_tf = s_class_get_field(k_player, "visualTf");
        g_f_pl_char_mesh = s_class_get_field(k_player, "characterMesh");
        g_f_pl_is_girl = s_class_get_field(k_player, "isGirl");
        g_f_pl_anim = s_class_get_field(k_player, "anim");
        g_f_pl_anim_ctrl = s_class_get_field(k_player, "animatorController");
        g_f_pl_char_ctor = s_class_get_field(k_player, "characterConstructor");
        g_f_pl_motor = s_class_get_field(k_player, "motor");
        g_f_pl_is_ai = s_class_get_field(k_player, "isAI");
        g_f_pl_cur_anim = s_class_get_field(k_player, "curAnim");
        g_f_pl_vfx_prefabs = s_class_get_field(k_player, "VFXPrefabs");
        g_f_pl_msp_prefabs = s_class_get_field(k_player, "MoveStylePropsPrefabs");
        g_f_pl_bp_trail_w = s_class_get_field(k_player, "boostpackTrailDefaultWidth");
        g_f_pl_bp_trail_t = s_class_get_field(k_player, "boostpackTrailDefaultTime");
        g_f_pl_spray_ps = s_class_get_field(k_player, "spraypaintParticles");
        g_f_pl_ring_ps = s_class_get_field(k_player, "ringParticles");
        g_f_pl_using_eq_ms = s_class_get_field(k_player, "usingEquippedMovestyle");
        g_f_pl_tf = s_class_get_field(k_player, "tf");
        g_m_pl_play_anim = find_method_sig(k_player, "PlayAnim", 4, "Int32", "Boolean");
        if (!g_m_pl_play_anim) g_m_pl_play_anim = s_class_get_method(k_player, "PlayAnim", 4);
        g_m_pl_set_dust = s_class_get_method(k_player, "SetDustEmission", 1);
        g_m_pl_set_ring = s_class_get_method(k_player, "SetRingEmission", 1);
    }
    void* k_cv = s_class_from_name(g_asm_csharp_img, "Reptile", "CharacterVisual");
    if (k_cv) {
        g_k_cv = k_cv;
        g_t_cv = get_refl_type(k_cv);
        g_f_cv_tf = s_class_get_field(k_cv, "tf");
        g_f_cv_anim = s_class_get_field(k_cv, "anim");
        g_f_cv_char_obj = s_class_get_field(k_cv, "characterObject");
        g_f_cv_main_rend = s_class_get_field(k_cv, "mainRenderer");
        g_f_cv_move_style_props = s_class_get_field(k_cv, "moveStyleProps");
        g_f_cv_handl = s_class_get_field(k_cv, "handL");
        g_f_cv_handr = s_class_get_field(k_cv, "handR");
        g_f_cv_footl = s_class_get_field(k_cv, "footL");
        g_f_cv_footr = s_class_get_field(k_cv, "footR");
        g_f_cv_boostbone = s_class_get_field(k_cv, "boostpackBone");
        g_f_cv_vfx = s_class_get_field(k_cv, "VFX");
        g_f_cv_can_blink = s_class_get_field(k_cv, "canBlink");
        g_f_cv_hand_ik_l = s_class_get_field(k_cv, "handIKActiveL");
        g_f_cv_hand_ik_r = s_class_get_field(k_cv, "handIKActiveR");
        g_f_cv_feet_ik = s_class_get_field(k_cv, "feetIK");
        g_f_cv_is_girl = s_class_get_field(k_cv, "isGirl");
        g_f_cv_fs_hash = s_class_get_field(k_cv, "freestyleAnimHash");
        g_f_cv_bn_hash = s_class_get_field(k_cv, "bounceAnimHash");
        g_m_cv_init = find_method_sig(k_cv, "Init", 4, "Characters", "RuntimeAnimatorController");
        if (!g_m_cv_init) g_m_cv_init = s_class_get_method(k_cv, "Init", 4);
        g_m_cv_init_vfx = s_class_get_method(k_cv, "InitVFX", 1);
        g_m_cv_init_msp = s_class_get_method(k_cv, "InitMoveStyleProps", 1);
        void* m_fs = s_class_get_method(k_cv, "GetCharacterFreestyleAnim", 1);
        void* m_bn = s_class_get_method(k_cv, "GetCharacterBounceAnim", 1);
        g_m_cv_get_freestyle = m_fs;
        g_m_cv_get_bounce = m_bn;
        void* k_cc = s_class_from_name(g_asm_csharp_img, "Reptile", "CharacterConstructor");
        if (k_cc) g_m_cc_set_ms_skins = s_class_get_method(k_cc, "SetMoveStyleSkinsForCharacter", 2);
        void* k_aer = s_class_from_name(g_asm_csharp_img, "Reptile", "AnimationEventRelay");
        if (!k_aer) k_aer = s_class_from_name(g_asm_csharp_img, "", "AnimationEventRelay");
        if (k_aer) {
            g_t_aer = get_refl_type(k_aer);
            g_m_aer_init = s_class_get_method(k_aer, "Init", 0);
        }
        void* k_ga = s_class_from_name(g_asm_csharp_img, "Reptile", "GraffitiArt");
        void* k_am = s_class_from_name(g_asm_csharp_img, "Reptile", "AudioManager");
        void* k_sc = s_class_from_name(g_asm_csharp_img, "Reptile", "SfxCollection");
        diag_log("CB_API", "blink=%p free=%p bounce=%p graf=%p audio=%p sfx=%p",
                 g_f_cv_can_blink, m_fs, m_bn, k_ga, k_am, k_sc);
        diag_log("CB_SWAP_SYMS", "cv_t=%p init=%p vfx=%p msp=%p skins=%p aer=%p/%p vtf=%p ctrl=%p cc=%p vfxp=%p mspp=%p play=%p",
                 g_t_cv, g_m_cv_init, g_m_cv_init_vfx, g_m_cv_init_msp, g_m_cc_set_ms_skins,
                 g_t_aer, g_m_aer_init, g_f_pl_visual_tf, g_f_pl_anim_ctrl, g_f_pl_char_ctor,
                 g_f_pl_vfx_prefabs, g_f_pl_msp_prefabs, g_m_pl_play_anim);
    }

    g_k_byte = find_class_any(asms, count, "System", "Byte");
    g_k_tex2d = find_class_any(asms, count, "UnityEngine", "Texture2D");
    if (g_k_tex2d) {
        g_m_tex2d_ctor2 = find_method_sig(g_k_tex2d, ".ctor", 2, "Int32", "Int32");
        g_m_tex2d_set_px = find_method_sig(g_k_tex2d, "SetPixel", 3, "Int32", "Int32");
        g_m_tex2d_apply0 = find_method_sig(g_k_tex2d, "Apply", 0, NULL, NULL);
        g_t_tex2d = get_refl_type(g_k_tex2d);
    }
    void* k_imgc = find_class_any(asms, count, "UnityEngine", "ImageConversion");
    if (k_imgc) g_m_img_load = find_method_sig(k_imgc, "LoadImage", 2, "Texture2D", "Byte");
    void* k_comp = find_class_any(asms, count, "UnityEngine", "Component");
    if (k_comp) {
        g_k_component = k_comp;
        g_m_comp_get_go = s_class_get_method(k_comp, "get_gameObject", 0);
        g_m_comp_get_tf = s_class_get_method(k_comp, "get_transform", 0);
    }
    void* k_go = find_class_any(asms, count, "UnityEngine", "GameObject");
    if (k_go) {
        g_k_gameobject = k_go;
        g_m_go_get_comps_children = find_method_sig(k_go, "GetComponentsInChildren", 2, "System.Type", "Boolean");
        g_m_go_get_comp = find_method_sig(k_go, "GetComponent", 1, "System.Type", NULL);
        if (!g_m_go_get_comp) g_m_go_get_comp = s_class_get_method(k_go, "GetComponent", 1);
        g_t_gameobject = get_refl_type(k_go);
        g_m_go_get_tf = s_class_get_method(k_go, "get_transform", 0);
        g_m_go_set_active = s_class_get_method(k_go, "SetActive", 1);
        g_m_go_get_active_self = s_class_get_method(k_go, "get_activeSelf", 0);
        g_m_go_get_active_hier = s_class_get_method(k_go, "get_activeInHierarchy", 0);
        g_m_go_get_layer = s_class_get_method(k_go, "get_layer", 0);
        g_m_go_set_layer = s_class_get_method(k_go, "set_layer", 1);
        g_m_go_ctor1 = find_method_sig(k_go, ".ctor", 1, "String", NULL);
        g_m_go_add_comp = find_method_sig(k_go, "AddComponent", 1, "System.Type", NULL);
    }
    g_k_transform = find_class_any(asms, count, "UnityEngine", "Transform");
    if (g_k_transform) {
        g_m_tf_set_parent = find_method_sig(g_k_transform, "SetParent", 2, "Transform", "Boolean");
        g_m_tf_set_lpos = s_class_get_method(g_k_transform, "set_localPosition", 1);
        g_m_tf_set_lrot = s_class_get_method(g_k_transform, "set_localRotation", 1);
        g_m_tf_set_lscale = s_class_get_method(g_k_transform, "set_localScale", 1);
        g_m_tf_get_lpos = s_class_get_method(g_k_transform, "get_localPosition", 0);
        g_m_tf_get_lrot = s_class_get_method(g_k_transform, "get_localRotation", 0);
        g_m_tf_get_lscale = s_class_get_method(g_k_transform, "get_localScale", 0);
        g_m_tf_get_pos = s_class_get_method(g_k_transform, "get_position", 0);
        g_m_tf_get_rot = s_class_get_method(g_k_transform, "get_rotation", 0);
        g_m_tf_set_pos = s_class_get_method(g_k_transform, "set_position", 1);
        g_m_tf_set_rot = s_class_get_method(g_k_transform, "set_rotation", 1);
        g_m_tf_get_lossy_scale = s_class_get_method(g_k_transform, "get_lossyScale", 0);
        g_m_tf_child_cnt = s_class_get_method(g_k_transform, "get_childCount", 0);
        g_m_tf_get_child = s_class_get_method(g_k_transform, "GetChild", 1);
        g_m_tf_get_parent = s_class_get_method(g_k_transform, "get_parent", 0);
        if (!g_m_tf_get_parent) g_m_tf_get_parent = s_class_get_method(g_k_transform, "GetParent", 0);
        g_m_tf_get_fwd = s_class_get_method(g_k_transform, "get_forward", 0);
    }
    void* k_quat = find_class_any(asms, count, "UnityEngine", "Quaternion");
    if (k_quat) {
        g_m_quat_look_rot = find_method_sig(k_quat, "LookRotation", 1, "Vector3", NULL);
    }
    void* k_anim = find_class_any(asms, count, "UnityEngine", "Animator");
    if (k_anim) {
        g_t_animator = get_refl_type(k_anim);
        g_m_anim_get_bone = s_class_get_method(k_anim, "GetBoneTransform", 1);
        g_m_anim_get_is_human = s_class_get_method(k_anim, "get_isHuman", 0);
        g_m_anim_get_hscale = s_class_get_method(k_anim, "get_humanScale", 0);
        if (!g_m_anim_get_hscale && s_class_get_prop && s_prop_get_getter) {
            void* p_hs = s_class_get_prop(k_anim, "humanScale");
            if (p_hs) g_m_anim_get_hscale = s_prop_get_getter(p_hs);
        }
        g_m_anim_set_root_mot = s_class_get_method(k_anim, "set_applyRootMotion", 1);
        g_m_anim_set_cull = s_class_get_method(k_anim, "set_cullingMode", 1);
        g_m_anim_get_ctrl = s_class_get_method(k_anim, "get_runtimeAnimatorController", 0);
        g_m_anim_set_ctrl = s_class_get_method(k_anim, "set_runtimeAnimatorController", 1);
        g_m_anim_get_speed = s_class_get_method(k_anim, "get_speed", 0);
        g_m_anim_set_speed = s_class_get_method(k_anim, "set_speed", 1);
        g_m_anim_get_layers = s_class_get_method(k_anim, "get_layerCount", 0);
        g_m_anim_get_lw = s_class_get_method(k_anim, "GetLayerWeight", 1);
        g_m_anim_set_lw = s_class_get_method(k_anim, "SetLayerWeight", 2);
        g_m_anim_get_state = s_class_get_method(k_anim, "GetCurrentAnimatorStateInfo", 1);
        g_m_anim_play_hash = find_method_sig(k_anim, "Play", 3, "Int32", "Int32");
        g_m_anim_update = s_class_get_method(k_anim, "Update", 1);
        g_m_anim_get_float = find_method_sig(k_anim, "GetFloat", 1, "Int32", NULL);
        g_m_anim_set_float = find_method_sig(k_anim, "SetFloat", 2, "Int32", "Single");
        g_m_anim_get_bool = find_method_sig(k_anim, "GetBool", 1, "Int32", NULL);
        g_m_anim_set_bool = find_method_sig(k_anim, "SetBool", 2, "Int32", "Boolean");
        g_m_anim_get_int = find_method_sig(k_anim, "GetInteger", 1, "Int32", NULL);
        g_m_anim_set_int = find_method_sig(k_anim, "SetInteger", 2, "Int32", "Int32");
        g_m_anim_get_layer_name = find_method_sig(k_anim, "GetLayerName", 1, "Int32", NULL);
        g_m_anim_is_in_trans = find_method_sig(k_anim, "IsInTransition", 1, "Int32", NULL);
        g_m_anim_get_params = s_class_get_method(k_anim, "get_parameters", 0);
        g_m_anim_str_hash = find_method_sig(k_anim, "StringToHash", 1, "String", NULL);
    }
    void* k_acp = find_class_any(asms, count, "UnityEngine", "AnimatorControllerParameter");
    if (k_acp) {
        g_m_acp_get_hash = s_class_get_method(k_acp, "get_nameHash", 0);
        g_m_acp_get_type = s_class_get_method(k_acp, "get_type", 0);
    }
    void* k_behav = find_class_any(asms, count, "UnityEngine", "Behaviour");
    if (k_behav) {
        g_m_behav_get_en = s_class_get_method(k_behav, "get_enabled", 0);
        g_m_behav_set_en = s_class_get_method(k_behav, "set_enabled", 1);
    }
    void* k_asi_st = find_class_any(asms, count, "UnityEngine", "AnimatorStateInfo");
    if (k_asi_st) {
        g_m_asi_short_hash = s_class_get_method(k_asi_st, "get_shortNameHash", 0);
        g_m_asi_full_hash = s_class_get_method(k_asi_st, "get_fullPathHash", 0);
        g_m_asi_norm_time = s_class_get_method(k_asi_st, "get_normalizedTime", 0);
        g_m_asi_loop = s_class_get_method(k_asi_st, "get_loop", 0);
    }
    void* k_rend = find_class_any(asms, count, "UnityEngine", "Renderer");
    if (k_rend) {
        g_t_renderer = get_refl_type(k_rend);
        g_m_rend_get_mat = s_class_get_method(k_rend, "get_material", 0);
        g_m_rend_get_en = s_class_get_method(k_rend, "get_enabled", 0);
        g_m_rend_set_en = s_class_get_method(k_rend, "set_enabled", 1);
        g_m_rend_get_shmat = s_class_get_method(k_rend, "get_sharedMaterial", 0);
        g_m_rend_get_shmats = s_class_get_method(k_rend, "get_sharedMaterials", 0);
        g_m_rend_set_shmats = s_class_get_method(k_rend, "set_sharedMaterials", 1);
        g_m_rend_set_recv_sh = s_class_get_method(k_rend, "set_receiveShadows", 1);
        g_m_rend_get_bounds = s_class_get_method(k_rend, "get_bounds", 0);
    }
    void* k_mf = find_class_any(asms, count, "UnityEngine", "MeshFilter");
    if (k_mf) {
        g_t_mesh_filter = get_refl_type(k_mf);
        g_m_mf_get_shmesh = s_class_get_method(k_mf, "get_sharedMesh", 0);
    }
    void* k_mesh_sk = find_class_any(asms, count, "UnityEngine", "Mesh");
    if (k_mesh_sk) {
        g_m_mesh_get_readable = s_class_get_method(k_mesh_sk, "get_isReadable", 0);
        g_m_mesh_get_verts = s_class_get_method(k_mesh_sk, "get_vertices", 0);
        g_m_mesh_get_bounds = s_class_get_method(k_mesh_sk, "get_bounds", 0);
    }
    g_k_mesh_rend = find_class_any(asms, count, "UnityEngine", "MeshRenderer");
    g_k_psr = find_class_any(asms, count, "UnityEngine", "ParticleSystemRenderer");
    g_k_trail = find_class_any(asms, count, "UnityEngine", "TrailRenderer");
    if (g_k_trail) {
        g_t_trail_rend = get_refl_type(g_k_trail);
        g_m_trail_get_sw = s_class_get_method(g_k_trail, "get_startWidth", 0);
        g_m_trail_get_time = s_class_get_method(g_k_trail, "get_time", 0);
    }
    void* k_ps = find_class_any(asms, count, "UnityEngine", "ParticleSystem");
    if (k_ps) g_t_particle_sys = get_refl_type(k_ps);
    g_k_line = find_class_any(asms, count, "UnityEngine", "LineRenderer");
    g_k_sprite = find_class_any(asms, count, "UnityEngine", "SpriteRenderer");
    void* k_smr = find_class_any(asms, count, "UnityEngine", "SkinnedMeshRenderer");
    if (k_smr) {
        g_k_smr = k_smr;
        g_t_skinned_rend = get_refl_type(k_smr);
        g_m_smr_get_mesh = s_class_get_method(k_smr, "get_sharedMesh", 0);
        g_m_smr_set_mesh = s_class_get_method(k_smr, "set_sharedMesh", 1);
        g_m_smr_get_bones = s_class_get_method(k_smr, "get_bones", 0);
        g_m_smr_set_bones = s_class_get_method(k_smr, "set_bones", 1);
        g_m_smr_get_root = s_class_get_method(k_smr, "get_rootBone", 0);
        g_m_smr_set_root = s_class_get_method(k_smr, "set_rootBone", 1);
        g_m_smr_set_offscr = s_class_get_method(k_smr, "set_updateWhenOffscreen", 1);
    }
    void* k_mesh = find_class_any(asms, count, "UnityEngine", "Mesh");
    if (k_mesh) g_t_mesh = get_refl_type(k_mesh);
    g_k_mat = find_class_any(asms, count, "UnityEngine", "Material");
    if (g_k_mat) {
        g_t_material = get_refl_type(g_k_mat);
        g_m_mat_ctor_sh = find_method_sig(g_k_mat, ".ctor", 1, "Shader", NULL);
        g_m_mat_get_sh = s_class_get_method(g_k_mat, "get_shader", 0);
        g_m_mat_get_col = s_class_get_method(g_k_mat, "get_color", 0);
        g_m_mat_set_col = s_class_get_method(g_k_mat, "set_color", 1);
        g_m_mat_get_col_n = find_method_sig(g_k_mat, "GetColor", 1, "String", NULL);
        g_m_mat_set_col_n = find_method_sig(g_k_mat, "SetColor", 2, "String", "Color");
        g_m_mat_get_flt_n = find_method_sig(g_k_mat, "GetFloat", 1, "String", NULL);
        g_m_mat_set_flt_n = find_method_sig(g_k_mat, "SetFloat", 2, "String", "Single");
        g_m_mat_has_prop_n = find_method_sig(g_k_mat, "HasProperty", 1, "String", NULL);
        g_m_mat_get_tex = s_class_get_method(g_k_mat, "get_mainTexture", 0);
        g_m_mat_set_tex = s_class_get_method(g_k_mat, "set_mainTexture", 1);
        g_m_mat_get_tex_n = find_method_sig(g_k_mat, "GetTexture", 1, "String", NULL);
        g_m_mat_set_tex_n = find_method_sig(g_k_mat, "SetTexture", 2, "String", "Texture");
        g_m_mat_en_kw = find_method_sig(g_k_mat, "EnableKeyword", 1, "String", NULL);
    }
    if (g_k_mat) {
        g_m_mat_get_rq = s_class_get_method(g_k_mat, "get_renderQueue", 0);
        g_m_mat_get_tscale = s_class_get_method(g_k_mat, "get_mainTextureScale", 0);
        g_m_mat_set_tscale = s_class_get_method(g_k_mat, "set_mainTextureScale", 1);
        g_m_mat_get_toff = s_class_get_method(g_k_mat, "get_mainTextureOffset", 0);
        g_m_mat_set_toff = s_class_get_method(g_k_mat, "set_mainTextureOffset", 1);
    }
    void* k_sh = find_class_any(asms, count, "UnityEngine", "Shader");
    if (k_sh) {
        g_t_shader = get_refl_type(k_sh);
        g_m_sh_find = find_method_sig(k_sh, "Find", 1, "String", NULL);
        g_m_sh_get_name = s_class_get_method(k_sh, "get_name", 0);
        g_m_sh_get_supported = s_class_get_method(k_sh, "get_isSupported", 0);
    }
    void* k_res = find_class_any(asms, count, "UnityEngine", "Resources");
    if (k_res) {
        g_m_res_find_all = find_method_sig(k_res, "FindObjectsOfTypeAll", 1, "Type", NULL);
    }
    void* k_ab = find_class_any(asms, count, "UnityEngine", "AssetBundle");
    if (k_ab) {
        g_m_ab_load_file = find_method_sig(k_ab, "LoadFromFile", 1, "String", NULL);
        g_m_ab_load_asset = find_method_sig(k_ab, "LoadAsset", 2, "String", "Type");
        g_m_ab_unload = find_method_sig(k_ab, "Unload", 1, "Boolean", NULL);
        g_m_ab_load_all = find_method_sig(k_ab, "LoadAllAssets", 1, "Type", NULL);
        g_m_ab_load_all0 = find_method_sig(k_ab, "LoadAllAssets", 0, NULL, NULL);
    }
    if (!g_icall_ab_get_names && s_resolve_icall) {
        g_icall_ab_get_names = (fn_ab_get_names)s_resolve_icall("UnityEngine.AssetBundle::GetAllAssetNames");
    }
    brc_cbb_set_diag_logger(diag_log_cb);
    diag_log("SYMS", "ab lf=%p la=%p ul=%p all=%p all0=%p ic_names=%p sh_find=%p cv_f=%p inst=%p",
             g_m_ab_load_file, g_m_ab_load_asset, g_m_ab_unload, g_m_ab_load_all, g_m_ab_load_all0,
             (void*)g_icall_ab_get_names, g_m_sh_find, g_f_pl_char_visual, g_m_uobj_inst1);
    void* k_ats = s_class_from_name(g_asm_csharp_img, "Reptile.AndroidPort", "AndroidTouchSettings");
    if (k_ats) {
        g_m_ats_get_mode = s_class_get_method(k_ats, "get_Mode", 0);
        g_m_ats_set_mode = s_class_get_method(k_ats, "set_Mode", 1);
    }
    void* k_ato = s_class_from_name(g_asm_csharp_img, "Reptile.AndroidPort", "AndroidTouchOverlay");
    if (k_ato) {
        g_f_ato_instance = s_class_get_field(k_ato, "s_instance");
        g_m_ato_set_orbit = s_class_get_method(k_ato, "set_IsTouchCameraOrbitActive", 1);
    }
    void* k_atoui = s_class_from_name(g_asm_csharp_img, "Reptile.AndroidPort", "AndroidTouchOptionsUi");
    if (k_atoui) {
        g_f_atoui_instance = s_class_get_field(k_atoui, "s_instance");
    }
    void* k_sbui = s_class_from_name(g_asm_csharp_img, "Reptile.AndroidPort", "AndroidSaveBackupUi");
    if (k_sbui) {
        g_f_sbui_instance = s_class_get_field(k_sbui, "s_instance");
        g_f_sbui_touch_btn = s_class_get_field(k_sbui, "touchButton");
    }

    void* k_stats = s_class_from_name(g_asm_csharp_img, "Reptile", "MovementStats");
    if (k_stats) {
        g_f_stats_run_spd = s_class_get_field(k_stats, "runSpeed");
        g_f_stats_grind_spd = s_class_get_field(k_stats, "grindSpeed");
    }

    void* k_time = find_class_any(asms, count, "UnityEngine", "Time");
    if (k_time) g_m_time_frame_count = s_class_get_method(k_time, "get_frameCount", 0);
    void* k_setup = s_class_from_name(g_asm_csharp_img, "Reptile.AndroidPort", "AndroidSetupScreen");
    if (k_setup) g_m_setup_is_showing = s_class_get_method(k_setup, "get_IsShowing", 0);
    void* k_splash = s_class_from_name(g_asm_csharp_img, "Reptile", "SplashScreen");
    if (k_splash) g_m_splash_any_key = s_class_get_method(k_splash, "get_AnyKeyPromptVisible", 0);
    void* k_core = s_class_from_name(g_asm_csharp_img, "Reptile", "Core");
    if (k_core) {
        g_m_core_get_instance = s_class_get_method(k_core, "get_Instance", 0);
        g_f_core_instance = s_class_get_field(k_core, "instance");
        g_m_core_get_ui = s_class_get_method(k_core, "get_UIManager", 0);
        g_m_core_get_bm = s_class_get_method(k_core, "get_BaseModule", 0);
        g_m_core_get_audio = s_class_get_method(k_core, "get_AudioManager", 0);
    }
    if (k_player) g_f_pl_audio_mgr = s_class_get_field(k_player, "audioManager");
    g_k_graf_loader = s_class_from_name(g_asm_csharp_img, "Reptile", "GraffitiLoader");
    if (g_k_graf_loader) {
        g_t_graf_loader = get_refl_type(g_k_graf_loader);
        g_f_gl_info = s_class_get_field(g_k_graf_loader, "graffitiArtInfo");
    }
    g_k_graf_art_info = s_class_from_name(g_asm_csharp_img, "Reptile", "GraffitiArtInfo");
    if (g_k_graf_art_info) {
        g_t_graf_art_info = get_refl_type(g_k_graf_art_info);
        g_m_gai_find_char = s_class_get_method(g_k_graf_art_info, "FindByCharacter", 1);
    }
    g_k_graf_art = s_class_from_name(g_asm_csharp_img, "Reptile", "GraffitiArt");
    if (g_k_graf_art) {
        g_f_ga_mat = s_class_get_field(g_k_graf_art, "graffitiMaterial");
        g_f_ga_title = s_class_get_field(g_k_graf_art, "title");
        g_f_ga_artist = s_class_get_field(g_k_graf_art, "artistName");
        if (!g_f_ga_artist) g_f_ga_artist = s_class_get_field(g_k_graf_art, "artist");
    }
    g_k_audio_mgr = s_class_from_name(g_asm_csharp_img, "Reptile", "AudioManager");
    if (g_k_audio_mgr) {
        g_t_audio_mgr = get_refl_type(g_k_audio_mgr);
        g_f_am_sfx_lib = s_class_get_field(g_k_audio_mgr, "sfxLibrary");
        if (!g_f_am_sfx_lib) g_f_am_sfx_lib = s_class_get_field(g_k_audio_mgr, "SfxLibrary");
        g_m_am_get_voice_col = s_class_get_method(g_k_audio_mgr, "GetCharacterVoiceSfxCollection", 1);
    }
    g_k_sfx_lib = s_class_from_name(g_asm_csharp_img, "Reptile", "SfxLibrary");
    if (g_k_sfx_lib) {
        g_t_sfx_lib = get_refl_type(g_k_sfx_lib);
        g_m_sl_get_col = s_class_get_method(g_k_sfx_lib, "GetSfxCollectionById", 1);
    }
    g_k_sfx_col = s_class_from_name(g_asm_csharp_img, "Reptile", "SfxCollection");
    if (g_k_sfx_col) g_f_sc_containers = s_class_get_field(g_k_sfx_col, "audioClipContainers");
    g_k_audioclip = find_class_any(asms, count, "UnityEngine", "AudioClip");
    if (g_k_audioclip) {
        g_t_audioclip = get_refl_type(g_k_audioclip);
        g_m_ac_load_data = s_class_get_method(g_k_audioclip, "LoadAudioData", 0);
    }
    {
        void* k_acid = s_class_from_name(g_asm_csharp_img, "Reptile", "AudioClipID");
        static const char* const ac_names[7] = {
            "VoiceDie", "VoiceDieFall", "VoiceTalk", "VoiceBoostTrick",
            "VoiceCombo", "VoiceGetHit", "VoiceJump"
        };
        if (k_acid && s_field_static_get) {
            for (int i = 0; i < 7; i++) {
                void* fld = s_class_get_field(k_acid, ac_names[i]);
                if (fld) {
                    int32_t v = -9999;
                    s_field_static_get(fld, &v);
                    g_cb_voice_clip_ids[i] = v;
                }
            }
        }
    }
    diag_log("CB_MEDIA_SYMS", "gai=%p find=%p ga=%p/%p/%p/%p am=%p/%p/%p sl=%p/%p sc=%p/%p ac=%p/%p ids=[%d,%d,%d,%d,%d,%d,%d]",
             g_k_graf_art_info, g_m_gai_find_char, g_k_graf_art, g_f_ga_mat, g_f_ga_title, g_f_ga_artist,
             g_k_audio_mgr, g_f_am_sfx_lib, g_m_am_get_voice_col,
             g_k_sfx_lib, g_m_sl_get_col, g_k_sfx_col, g_f_sc_containers,
             g_k_audioclip, g_m_ac_load_data,
             g_cb_voice_clip_ids[0], g_cb_voice_clip_ids[1], g_cb_voice_clip_ids[2], g_cb_voice_clip_ids[3],
             g_cb_voice_clip_ids[4], g_cb_voice_clip_ids[5], g_cb_voice_clip_ids[6]);
    if (g_k_base_module) {
        g_m_bm_is_loading = s_class_get_method(g_k_base_module, "get_IsLoading", 0);
        g_m_bm_is_playing = s_class_get_method(g_k_base_module, "get_IsPlayingInStage", 0);
        g_m_bm_is_paused_m = s_class_get_method(g_k_base_module, "get_IsInGamePaused", 0);
    }
    void* k_ui = s_class_from_name(g_asm_csharp_img, "Reptile", "UIManager");
    if (k_ui) {
        g_m_ui_is_init = s_class_get_method(k_ui, "get_IsInitialized", 0);
        g_m_ui_get_overlay = s_class_get_method(k_ui, "get_Overlay", 0);
        g_m_ui_is_showing_menu = s_class_get_method(k_ui, "get_IsShowingAnyMenu", 0);
        g_m_ui_is_top_menu = s_class_get_method(k_ui, "IsTopMenu", 1);
        g_f_ui_dance_ui = s_class_get_field(k_ui, "danceAbilityUI");
        g_f_ui_notif_ui = s_class_get_field(k_ui, "gameNotificationUI");
    }
    void* k_seq = s_class_from_name(g_asm_csharp_img, "Reptile", "SequenceHandler");
    if (k_seq) {
        g_f_seq_instance = s_class_get_field(k_seq, "instance");
        g_m_seq_is_in = s_class_get_method(k_seq, "IsInSequence", 0);
    }
    if (g_k_world_handler) {
        g_m_wh_get_cur_player = s_class_get_method(g_k_world_handler, "GetCurrentPlayer", 0);
    }
    if (k_player) {
        g_m_pl_is_busy_seq = s_class_get_method(k_player, "IsBusyWithSequence", 0);
    }

    if (g_k_world_handler && g_f_pl_boost_charge) {
        __atomic_fetch_or(&g_diag_flags, 1 << 9, __ATOMIC_RELAXED);
    }
}

static void resolve_music_syms(const void** asms, size_t count) {
    if (g_music_syms_resolved || !g_asm_csharp_img) return;
    g_music_syms_resolved = 1;

    void* k_uwrm = find_class_any(asms, count, "UnityEngine.Networking", "UnityWebRequestMultimedia");
    if (k_uwrm) g_m_uwr_get_audio = s_class_get_method(k_uwrm, "GetAudioClip", 2);

    void* k_uwr = find_class_any(asms, count, "UnityEngine.Networking", "UnityWebRequest");
    if (k_uwr) {
        g_m_uwr_send = s_class_get_method(k_uwr, "SendWebRequest", 0);
        g_m_uwr_is_done = s_class_get_method(k_uwr, "get_isDone", 0);
        g_m_uwr_dispose = s_class_get_method(k_uwr, "Dispose", 0);
    }

    void* k_dlac = find_class_any(asms, count, "UnityEngine.Networking", "DownloadHandlerAudioClip");
    if (k_dlac) g_m_dl_get_content = s_class_get_method(k_dlac, "GetContent", 1);

    g_k_music_track = s_class_from_name(g_asm_csharp_img, "Reptile", "MusicTrack");
    if (g_k_music_track) {
        g_m_mt_ctor = s_class_get_method(g_k_music_track, ".ctor", 0);
        g_f_mt_clip = s_class_get_field(g_k_music_track, "AudioClip");
        g_f_mt_title = s_class_get_field(g_k_music_track, "Title");
        g_f_mt_artist = s_class_get_field(g_k_music_track, "Artist");
        g_f_mt_repeatable = s_class_get_field(g_k_music_track, "isRepeatable");
    }

    void* k_mp = s_class_from_name(g_asm_csharp_img, "Reptile", "MusicPlayer");
    if (k_mp) {
        g_m_mp_add_track = s_class_get_method(k_mp, "AddMusicTrack", 1);
        g_m_mp_add_buf = s_class_get_method(k_mp, "AddAndBufferAsCurrentTrack", 1);
        g_m_mp_clear = s_class_get_method(k_mp, "Clear", 0);
        g_m_mp_play = s_class_get_method(k_mp, "Play", 0);
        g_m_mp_play_next = s_class_get_method(k_mp, "PlayNext", 0);
        g_m_mp_play_prev = s_class_get_method(k_mp, "PlayPrevious", 0);
        g_m_mp_cur_idx = s_class_get_method(k_mp, "get_CurrentTrackIndex", 0);
        g_m_mp_get_track = s_class_get_method(k_mp, "GetMusicTrack", 1);
    }

    void* k_mlp = s_class_from_name(g_asm_csharp_img, "Reptile", "MusicLibraryPlayer");
    if (k_mlp) {
        g_m_mlp_add_track = s_class_get_method(k_mlp, "AddTrack", 1);
        g_m_mlp_start_track = s_class_get_method(k_mlp, "StartTrack", 2);
    }
}

static void tick_custom_music_on_main_thread(void) {
    if (!g_music_syms_resolved || !s_string_new || !s_object_new || !g_m_uwr_get_audio || !g_m_uwr_send) return;
    if (!g_f_bm_instance || !g_f_bm_music_player) return;

    void* bm = NULL;
    s_field_static_get(g_f_bm_instance, &bm);
    if (!is_unity_obj_alive(bm)) return;

    void* mp = NULL;
    s_field_get(bm, g_f_bm_music_player, &mp);
    if (!mp) return;

    void* mlp = NULL;
    if (g_f_bm_music_lib_player) s_field_get(bm, g_f_bm_music_lib_player, &mlp);

    /* Handle clear / skip next / prev requests */
    int do_clear = 0, do_skip = 0, do_prev = 0;
    pthread_mutex_lock(&g_music_lock);
    if (g_mod_clear_music_req) {
        do_clear = 1;
        g_mod_clear_music_req = 0;
    }
    if (g_mod_skip_track_req) {
        do_skip = 1;
        g_mod_skip_track_req = 0;
    }
    if (g_mod_prev_track_req) {
        do_prev = 1;
        g_mod_prev_track_req = 0;
    }
    pthread_mutex_unlock(&g_music_lock);
    if (do_clear && g_m_mp_clear) {
        void* exc = NULL;
        s_runtime_invoke(g_m_mp_clear, mp, NULL, &exc);
        g_last_track_idx = -999;
    }
    if (do_skip && g_m_mp_play_next) {
        void* exc = NULL;
        s_runtime_invoke(g_m_mp_play_next, mp, NULL, &exc);
        g_last_track_idx = -999;
    }
    if (do_prev && g_m_mp_play_prev) {
        void* exc = NULL;
        s_runtime_invoke(g_m_mp_play_prev, mp, NULL, &exc);
        g_last_track_idx = -999;
    }

    /* Periodically cache currently playing track title safely on main thread */
    if (++g_cur_track_poll_tick >= 20 && g_m_mp_cur_idx && g_m_mp_get_track && g_f_mt_title) {
        g_cur_track_poll_tick = 0;
        void* exc_i = NULL;
        void* idx_box = s_runtime_invoke(g_m_mp_cur_idx, mp, NULL, &exc_i);
        if (!exc_i && idx_box) {
            int32_t cur_idx = *(const int32_t*)((const uint8_t*)idx_box + 0x10);
            if (cur_idx != g_last_track_idx) {
                g_last_track_idx = cur_idx;
                char tmp_title[256] = "";
                if (cur_idx >= 0) {
                    void* g_args[1] = { &cur_idx };
                    void* exc_t = NULL;
                    void* cur_tr = s_runtime_invoke(g_m_mp_get_track, mp, g_args, &exc_t);
                    if (!exc_t && cur_tr) {
                        void* tstr = NULL;
                        s_field_get(cur_tr, g_f_mt_title, &tstr);
                        if (tstr) {
                            const uint8_t* sp = (const uint8_t*)tstr;
                            int32_t slen = *(const int32_t*)(sp + 0x10);
                            if (slen > 0 && slen < 1024) {
                                const uint16_t* u16 = (const uint16_t*)(sp + 0x14);
                                int out_p = 0;
                                for (int i = 0; i < slen && out_p < 250; i++) {
                                    uint16_t ch = u16[i];
                                    if (ch < 0x80) {
                                        tmp_title[out_p++] = (char)ch;
                                    } else if (ch < 0x800 && out_p < 249) {
                                        tmp_title[out_p++] = (char)(0xC0 | (ch >> 6));
                                        tmp_title[out_p++] = (char)(0x80 | (ch & 0x3F));
                                    } else if (out_p < 248) {
                                        tmp_title[out_p++] = (char)(0xE0 | (ch >> 12));
                                        tmp_title[out_p++] = (char)(0x80 | ((ch >> 6) & 0x3F));
                                        tmp_title[out_p++] = (char)(0x80 | (ch & 0x3F));
                                    }
                                }
                                tmp_title[out_p] = '\0';
                            }
                        }
                    }
                }
                pthread_mutex_lock(&g_music_lock);
                memcpy(g_cur_track_title, tmp_title, sizeof(g_cur_track_title));
                pthread_mutex_unlock(&g_music_lock);
            }
        }
    }

    /* Poll active async UnityWebRequest */
    if (g_active_uwr && g_m_uwr_is_done && g_m_dl_get_content && g_k_music_track && g_m_mp_add_track) {
        void* exc = NULL;
        void* done_box = s_runtime_invoke(g_m_uwr_is_done, g_active_uwr, NULL, &exc);
        uint8_t is_done = (!exc && done_box) ? *(const uint8_t*)((const uint8_t*)done_box + 0x10) : 0;
        if (is_done) {
            void* c_args[1] = { g_active_uwr };
            void* exc2 = NULL;
            void* clip = s_runtime_invoke(g_m_dl_get_content, NULL, c_args, &exc2);
            if (!exc2 && is_unity_obj_alive(clip)) {
                void* track = s_object_new(g_k_music_track);
                if (track) {
                    if (g_m_mt_ctor) {
                        void* exc3 = NULL;
                        s_runtime_invoke(g_m_mt_ctor, track, NULL, &exc3);
                    }
                    if (g_f_mt_clip) s_field_set(track, g_f_mt_clip, clip);
                    if (g_f_mt_title && g_active_title) {
                        void* tstr = s_string_new(g_active_title);
                        if (tstr) s_field_set(track, g_f_mt_title, tstr);
                    }
                    if (g_f_mt_artist) {
                        void* astr = s_string_new("Custom Mod");
                        if (astr) s_field_set(track, g_f_mt_artist, astr);
                    }
                    if (g_f_mt_repeatable) {
                        uint8_t rep = 1;
                        s_field_set(track, g_f_mt_repeatable, &rep);
                    }
                    if (s_gchandle_new && g_track_gc_count < MAX_LOADED_TRACKS) {
                        g_track_gchandles[g_track_gc_count++] = s_gchandle_new(track, 0);
                    }
                    void* add_args[1] = { track };
                    if (g_active_play_now && g_m_mp_add_buf) {
                        void* exc4 = NULL;
                        s_runtime_invoke(g_m_mp_add_buf, mp, add_args, &exc4);
                        if (g_m_mp_play) {
                            void* exc_p = NULL;
                            s_runtime_invoke(g_m_mp_play, mp, NULL, &exc_p);
                        }
                        if (mlp && g_m_mlp_add_track) {
                            void* exc5 = NULL;
                            s_runtime_invoke(g_m_mlp_add_track, mlp, add_args, &exc5);
                        }
                        g_last_track_idx = -999;
                    } else {
                        void* exc4 = NULL;
                        s_runtime_invoke(g_m_mp_add_track, mp, add_args, &exc4);
                        if (mlp && g_m_mlp_add_track) {
                            void* exc5 = NULL;
                            s_runtime_invoke(g_m_mlp_add_track, mlp, add_args, &exc5);
                        }
                        if (g_active_play_now && mlp && g_m_mlp_start_track) {
                            int32_t st_idx = 0;
                            void* st_args[2] = { track, &st_idx };
                            void* exc6 = NULL;
                            s_runtime_invoke(g_m_mlp_start_track, mlp, st_args, &exc6);
                        }
                    }
                }
            }
            if (g_m_uwr_dispose) {
                void* excd = NULL;
                s_runtime_invoke(g_m_uwr_dispose, g_active_uwr, NULL, &excd);
            }
            if (s_gchandle_free && g_active_uwr_gc) {
                s_gchandle_free(g_active_uwr_gc);
            }
            g_active_uwr = NULL;
            g_active_uwr_gc = 0;
            if (g_active_title) { free(g_active_title); g_active_title = NULL; }
            g_active_play_now = 0;
        }
        return;
    }

    /* Dequeue next track request */
    MusicReq req = { NULL, NULL, 13, 0 };
    int has_req = 0;
    pthread_mutex_lock(&g_music_lock);
    if (g_music_q_head != g_music_q_tail) {
        req = g_music_queue[g_music_q_head];
        g_music_queue[g_music_q_head].uri = NULL;
        g_music_queue[g_music_q_head].title = NULL;
        g_music_q_head = (g_music_q_head + 1) % MAX_PENDING_MUSIC;
        has_req = 1;
    }
    pthread_mutex_unlock(&g_music_lock);

    if (has_req && req.uri) {
        void* ustr = s_string_new(req.uri);
        if (ustr) {
            int32_t atype = (int32_t)req.audio_type;
            void* args[2] = { ustr, &atype };
            void* exc = NULL;
            void* uwr = s_runtime_invoke(g_m_uwr_get_audio, NULL, args, &exc);
            if (!exc && uwr) {
                void* exc2 = NULL;
                s_runtime_invoke(g_m_uwr_send, uwr, NULL, &exc2);
                if (!exc2) {
                    g_active_uwr = uwr;
                    g_active_uwr_gc = s_gchandle_new ? s_gchandle_new(uwr, 0) : 0;
                    g_active_title = req.title;
                    req.title = NULL;
                    g_active_play_now = req.play_now;
                }
            }
        }
        if (req.uri) free(req.uri);
        if (req.title) free(req.title);
    }
}

static void destroy_component_go(void* comp) {
    if (!is_unity_obj_alive(comp) || !g_m_comp_get_go) return;
    void* exc = NULL;
    void* go = s_runtime_invoke(g_m_comp_get_go, comp, NULL, &exc);
    if (exc || !is_unity_obj_alive(go)) return;
    void* dfn = g_m_uobj_destroy_imm1 ? g_m_uobj_destroy_imm1 : g_m_uobj_destroy1;
    if (dfn) {
        void* a[1] = { go };
        void* exc2 = NULL;
        s_runtime_invoke(dfn, NULL, a, &exc2);
    } else if (g_m_go_set_active) {
        uint8_t off = 0;
        void* a[1] = { &off };
        void* exc2 = NULL;
        s_runtime_invoke(g_m_go_set_active, go, a, &exc2);
    }
}

static void kill_builtin_v110_touch_on_main_thread(void) {
    if (!s_runtime_invoke) return;
    if (g_m_ats_set_mode) {
        int need_set = !g_ats_mode_forced;
        if (g_m_ats_get_mode) {
            void* exc_g = NULL;
            void* res = s_runtime_invoke(g_m_ats_get_mode, NULL, NULL, &exc_g);
            if (!exc_g && res) {
                int32_t cur_m = *(const int32_t*)((const uint8_t*)res + 0x10);
                if (cur_m != 2) need_set = 1;
            }
        }
        if (need_set) {
            int32_t m = 2; /* 2=Off */
            void* a[1] = { &m };
            void* exc_s = NULL;
            s_runtime_invoke(g_m_ats_set_mode, NULL, a, &exc_s);
            g_ats_mode_forced = 1;
        }
    }
    if (g_f_ato_instance && s_field_static_get) {
        void* ato = NULL;
        s_field_static_get(g_f_ato_instance, &ato);
        if (is_unity_obj_alive(ato)) {
            destroy_component_go(ato);
            if (g_m_ato_set_orbit) {
                uint8_t off = 0;
                void* a[1] = { &off };
                void* exc_o = NULL;
                s_runtime_invoke(g_m_ato_set_orbit, NULL, a, &exc_o);
            }
        }
    }
    if (g_f_atoui_instance && s_field_static_get) {
        void* atoui = NULL;
        s_field_static_get(g_f_atoui_instance, &atoui);
        if (is_unity_obj_alive(atoui)) {
            destroy_component_go(atoui);
        }
    }
    if (g_f_sbui_instance && g_f_sbui_touch_btn && s_field_static_get && s_field_get && g_m_comp_get_go && g_m_go_set_active) {
        void* sbui = NULL;
        s_field_static_get(g_f_sbui_instance, &sbui);
        if (is_unity_obj_alive(sbui)) {
            void* tbtn = NULL;
            s_field_get(sbui, g_f_sbui_touch_btn, &tbtn);
            if (is_unity_obj_alive(tbtn) && tbtn != g_hidden_sbui_touch_btn) {
                void* exc = NULL;
                void* go = s_runtime_invoke(g_m_comp_get_go, tbtn, NULL, &exc);
                if (!exc && is_unity_obj_alive(go)) {
                    uint8_t off = 0;
                    void* a[1] = { &off };
                    void* exc2 = NULL;
                    s_runtime_invoke(g_m_go_set_active, go, a, &exc2);
                    if (!exc2) g_hidden_sbui_touch_btn = tbtn;
                }
            }
        }
    }
}

static void vbtn_tick_on_main_thread(void) {
    if (!g_classes_ok || !g_shared_obj || !s_runtime_invoke) return;
    int do_clear = 0, en_req = 0, en_val = 0;
    VBtnSlot snap[MAX_VBTNS];
    pthread_mutex_lock(&g_vbtn_lock);
    en_req = g_virtual_enabled_req;
    en_val = g_virtual_enabled_val;
    g_virtual_enabled_req = 0;
    do_clear = g_vbtn_clear_req;
    g_vbtn_clear_req = 0;
    for (int i = 0; i < MAX_VBTNS; i++) {
        snap[i] = g_vbtns[i];
        if (do_clear) {
            g_vbtns[i].desired_held = 0;
            g_vbtns[i].applied_held = 0;
            g_vbtns[i].pending_press = 0;
            g_vbtns[i].pending_release = 0;
        } else {
            g_vbtns[i].pending_press = 0;
            g_vbtns[i].pending_release = 0;
            g_vbtns[i].applied_held = g_vbtns[i].desired_held;
        }
    }
    pthread_mutex_unlock(&g_vbtn_lock);

    if (en_req) {
        g_virtual_enabled_desired = en_val ? 1 : 0;
    }
    uint8_t cur_en = 0;
    if (g_enabled_field && s_field_get) {
        s_field_get(g_shared_obj, g_enabled_field, &cur_en);
    }
    if (en_req || (cur_en != (uint8_t)g_virtual_enabled_desired)) {
        uint8_t b = g_virtual_enabled_desired ? 1 : 0;
        if (g_enabled_field && s_field_set) s_field_set(g_shared_obj, g_enabled_field, &b);
        if (g_m_al_set_virtual_active) {
            void* a1[1] = { &b }; void* exc_e = NULL;
            s_runtime_invoke(g_m_al_set_virtual_active, NULL, a1, &exc_e);
        }
    }
    if (g_late_frame_method) {
        void* exc_lf = NULL;
        s_runtime_invoke(g_late_frame_method, g_shared_obj, NULL, &exc_lf);
    }
    if (do_clear && g_clear_held_method) {
        void* exc = NULL;
        s_runtime_invoke(g_clear_held_method, g_shared_obj, NULL, &exc);
        return;
    }

    for (int i = 0; i < MAX_VBTNS; i++) {
        if (!snap[i].used) continue;
        int32_t act = snap[i].action_id;
        if (snap[i].pending_press && !snap[i].desired_held) {
            /* Ultra-fast tap: trigger down pulse for 1 frame, but keep held=false so it never repeats/sticks */
            if (g_press_btn_method) {
                void* a1[1] = { &act };
                void* exc = NULL;
                s_runtime_invoke(g_press_btn_method, g_shared_obj, a1, &exc);
            }
            if (g_set_btn_method) {
                uint8_t off = 0;
                void* a2[2] = { &act, &off };
                void* exc = NULL;
                s_runtime_invoke(g_set_btn_method, g_shared_obj, a2, &exc);
            }
        } else if (snap[i].pending_press && snap[i].desired_held) {
            if (g_press_btn_method) {
                void* a1[1] = { &act };
                void* exc = NULL;
                s_runtime_invoke(g_press_btn_method, g_shared_obj, a1, &exc);
            } else if (g_set_btn_method) {
                uint8_t on = 1;
                void* a2[2] = { &act, &on };
                void* exc = NULL;
                s_runtime_invoke(g_set_btn_method, g_shared_obj, a2, &exc);
            }
        } else if (!snap[i].desired_held && (snap[i].pending_release || snap[i].applied_held)) {
            if (g_release_btn_method) {
                void* a1[1] = { &act };
                void* exc = NULL;
                s_runtime_invoke(g_release_btn_method, g_shared_obj, a1, &exc);
            }
            if (g_set_btn_method) {
                uint8_t off = 0;
                void* a2[2] = { &act, &off };
                void* exc = NULL;
                s_runtime_invoke(g_set_btn_method, g_shared_obj, a2, &exc);
            }
        } else if (snap[i].desired_held && !snap[i].applied_held && g_set_btn_method) {
            uint8_t on = 1;
            void* a2[2] = { &act, &on };
            void* exc = NULL;
            s_runtime_invoke(g_set_btn_method, g_shared_obj, a2, &exc);
        }
    }
}

static void cache_orig_mat(void* mat) {
    if (!mat || !g_m_mat_get_tex) return;
    for (int i = 0; i < g_orig_mat_tex_count; i++) {
        if (g_orig_mat_tex[i].mat == mat) return;
    }
    if (g_orig_mat_tex_count >= MAX_ORIG_MAT_TEX) return;
    void* exc = NULL;
    void* orig_t = s_runtime_invoke(g_m_mat_get_tex, mat, NULL, &exc);
    if (!exc) {
        g_orig_mat_tex[g_orig_mat_tex_count].mat = mat;
        g_orig_mat_tex[g_orig_mat_tex_count].orig_tex = orig_t;
        g_orig_mat_tex_count++;
    }
}

static void apply_tex_to_player_visual(void* pl, void* tex) {
    if (!is_unity_obj_alive(pl) || !tex || !g_f_pl_char_visual || !g_m_comp_get_go || !g_m_go_get_comps_children || !g_m_rend_get_mat || !g_m_mat_set_tex) return;
    void* cv = NULL;
    s_field_get(pl, g_f_pl_char_visual, &cv);
    if (!is_unity_obj_alive(cv)) return;
    void* exc = NULL;
    void* go = s_runtime_invoke(g_m_comp_get_go, cv, NULL, &exc);
    if (exc || !is_unity_obj_alive(go)) return;
    void* rtype = g_t_skinned_rend ? g_t_skinned_rend : g_t_renderer;
    if (!rtype) return;
    uint8_t inc_inact = 0;
    void* args[2] = { rtype, &inc_inact };
    exc = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, go, args, &exc);
    if (exc || !arr) return;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    void** items = (void**)((uint8_t*)arr + 0x20);
    for (int32_t i = 0; i < len; i++) {
        void* r = items[i];
        if (!is_unity_obj_alive(r)) continue;
        void* exc2 = NULL;
        void* mat = s_runtime_invoke(g_m_rend_get_mat, r, NULL, &exc2);
        if (exc2 || !is_unity_obj_alive(mat)) continue;
        cache_orig_mat(mat);
        void* margs[1] = { tex };
        void* exc3 = NULL;
        s_runtime_invoke(g_m_mat_set_tex, mat, margs, &exc3);
    }
}

static void apply_mesh_to_player_visual(void* pl, void* mesh) {
    if (!is_unity_obj_alive(pl) || !mesh || !g_f_pl_char_visual || !g_m_comp_get_go || !g_m_go_get_comps_children || !g_t_skinned_rend || !g_m_smr_get_mesh || !g_m_smr_set_mesh) return;
    void* cv = NULL;
    s_field_get(pl, g_f_pl_char_visual, &cv);
    if (!is_unity_obj_alive(cv)) return;
    void* exc = NULL;
    void* go = s_runtime_invoke(g_m_comp_get_go, cv, NULL, &exc);
    if (exc || !is_unity_obj_alive(go)) return;
    uint8_t inc_inact = 0;
    void* args[2] = { g_t_skinned_rend, &inc_inact };
    exc = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, go, args, &exc);
    if (exc || !arr) return;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    void** items = (void**)((uint8_t*)arr + 0x20);
    for (int32_t i = 0; i < len; i++) {
        void* smr = items[i];
        if (!is_unity_obj_alive(smr)) continue;
        if (!g_orig_smr) {
            void* exc2 = NULL;
            void* om = s_runtime_invoke(g_m_smr_get_mesh, smr, NULL, &exc2);
            if (!exc2 && om) { g_orig_smr = smr; g_orig_smr_mesh = om; }
        }
        void* margs[1] = { mesh };
        void* exc3 = NULL;
        s_runtime_invoke(g_m_smr_set_mesh, smr, margs, &exc3);
        break;
    }
}

typedef struct { float x, y, z; } Vec3;
typedef struct { float x, y, z, w; } Quat;
typedef struct { float r, g, b, a; } UnityColor;

static void read_il2cpp_str_utf8(void* str_obj, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    if (!str_obj) return;
    const uint8_t* ptr = (const uint8_t*)str_obj;
    int32_t len = *(const int32_t*)(ptr + 0x10);
    if (len <= 0 || len > 512) return;
    const uint16_t* ch = (const uint16_t*)(ptr + 0x14);
    int j = 0;
    for (int32_t i = 0; i < len && j < cap - 1; i++) {
        uint16_t c = ch[i];
        out[j++] = (c >= 32 && c < 127) ? (char)c : '_';
    }
    out[j] = '\0';
}

static void norm_bone(const char* in, char* out, int cap) {
    char tmp[64];
    int j = 0;
    for (int i = 0; in && in[i] && j < 63; i++) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c)) tmp[j++] = (char)tolower(c);
    }
    tmp[j] = '\0';
    const char* ptr = tmp;
    static const char* pfx[] = {"mixamorig", "jbipc", "jbip", "armature", "bip001", "bip01", NULL};
    for (int k = 0; pfx[k]; k++) {
        size_t pl = strlen(pfx[k]);
        if (strncmp(ptr, pfx[k], pl) == 0 && ptr[pl]) { ptr += pl; break; }
    }
    int k = 0;
    while (ptr[k] && k + 1 < cap) { out[k] = ptr[k]; k++; }
    out[k] = '\0';
}

typedef struct { char norm[48]; void* tf; } BoneEntry;
#define MAX_BONE_MAP 512
typedef struct { BoneEntry items[MAX_BONE_MAP]; int count; void* human[56]; } BoneMap;
static BoneMap g_bone_map_buf;

static void collect_tf_bones(void* tf, BoneMap* bm, int depth) {
    if (!is_unity_obj_alive(tf) || !bm || depth > 40 || bm->count >= MAX_BONE_MAP) return;
    if (g_m_uobj_get_name) {
        void* exc = NULL;
        void* ns = s_runtime_invoke(g_m_uobj_get_name, tf, NULL, &exc);
        if (!exc && ns) {
            char raw[64], nb[48];
            read_il2cpp_str_utf8(ns, raw, sizeof(raw));
            norm_bone(raw, nb, sizeof(nb));
            if (nb[0] && bm->count < MAX_BONE_MAP) {
                int dup = 0;
                for (int i = 0; i < bm->count; i++) {
                    if (strcmp(bm->items[i].norm, nb) == 0) { dup = 1; break; }
                }
                if (!dup) {
                    snprintf(bm->items[bm->count].norm, sizeof(bm->items[0].norm), "%s", nb);
                    bm->items[bm->count].tf = tf;
                    bm->count++;
                }
            }
        }
    }
    if (!g_m_tf_child_cnt || !g_m_tf_get_child) return;
    void* exc = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, tf, NULL, &exc);
    if (exc || !cbox) return;
    int32_t n = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    for (int32_t i = 0; i < n && bm->count < MAX_BONE_MAP; i++) {
        void* a[1] = { &i };
        void* exc2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, tf, a, &exc2);
        if (!exc2 && ch) collect_tf_bones(ch, bm, depth + 1);
    }
}

static int human_bone_from_name(const char* n) {
    if (!n || !n[0]) return -1;
    static const struct { const char* k; int id; } tbl[] = {
        {"hips",0},{"pelvis",0},{"root",0},{"hip",0},
        {"leftupperleg",1},{"thighl",1},{"lthigh",1},{"upperlegl",1},{"leg1l",1},{"leftthigh",1},{"legleftthigh",1},{"upperleftleg",1},
        {"rightupperleg",2},{"thighr",2},{"rthigh",2},{"upperlegr",2},{"leg1r",2},{"rightthigh",2},{"legrightthigh",2},{"upperrightleg",2},
        {"leftlowerleg",3},{"calfl",3},{"shinl",3},{"leg2l",3},{"lcalf",3},{"lshin",3},{"lowerlegl",3},{"leftcalf",3},{"legleftknee",3},{"leftknee",3},
        {"rightlowerleg",4},{"calfr",4},{"shinr",4},{"leg2r",4},{"rcalf",4},{"rshin",4},{"lowerlegr",4},{"rightcalf",4},{"legrightknee",4},{"rightknee",4},
        {"leftfoot",5},{"footl",5},{"lfoot",5},{"legleftankle",5},
        {"rightfoot",6},{"footr",6},{"rfoot",6},{"legrightankle",6},
        {"spine",7},{"spine0",7},{"spinelower",7},{"abdomen",7},
        {"chest",8},{"spine1",8},{"spineupper",8},{"torso",8},
        {"upperchest",9},{"spine2",9},{"ribcage",9},
        {"neck",10},{"headnecklower",10},{"head",11},{"headneckupper",11},
        {"leftshoulder",12},{"claviclel",12},{"lclavicle",12},{"shoulderl",12},{"lshoulder",12},{"armleftshoulder1",12},{"armleftshoulder",12},
        {"rightshoulder",13},{"clavicler",13},{"rclavicle",13},{"shoulderr",13},{"rshoulder",13},{"armrightshoulder1",13},{"armrightshoulder",13},
        {"leftupperarm",14},{"upperarml",14},{"arm1l",14},{"lupperarm",14},{"leftarm",14},{"armleftshoulder2",14},
        {"rightupperarm",15},{"upperarmr",15},{"arm1r",15},{"rupperarm",15},{"rightarm",15},{"armrightshoulder2",15},
        {"leftlowerarm",16},{"forearml",16},{"arm2l",16},{"lforearm",16},{"lowerarml",16},{"leftforearm",16},{"armleftelbow",16},
        {"rightlowerarm",17},{"forearmr",17},{"arm2r",17},{"rforearm",17},{"lowerarmr",17},{"rightforearm",17},{"armrightelbow",17},
        {"lefthand",18},{"handl",18},{"lhand",18},{"armleftwrist",18},
        {"righthand",19},{"handr",19},{"rhand",19},{"armrightwrist",19},
        {"lefttoes",20},{"toel",20},{"toesl",20},{"ltoe",20},{"lefttoe",20},{"leglefttoes",20},
        {"righttoes",21},{"toer",21},{"toesr",21},{"rtoe",21},{"righttoe",21},{"legrighttoes",21},
        {NULL,-1}
    };
    for (int i = 0; tbl[i].k; i++) {
        if (strcmp(n, tbl[i].k) == 0) return tbl[i].id;
    }
    return -1;
}

static void build_bone_map(void* cv, BoneMap* bm) {
    memset(bm, 0, sizeof(*bm));
    void* cv_tf = NULL;
    void* cv_anim = NULL;
    if (g_f_cv_tf) s_field_get(cv, g_f_cv_tf, &cv_tf);
    if (!is_unity_obj_alive(cv_tf) && g_m_comp_get_tf) {
        void* exc = NULL;
        cv_tf = s_runtime_invoke(g_m_comp_get_tf, cv, NULL, &exc);
        if (exc) cv_tf = NULL;
    }
    if (is_unity_obj_alive(cv_tf)) collect_tf_bones(cv_tf, bm, 0);
    if (g_f_cv_anim) s_field_get(cv, g_f_cv_anim, &cv_anim);
    if (is_unity_obj_alive(cv_anim) && g_m_anim_get_bone) {
        for (int32_t hb = 0; hb <= 54; hb++) {
            void* a[1] = { &hb };
            void* exc = NULL;
            void* btf = s_runtime_invoke(g_m_anim_get_bone, cv_anim, a, &exc);
            if (!exc && is_unity_obj_alive(btf)) bm->human[hb] = btf;
        }
    }
}

static void* lookup_bone(const BoneMap* bm, const char* raw) {
    char nb[48];
    norm_bone(raw, nb, sizeof(nb));
    if (!nb[0]) return NULL;
    for (int i = 0; i < bm->count; i++) {
        if (strcmp(bm->items[i].norm, nb) == 0) return bm->items[i].tf;
    }
    int hb = human_bone_from_name(nb);
    if (hb >= 0 && hb < 55 && bm->human[hb]) return bm->human[hb];
    return NULL;
}

static void* find_shader_by_name(const char* name) {
    if (!name || !name[0] || !g_m_sh_find || !s_string_new) return NULL;
    void* ns = s_string_new(name);
    if (!ns) return NULL;
    void* a[1] = { ns };
    void* exc = NULL;
    void* sh = s_runtime_invoke(g_m_sh_find, NULL, a, &exc);
    return (!exc && is_unity_obj_alive(sh)) ? sh : NULL;
}

static void* find_fallback_shader(void* cv_go) {
    void* sh = find_shader_by_name("Reptile/Ambient Character");
    if (is_unity_obj_alive(sh)) return sh;
    if (is_unity_obj_alive(cv_go) && g_t_renderer && g_m_go_get_comps_children && g_m_mat_get_sh) {
        uint8_t inc = 1;
        void* a[2] = { g_t_renderer, &inc };
        void* exc = NULL;
        void* arr = s_runtime_invoke(g_m_go_get_comps_children, cv_go, a, &exc);
        if (!exc && arr) {
            int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
            void** items = (void**)((uint8_t*)arr + 0x20);
            for (int32_t i = 0; i < len; i++) {
                if (!is_unity_obj_alive(items[i])) continue;
                void* m = NULL;
                void* exc2 = NULL;
                if (g_m_rend_get_shmat) m = s_runtime_invoke(g_m_rend_get_shmat, items[i], NULL, &exc2);
                if ((exc2 || !is_unity_obj_alive(m)) && g_m_rend_get_mat) {
                    exc2 = NULL;
                    m = s_runtime_invoke(g_m_rend_get_mat, items[i], NULL, &exc2);
                }
                if (!exc2 && is_unity_obj_alive(m)) {
                    void* exc3 = NULL;
                    void* s = s_runtime_invoke(g_m_mat_get_sh, m, NULL, &exc3);
                    if (!exc3 && is_unity_obj_alive(s)) return s;
                }
            }
        }
    }
    sh = find_shader_by_name("Standard");
    if (is_unity_obj_alive(sh)) return sh;
    return find_shader_by_name("Mobile/Diffuse");
}

static void get_shader_name_safe(void* sh, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    if (!is_unity_obj_alive(sh)) return;
    void* fn = g_m_uobj_get_name ? g_m_uobj_get_name : g_m_sh_get_name;
    if (!fn) return;
    void* exc = NULL;
    void* ns = s_runtime_invoke(fn, sh, NULL, &exc);
    if (!exc && ns) read_il2cpp_str_utf8(ns, out, cap);
}

static int is_shader_supported_safe(void* sh) {
    if (!is_unity_obj_alive(sh)) return 0;
    if (!g_m_sh_get_supported) return -1;
    void* esp = NULL;
    void* sb = s_runtime_invoke(g_m_sh_get_supported, sh, NULL, &esp);
    if (esp || !sb) return -1;
    const uint8_t* sp = (const uint8_t*)(s_object_unbox ? s_object_unbox(sb) : (const void*)((const uint8_t*)sb + 0x10));
    return (*sp != 0) ? 1 : 0;
}

static int str_contains_ci(const char* hay, const char* needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nl = strlen(needle);
    for (const char* p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return 1;
    }
    return 0;
}

static int is_real_cutout_shader_name(const char* sn) {
    if (!sn || !sn[0]) return 0;
    if (str_contains_ci(sn, "hidden/") || str_contains_ci(sn, "error") ||
        str_contains_ci(sn, "particle") || str_contains_ci(sn, "ui/") ||
        str_contains_ci(sn, "textmesh") || str_contains_ci(sn, "skybox") ||
        str_contains_ci(sn, "sprite")) return 0;
    return str_contains_ci(sn, "cutoff") || str_contains_ci(sn, "cutout") || str_contains_ci(sn, "alphatest");
}

static void* find_cutout_shader(void* sh_ambient) {
    static const char* const cands[] = {
        "Reptile/celShaderAlphaCutoff",
        "Reptile/Ambient Environment Cutout",
        "Reptile/Ambient Environment Cutout No Lightmap",
        "Legacy Shaders/Transparent/Cutout/Diffuse",
        "Unlit/Transparent Cutout",
        NULL
    };
    for (int i = 0; cands[i]; i++) {
        void* sh = find_shader_by_name(cands[i]);
        if (is_unity_obj_alive(sh) && is_shader_supported_safe(sh) != 0) return sh;
    }
    if (g_m_res_find_all && g_t_shader) {
        void* a[1] = { g_t_shader };
        void* exc = NULL;
        void* arr = s_runtime_invoke(g_m_res_find_all, NULL, a, &exc);
        if (!exc && arr) {
            int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
            void** items = (void**)((uint8_t*)arr + 0x20);
            if (len > 0 && len <= 4096) {
                if (!g_shaders_dumped) {
                    g_shaders_dumped = 1;
                    int dumped = 0;
                    for (int32_t i = 0; i < len && dumped < 48; i++) {
                        if (!is_unity_obj_alive(items[i])) continue;
                        char sn[128];
                        get_shader_name_safe(items[i], sn, sizeof(sn));
                        if (!sn[0]) continue;
                        if (str_contains_ci(sn, "reptile/") || str_contains_ci(sn, "cutout") ||
                            str_contains_ci(sn, "cutoff") || str_contains_ci(sn, "alphatest") ||
                            str_contains_ci(sn, "cel")) {
                            diag_log("SHADERS", "loaded '%s' sup=%d", sn, is_shader_supported_safe(items[i]));
                            dumped++;
                        }
                    }
                    diag_log("SHADERS", "total=%d dumped=%d", (int)len, dumped);
                }
                for (int ci = 0; cands[ci]; ci++) {
                    for (int32_t i = 0; i < len; i++) {
                        if (!is_unity_obj_alive(items[i])) continue;
                        char sn[128];
                        get_shader_name_safe(items[i], sn, sizeof(sn));
                        if (sn[0] && strcasecmp(sn, cands[ci]) == 0 && is_shader_supported_safe(items[i]) != 0) {
                            diag_log("SKIN", "cutout_res_hit='%s'", sn);
                            return items[i];
                        }
                    }
                }
                void* best_other = NULL;
                char best_name[128];
                best_name[0] = '\0';
                for (int32_t i = 0; i < len; i++) {
                    if (!is_unity_obj_alive(items[i])) continue;
                    char sn[128];
                    get_shader_name_safe(items[i], sn, sizeof(sn));
                    if (!is_real_cutout_shader_name(sn)) continue;
                    if (is_shader_supported_safe(items[i]) == 0) continue;
                    if (strncasecmp(sn, "Reptile/", 8) == 0) {
                        diag_log("SKIN", "cutout_auto_hit='%s'", sn);
                        return items[i];
                    }
                    if (!best_other) {
                        best_other = items[i];
                        snprintf(best_name, sizeof(best_name), "%s", sn);
                    }
                }
                if (best_other) {
                    diag_log("SKIN", "cutout_auto_hit='%s'", best_name);
                    return best_other;
                }
            }
        }
    }
    return sh_ambient;
}

static void* get_mat_tex_by_name(void* mat, const char* name) {
    if (!is_unity_obj_alive(mat) || !g_m_mat_get_tex_n || !s_string_new) return NULL;
    void* ns = s_string_new(name);
    if (!ns) return NULL;
    void* a[1] = { ns };
    void* exc = NULL;
    void* t = s_runtime_invoke(g_m_mat_get_tex_n, mat, a, &exc);
    return (!exc && is_unity_obj_alive(t)) ? t : NULL;
}

static int mat_has_prop(void* mat, const char* name) {
    if (!is_unity_obj_alive(mat) || !g_m_mat_has_prop_n || !s_string_new) return 0;
    void* ns = s_string_new(name);
    if (!ns) return 0;
    void* a[1] = { ns };
    void* exc = NULL;
    void* res = s_runtime_invoke(g_m_mat_has_prop_n, mat, a, &exc);
    if (exc || !res) return 0;
    return (*(const uint8_t*)((const uint8_t*)res + 0x10)) != 0 ? 1 : 0;
}

static int mat_get_color_prop(void* mat, const char* name, UnityColor* out) {
    if (!is_unity_obj_alive(mat) || !g_m_mat_get_col_n || !s_string_new || !out) return 0;
    if (g_m_mat_has_prop_n && !mat_has_prop(mat, name)) return 0;
    void* ns = s_string_new(name);
    if (!ns) return 0;
    void* a[1] = { ns };
    void* exc = NULL;
    void* cbox = s_runtime_invoke(g_m_mat_get_col_n, mat, a, &exc);
    if (exc || !cbox) return 0;
    *out = *(const UnityColor*)((const uint8_t*)cbox + 0x10);
    return 1;
}

static int mat_get_float_prop(void* mat, const char* name, float* out) {
    if (!is_unity_obj_alive(mat) || !g_m_mat_get_flt_n || !s_string_new || !out) return 0;
    if (g_m_mat_has_prop_n && !mat_has_prop(mat, name)) return 0;
    void* ns = s_string_new(name);
    if (!ns) return 0;
    void* a[1] = { ns };
    void* exc = NULL;
    void* fbox = s_runtime_invoke(g_m_mat_get_flt_n, mat, a, &exc);
    if (exc || !fbox) return 0;
    *out = *(const float*)((const uint8_t*)fbox + 0x10);
    return 1;
}

static void mat_set_float_prop(void* mat, const char* name, float v) {
    if (!is_unity_obj_alive(mat) || !g_m_mat_set_flt_n || !s_string_new) return;
    if (g_m_mat_has_prop_n && !mat_has_prop(mat, name)) return;
    void* ns = s_string_new(name);
    if (!ns) return;
    void* a[2] = { ns, &v };
    void* exc = NULL;
    s_runtime_invoke(g_m_mat_set_flt_n, mat, a, &exc);
}

static void mat_set_color_prop(void* mat, const char* name, UnityColor col) {
    if (!is_unity_obj_alive(mat) || !g_m_mat_set_col_n || !s_string_new) return;
    if (g_m_mat_has_prop_n && !mat_has_prop(mat, name)) return;
    void* ns = s_string_new(name);
    if (!ns) return;
    void* a[2] = { ns, &col };
    void* exc = NULL;
    s_runtime_invoke(g_m_mat_set_col_n, mat, a, &exc);
}

static uint8_t clamp_u8(float f) {
    if (f <= 0.0f) return 0;
    if (f >= 1.0f) return 255;
    return (uint8_t)(f * 255.0f + 0.5f);
}

static void* get_or_create_solid_tex(UnityColor col) {
    uint32_t key = ((uint32_t)clamp_u8(col.r) << 24) |
                   ((uint32_t)clamp_u8(col.g) << 16) |
                   ((uint32_t)clamp_u8(col.b) << 8) |
                   (uint32_t)clamp_u8(col.a);
    for (int i = 0; i < g_solid_tex_count; i++) {
        if (g_solid_tex_cache[i].rgba == key && is_unity_obj_alive(g_solid_tex_cache[i].tex)) {
            return g_solid_tex_cache[i].tex;
        }
    }
    if (!g_k_tex2d || !g_m_tex2d_ctor2 || !g_m_tex2d_set_px || !g_m_tex2d_apply0 || !s_object_new) return NULL;
    void* tex = s_object_new(g_k_tex2d);
    if (!tex) return NULL;
    int32_t w = 2, h = 2;
    void* cargs[2] = { &w, &h };
    void* exc = NULL;
    s_runtime_invoke(g_m_tex2d_ctor2, tex, cargs, &exc);
    if (exc || !is_unity_obj_alive(tex)) return NULL;
    for (int32_t y = 0; y < 2; y++) {
        for (int32_t x = 0; x < 2; x++) {
            void* pargs[3] = { &x, &y, &col };
            void* e2 = NULL;
            s_runtime_invoke(g_m_tex2d_set_px, tex, pargs, &e2);
        }
    }
    exc = NULL;
    s_runtime_invoke(g_m_tex2d_apply0, tex, NULL, &exc);
    if (exc || !is_unity_obj_alive(tex)) return NULL;
    if (g_solid_tex_count < MAX_SOLID_TEX_CACHE) {
        g_solid_tex_cache[g_solid_tex_count].rgba = key;
        g_solid_tex_cache[g_solid_tex_count].tex = tex;
        g_solid_tex_cache[g_solid_tex_count].gc = s_gchandle_new ? s_gchandle_new(tex, 0) : 0;
        g_solid_tex_count++;
    }
    return tex;
}

typedef struct { float x, y; } Vec2;
static void* clone_mat_android_ex(void* old_mat, int cutout, int use_shader, void* sh_ambient, void* sh_cutoff) {
    set_crash_step("clone_mat_enter");
    if (!is_unity_obj_alive(old_mat)) return old_mat;
    int is_sup = -1;
    int is_game_sh = 0;
    char osh_name[128];
    osh_name[0] = '\0';
    if (g_m_mat_get_sh) {
        void* es = NULL;
        void* osh = s_runtime_invoke(g_m_mat_get_sh, old_mat, NULL, &es);
        if (!es && is_unity_obj_alive(osh)) {
            get_shader_name_safe(osh, osh_name, sizeof(osh_name));
            is_sup = is_shader_supported_safe(osh);
            is_game_sh = (is_unity_obj_alive(sh_ambient) && osh == sh_ambient) ||
                         (is_unity_obj_alive(sh_cutoff) && osh == sh_cutoff);
            /* Universal CrewBoom-on-Android rule: keep old_mat verbatim ONLY when it points to BRC's native
             * loaded Android shader object. Any PC .cbb shader with UseShaderForMaterial=false lacks
             * Android Vulkan/GLES3 blobs (platform 18) and renders magenta. */
            if (!use_shader && is_game_sh && is_sup != 0 &&
                osh_name[0] && strstr(osh_name, "InternalErrorShader") == NULL) {
                if (g_mat_clone_log_count < 16) {
                    g_mat_clone_log_count++;
                    diag_log("MAT_CLONE", "keep use=%d sup=%d game=1 osh='%s' cut=%d", use_shader, is_sup, osh_name, cutout);
                }
                return old_mat;
            }
        }
    }
    if (!cutout) {
        float mode_v = 0.0f, aclip_v = 0.0f;
        if (mat_get_float_prop(old_mat, "_AlphaClip", &aclip_v) && aclip_v >= 0.5f) cutout = 1;
        else if (mat_get_float_prop(old_mat, "_Mode", &mode_v) && mode_v >= 0.5f && mode_v <= 3.5f) cutout = 1;
        else if (g_m_mat_get_rq) {
            void* er = NULL;
            void* rqb = s_runtime_invoke(g_m_mat_get_rq, old_mat, NULL, &er);
            if (!er && rqb) {
                int32_t rq = *(const int32_t*)((const uint8_t*)rqb + 0x10);
                if (rq >= 2450 && rq <= 3500) cutout = 1;
            }
        }
    }
    int use_cutoff_branch = (cutout && is_unity_obj_alive(sh_cutoff) && sh_cutoff != sh_ambient);
    void* sh = use_cutoff_branch ? sh_cutoff : sh_ambient;
    if (!is_unity_obj_alive(sh) || !g_k_mat || !g_m_mat_ctor_sh || !s_object_new) return old_mat;
    void* nm = s_object_new(g_k_mat);
    if (!nm) return old_mat;
    void* ca[1] = { sh };
    void* exc = NULL;
    s_runtime_invoke(g_m_mat_ctor_sh, nm, ca, &exc);
    if (exc || !is_unity_obj_alive(nm)) return old_mat;

    void* tex = NULL;
    if (g_m_mat_get_tex) {
        void* exc2 = NULL;
        tex = s_runtime_invoke(g_m_mat_get_tex, old_mat, NULL, &exc2);
        if (exc2 || !is_unity_obj_alive(tex)) tex = NULL;
    }
    if (!tex) tex = get_mat_tex_by_name(old_mat, "_MainTex");
    if (!tex) tex = get_mat_tex_by_name(old_mat, "_BaseMap");
    if (!tex) tex = get_mat_tex_by_name(old_mat, "_BaseColorMap");
    if (!tex) tex = get_mat_tex_by_name(old_mat, "_Albedo");
    if (!tex) tex = get_mat_tex_by_name(old_mat, "_AlbedoMap");
    if (!tex) tex = get_mat_tex_by_name(old_mat, "_Diffuse");
    if (!tex) tex = get_mat_tex_by_name(old_mat, "_Tex");

    if (g_m_mat_get_tscale && g_m_mat_set_tscale) {
        set_crash_step("clone_mat_tscale");
        void* e2 = NULL;
        void* sb = s_runtime_invoke(g_m_mat_get_tscale, old_mat, NULL, &e2);
        if (!e2 && sb) {
            const void* su = s_object_unbox ? s_object_unbox(sb) : (const void*)((const uint8_t*)sb + 0x10);
            Vec2 sv = *(const Vec2*)su;
            void* sa[1] = { &sv }; void* e3 = NULL;
            s_runtime_invoke(g_m_mat_set_tscale, nm, sa, &e3);
        }
    }
    if (g_m_mat_get_toff && g_m_mat_set_toff) {
        set_crash_step("clone_mat_toff");
        void* e2 = NULL;
        void* ob = s_runtime_invoke(g_m_mat_get_toff, old_mat, NULL, &e2);
        if (!e2 && ob) {
            const void* ou = s_object_unbox ? s_object_unbox(ob) : (const void*)((const uint8_t*)ob + 0x10);
            Vec2 ov = *(const Vec2*)ou;
            void* oa[1] = { &ov }; void* e3 = NULL;
            s_runtime_invoke(g_m_mat_set_toff, nm, oa, &e3);
        }
    }

    UnityColor col = {1.0f, 1.0f, 1.0f, 1.0f};
    int has_col = mat_get_color_prop(old_mat, "_Color", &col);
    if (!has_col) has_col = mat_get_color_prop(old_mat, "_BaseColor", &col);
    if (!has_col && g_m_mat_get_col) {
        void* exc_c = NULL;
        void* cbox = s_runtime_invoke(g_m_mat_get_col, old_mat, NULL, &exc_c);
        if (!exc_c && cbox) {
            col = *(const UnityColor*)((const uint8_t*)cbox + 0x10);
            has_col = 1;
        }
    }
    if (!has_col || col.a <= 0.001f) {
        col.r = 1.0f; col.g = 1.0f; col.b = 1.0f; col.a = 1.0f;
    }

    if (use_cutoff_branch) {
        if (tex) {
            if (g_m_mat_set_tex) { void* ta[1] = { tex }; void* e2 = NULL; s_runtime_invoke(g_m_mat_set_tex, nm, ta, &e2); }
            if (g_m_mat_set_tex_n && s_string_new) {
                void* ms = s_string_new("_MainTex");
                if (ms) { void* ta2[2] = { ms, tex }; void* e3 = NULL; s_runtime_invoke(g_m_mat_set_tex_n, nm, ta2, &e3); }
            }
        }
        if (g_m_mat_set_col) { void* sa[1] = { &col }; void* e6 = NULL; s_runtime_invoke(g_m_mat_set_col, nm, sa, &e6); }
        mat_set_color_prop(nm, "_Color", col);
        float cutoff = 0.5f;
        float tmp_c = 0.0f;
        if (mat_get_float_prop(old_mat, "_AlphaCutoff", &tmp_c) && tmp_c > 0.001f) cutoff = tmp_c;
        else if (mat_get_float_prop(old_mat, "_Cutoff", &tmp_c) && tmp_c > 0.001f) cutoff = tmp_c;
        mat_set_float_prop(nm, "_AlphaCutoff", cutoff);
    } else {
        /* Reptile/Ambient Character has no _Color property; bake color to 2x2 Texture2D if _MainTex is absent */
        if (!tex) tex = get_or_create_solid_tex(col);
        if (tex) {
            if (g_m_mat_set_tex) { void* ta[1] = { tex }; void* e2 = NULL; s_runtime_invoke(g_m_mat_set_tex, nm, ta, &e2); }
            if (g_m_mat_set_tex_n && s_string_new) {
                void* ms = s_string_new("_MainTex");
                if (ms) { void* ta2[2] = { ms, tex }; void* e3 = NULL; s_runtime_invoke(g_m_mat_set_tex_n, nm, ta2, &e3); }
            }
        }
        void* em = get_mat_tex_by_name(old_mat, "_Emission");
        if (!em) em = get_mat_tex_by_name(old_mat, "_EmissionMap");
        if (em && g_m_mat_set_tex_n && s_string_new) {
            void* es = s_string_new("_Emission");
            if (es) { void* ea[2] = { es, em }; void* e4 = NULL; s_runtime_invoke(g_m_mat_set_tex_n, nm, ea, &e4); }
            if (g_m_mat_en_kw) {
                void* ks = s_string_new("_BRC_EMISSION");
                if (ks) { void* ka[1] = { ks }; void* e5 = NULL; s_runtime_invoke(g_m_mat_en_kw, nm, ka, &e5); }
            }
        }
        mat_set_float_prop(nm, "Light", 1.0f);
    }

    if (g_mat_clone_log_count < 16) {
        char dsh_name[128];
        get_shader_name_safe(sh, dsh_name, sizeof(dsh_name));
        g_mat_clone_log_count++;
        diag_log("MAT_CLONE", "clone use=%d sup=%d game=%d osh='%s' -> '%s' cut=%d tex=%p",
                 use_shader, is_sup, is_game_sh, osh_name, dsh_name, cutout, tex);
    }
    if (g_custom_mat_count < MAX_CUSTOM_MATS) {
        g_custom_mats[g_custom_mat_count] = nm;
        g_custom_mat_gcs[g_custom_mat_count] = s_gchandle_new ? s_gchandle_new(nm, 0) : 0;
        g_custom_mat_count++;
    }
    return nm;
}

/* Lightweight skin_manifest.json parser */
#define SM_MAX_OUTFITS 4
#define SM_MAX_RENDS 64
#define SM_MAX_MATS 16
#define SM_VOICE_SLOTS 7
#define SM_MAX_VOICE_CLIPS 16

typedef struct {
    char asset[256];
    int use_shader;
    int cutout;
} SmMatRef;

typedef struct {
    char renderer[128];
    int enabled;
    SmMatRef mats[SM_MAX_MATS];
    int mat_count;
} SmRendMats;

typedef struct {
    char name[64];
    char enabled_rends[SM_MAX_RENDS][128];
    int enabled_count;
    SmRendMats rends[SM_MAX_RENDS];
    int rend_count;
} SmOutfit;

typedef struct {
    int valid;
    char primary_prefab[256];
    int default_movestyle;
    int has_can_blink;
    int can_blink;
    int has_freestyle_anim;
    int freestyle_anim;
    int has_bounce_anim;
    int bounce_anim;
    SmOutfit outfits[SM_MAX_OUTFITS];
    int outfit_count;
    int has_graf;
    char graf_asset[256];
    char graf_tex_asset[256];
    char graf_title[128];
    char graf_artist[128];
    int has_voices;
    char voice_keys[SM_VOICE_SLOTS][SM_MAX_VOICE_CLIPS][128];
    int voice_counts[SM_VOICE_SLOTS];
} SkinManifest;
static SkinManifest g_active_manifest;
static int g_active_manifest_valid = 0;

static const char* j_ws(const char* p, const char* e) {
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',' || *p == ':')) p++;
    return p;
}
static const char* j_ws_only(const char* p, const char* e) {
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}
static const char* j_str(const char* p, const char* e, char* out, int cap) {
    p = j_ws_only(p, e);
    if (p >= e || *p != '"') return NULL;
    p++;
    int j = 0;
    while (p < e && *p != '"') {
        char c = *p++;
        if (c == '\\' && p < e) {
            char esc = *p++;
            if (esc == 'n') c = '\n';
            else if (esc == 'r') c = '\r';
            else if (esc == 't') c = '\t';
            else c = esc;
        }
        if (out && j < cap - 1) out[j++] = c;
    }
    if (out && cap > 0) out[j] = '\0';
    return (p < e && *p == '"') ? p + 1 : e;
}
static const char* j_int(const char* p, const char* e, int* out) {
    p = j_ws_only(p, e);
    if (p >= e) return p;
    char* ep = NULL;
    long v = strtol(p, &ep, 10);
    if (ep > p && out) *out = (int)v;
    return (ep > p) ? ep : p;
}
static const char* j_bool(const char* p, const char* e, int* out) {
    p = j_ws_only(p, e);
    if (e - p >= 4 && strncmp(p, "true", 4) == 0) { if (out) *out = 1; return p + 4; }
    if (e - p >= 5 && strncmp(p, "false", 5) == 0) { if (out) *out = 0; return p + 5; }
    return p;
}
static const char* j_skip(const char* p, const char* e) {
    p = j_ws_only(p, e);
    if (p >= e) return e;
    if (*p == '"') return j_str(p, e, NULL, 0);
    if (*p == '{' || *p == '[') {
        char op = *p++, cl = (op == '{') ? '}' : ']';
        int depth = 1;
        while (p < e && depth > 0) {
            if (*p == '"') { p = j_str(p, e, NULL, 0); continue; }
            if (*p == op) depth++;
            else if (*p == cl) depth--;
            p++;
        }
        return p;
    }
    while (p < e && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;
    return p;
}

static const char* j_parse_mat_obj(const char* p, const char* e, SmMatRef* mr) {
    memset(mr, 0, sizeof(*mr));
    mr->use_shader = 1;
    p = j_ws_only(p, e);
    if (p >= e || *p != '{') return j_skip(p, e);
    p++;
    while (p < e) {
        p = j_ws(p, e);
        if (p >= e || *p == '}') return (p < e) ? p + 1 : e;
        char k[64];
        const char* np = j_str(p, e, k, sizeof(k));
        if (!np) { p++; continue; }
        p = j_ws_only(np, e);
        if (p < e && *p == ':') p++;
        p = j_ws_only(p, e);
        if (strcmp(k, "asset") == 0) p = j_str(p, e, mr->asset, sizeof(mr->asset));
        else if (strcmp(k, "useShader") == 0) p = j_bool(p, e, &mr->use_shader);
        else if (strcmp(k, "cutout") == 0) p = j_bool(p, e, &mr->cutout);
        else p = j_skip(p, e);
    }
    return p;
}

static const char* j_parse_rm_obj(const char* p, const char* e, SmRendMats* rm) {
    memset(rm, 0, sizeof(*rm));
    rm->enabled = 1;
    p = j_ws_only(p, e);
    if (p >= e || *p != '{') return j_skip(p, e);
    p++;
    while (p < e) {
        p = j_ws(p, e);
        if (p >= e || *p == '}') return (p < e) ? p + 1 : e;
        char k[64];
        const char* np = j_str(p, e, k, sizeof(k));
        if (!np) { p++; continue; }
        p = j_ws_only(np, e);
        if (p < e && *p == ':') p++;
        p = j_ws_only(p, e);
        if (strcmp(k, "renderer") == 0) p = j_str(p, e, rm->renderer, sizeof(rm->renderer));
        else if (strcmp(k, "enabled") == 0) p = j_bool(p, e, &rm->enabled);
        else if (strcmp(k, "materials") == 0 && p < e && *p == '[') {
            p++;
            while (p < e) {
                p = j_ws(p, e);
                if (p >= e || *p == ']') { if (p < e) p++; break; }
                if (rm->mat_count < SM_MAX_MATS) {
                    p = j_parse_mat_obj(p, e, &rm->mats[rm->mat_count]);
                    rm->mat_count++;
                } else {
                    p = j_skip(p, e);
                }
            }
        } else p = j_skip(p, e);
    }
    return p;
}

static const char* j_parse_outfit_obj(const char* p, const char* e, SmOutfit* co) {
    memset(co, 0, sizeof(*co));
    p = j_ws_only(p, e);
    if (p >= e || *p != '{') return j_skip(p, e);
    p++;
    while (p < e) {
        p = j_ws(p, e);
        if (p >= e || *p == '}') return (p < e) ? p + 1 : e;
        char k[64];
        const char* np = j_str(p, e, k, sizeof(k));
        if (!np) { p++; continue; }
        p = j_ws_only(np, e);
        if (p < e && *p == ':') p++;
        p = j_ws_only(p, e);
        if (strcmp(k, "name") == 0) p = j_str(p, e, co->name, sizeof(co->name));
        else if (strcmp(k, "enabledRenderers") == 0 && p < e && *p == '[') {
            p++;
            while (p < e) {
                p = j_ws(p, e);
                if (p >= e || *p == ']') { if (p < e) p++; break; }
                if (*p == '"' && co->enabled_count < SM_MAX_RENDS) {
                    p = j_str(p, e, co->enabled_rends[co->enabled_count], 128);
                    if (co->enabled_rends[co->enabled_count][0]) co->enabled_count++;
                } else p = j_skip(p, e);
            }
        } else if (strcmp(k, "rendererMaterials") == 0 && p < e && *p == '[') {
            p++;
            while (p < e) {
                p = j_ws(p, e);
                if (p >= e || *p == ']') { if (p < e) p++; break; }
                if (co->rend_count < SM_MAX_RENDS) {
                    p = j_parse_rm_obj(p, e, &co->rends[co->rend_count]);
                    co->rend_count++;
                } else p = j_skip(p, e);
            }
        } else p = j_skip(p, e);
    }
    return p;
}

static const char* j_parse_graf_obj(const char* p, const char* e, SkinManifest* man) {
    if (p >= e || *p != '{') return j_skip(p, e);
    p++;
    while (p < e) {
        p = j_ws(p, e);
        if (p >= e || *p == '}') { if (p < e) p++; break; }
        char k[64];
        const char* np = j_str(p, e, k, sizeof(k));
        if (!np) { p++; continue; }
        p = j_ws_only(np, e);
        if (p < e && *p == ':') p++;
        p = j_ws_only(p, e);
        if (strcmp(k, "asset") == 0) p = j_str(p, e, man->graf_asset, sizeof(man->graf_asset));
        else if (strcmp(k, "texAsset") == 0) p = j_str(p, e, man->graf_tex_asset, sizeof(man->graf_tex_asset));
        else if (strcmp(k, "title") == 0) p = j_str(p, e, man->graf_title, sizeof(man->graf_title));
        else if (strcmp(k, "artist") == 0) p = j_str(p, e, man->graf_artist, sizeof(man->graf_artist));
        else p = j_skip(p, e);
    }
    if (man->graf_asset[0] || man->graf_tex_asset[0] || man->graf_title[0] || man->graf_artist[0])
        man->has_graf = 1;
    return p;
}
static const char* j_parse_voices_obj(const char* p, const char* e, SkinManifest* man) {
    if (p >= e || *p != '{') return j_skip(p, e);
    p++;
    static const char* const vjk[SM_VOICE_SLOTS] = {
        "die", "dieFall", "talk", "boostTrick", "combo", "getHit", "jump"
    };
    while (p < e) {
        p = j_ws(p, e);
        if (p >= e || *p == '}') { if (p < e) p++; break; }
        char k[64];
        const char* np = j_str(p, e, k, sizeof(k));
        if (!np) { p++; continue; }
        p = j_ws_only(np, e);
        if (p < e && *p == ':') p++;
        p = j_ws_only(p, e);
        int slot = -1;
        for (int i = 0; i < SM_VOICE_SLOTS; i++) {
            if (strcmp(k, vjk[i]) == 0) { slot = i; break; }
        }
        if (slot >= 0 && p < e && *p == '[') {
            p++;
            while (p < e) {
                p = j_ws(p, e);
                if (p >= e || *p == ']') { if (p < e) p++; break; }
                if (man->voice_counts[slot] < SM_MAX_VOICE_CLIPS && *p == '"') {
                    char tmp[128] = {0};
                    const char* ep = j_str(p, e, tmp, sizeof(tmp));
                    if (ep && tmp[0]) {
                        snprintf(man->voice_keys[slot][man->voice_counts[slot]], sizeof(man->voice_keys[slot][0]), "%s", tmp);
                        man->voice_counts[slot]++;
                        man->has_voices = 1;
                    }
                    p = ep ? ep : (p + 1);
                } else p = j_skip(p, e);
            }
        } else p = j_skip(p, e);
    }
    return p;
}
static void load_skin_manifest_for_bundle(const char* bundle_path, SkinManifest* man) {
    memset(man, 0, sizeof(*man));
    man->default_movestyle = -1;
    if (!bundle_path || !bundle_path[0]) return;
    const char* sl = strrchr(bundle_path, '/');
    if (!sl) return;
    size_t dlen = (size_t)(sl - bundle_path);
    if (dlen == 0 || dlen > 900) return;
    char mpath[1024];
    memcpy(mpath, bundle_path, dlen);
    snprintf(mpath + dlen, sizeof(mpath) - dlen, "/skin_manifest.json");
    FILE* fp = fopen(mpath, "rb");
    if (!fp) return;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 2 || sz > 512 * 1024) { fclose(fp); return; }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); return; }
    size_t nr = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[nr] = '\0';
    const char* p = j_ws_only(buf, buf + nr);
    const char* e = buf + nr;
    if (p < e && *p == '{') {
        p++;
        man->valid = 1;
        while (p < e) {
            p = j_ws(p, e);
            if (p >= e || *p == '}') break;
            char k[64];
            const char* np = j_str(p, e, k, sizeof(k));
            if (!np) { p++; continue; }
            p = j_ws_only(np, e);
            if (p < e && *p == ':') p++;
            p = j_ws_only(p, e);
            if (strcmp(k, "primaryPrefab") == 0) p = j_str(p, e, man->primary_prefab, sizeof(man->primary_prefab));
            else if (strcmp(k, "defaultMovestyle") == 0) p = j_int(p, e, &man->default_movestyle);
            else if (strcmp(k, "canBlink") == 0) { man->has_can_blink = 1; p = j_bool(p, e, &man->can_blink); }
            else if (strcmp(k, "freestyleAnim") == 0) { man->has_freestyle_anim = 1; p = j_int(p, e, &man->freestyle_anim); }
            else if (strcmp(k, "bounceAnim") == 0) { man->has_bounce_anim = 1; p = j_int(p, e, &man->bounce_anim); }
            else if (strcmp(k, "outfits") == 0 && p < e && *p == '[') {
                p++;
                while (p < e) {
                    p = j_ws(p, e);
                    if (p >= e || *p == ']') { if (p < e) p++; break; }
                    if (man->outfit_count < SM_MAX_OUTFITS) {
                        p = j_parse_outfit_obj(p, e, &man->outfits[man->outfit_count]);
                        man->outfit_count++;
                    } else p = j_skip(p, e);
                }
            } else if (strcmp(k, "graffiti") == 0) p = j_parse_graf_obj(p, e, man);
            else if (strcmp(k, "voices") == 0) p = j_parse_voices_obj(p, e, man);
            else p = j_skip(p, e);
        }
    }
    free(buf);
}

static void set_layer_recursive(void* tf, int32_t layer, int depth) {
    if (!is_unity_obj_alive(tf) || depth > 40) return;
    if (g_m_comp_get_go && g_m_go_set_layer) {
        void* exc = NULL;
        void* go = s_runtime_invoke(g_m_comp_get_go, tf, NULL, &exc);
        if (!exc && is_unity_obj_alive(go)) {
            void* la[1] = { &layer };
            void* exc2 = NULL;
            s_runtime_invoke(g_m_go_set_layer, go, la, &exc2);
        }
    }
    if (!g_m_tf_child_cnt || !g_m_tf_get_child) return;
    void* exc = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, tf, NULL, &exc);
    if (exc || !cbox) return;
    int32_t n = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    for (int32_t i = 0; i < n; i++) {
        void* a[1] = { &i };
        void* exc2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, tf, a, &exc2);
        if (!exc2 && ch) set_layer_recursive(ch, layer, depth + 1);
    }
}

#define MAX_EXTRA_REPARENT 128
typedef struct { void* child; void* new_parent; } ExtraReparent;
static ExtraReparent g_reparents[MAX_EXTRA_REPARENT];
static int g_reparent_count = 0;

static void queue_extra_bone_reparent(void* btf, const BoneMap* bm) {
    if (!is_unity_obj_alive(btf) || !bm || !g_m_tf_get_parent || !g_m_uobj_get_name || g_reparent_count >= MAX_EXTRA_REPARENT) return;
    void* exc = NULL;
    void* ptf = s_runtime_invoke(g_m_tf_get_parent, btf, NULL, &exc);
    if (exc || !is_unity_obj_alive(ptf)) return;
    void* exc2 = NULL;
    void* pns = s_runtime_invoke(g_m_uobj_get_name, ptf, NULL, &exc2);
    if (exc2 || !pns) return;
    char praw[64];
    read_il2cpp_str_utf8(pns, praw, sizeof(praw));
    void* target_p = lookup_bone(bm, praw);
    if (!is_unity_obj_alive(target_p)) return;
    for (int i = 0; i < g_reparent_count; i++) {
        if (g_reparents[i].child == btf) return;
    }
    g_reparents[g_reparent_count].child = btf;
    g_reparents[g_reparent_count].new_parent = target_p;
    g_reparent_count++;
}

static void remap_smr_bones(void* smr, const BoneMap* bm) {
    if (!is_unity_obj_alive(smr) || !bm) return;
    if (g_m_smr_set_offscr) {
        uint8_t on = 1;
        void* a[1] = { &on };
        void* exc = NULL;
        s_runtime_invoke(g_m_smr_set_offscr, smr, a, &exc);
    }
    if (g_m_smr_get_bones && g_m_smr_set_bones && g_k_transform && s_array_new && g_m_uobj_get_name) {
        void* exc = NULL;
        void* arr = s_runtime_invoke(g_m_smr_get_bones, smr, NULL, &exc);
        if (!exc && arr) {
            int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
            if (len > 0 && len < 2048) {
                void* new_arr = s_array_new(g_k_transform, (uintptr_t)len);
                if (new_arr) {
                    void** old_items = (void**)((uint8_t*)arr + 0x20);
                    void** new_items = (void**)((uint8_t*)new_arr + 0x20);
                    for (int32_t i = 0; i < len; i++) {
                        void* btf = old_items[i];
                        void* mapped = btf;
                        if (is_unity_obj_alive(btf)) {
                            void* exc2 = NULL;
                            void* ns = s_runtime_invoke(g_m_uobj_get_name, btf, NULL, &exc2);
                            if (!exc2 && ns) {
                                char raw[64];
                                read_il2cpp_str_utf8(ns, raw, sizeof(raw));
                                void* m = lookup_bone(bm, raw);
                                if (is_unity_obj_alive(m)) {
                                    mapped = m;
                                } else {
                                    queue_extra_bone_reparent(btf, bm);
                                }
                            }
                        }
                        new_items[i] = mapped;
                    }
                    void* sa[1] = { new_arr };
                    void* exc3 = NULL;
                    s_runtime_invoke(g_m_smr_set_bones, smr, sa, &exc3);
                }
            }
        }
    }
    if (g_m_smr_get_root && g_m_smr_set_root && g_m_uobj_get_name) {
        void* exc = NULL;
        void* rb = s_runtime_invoke(g_m_smr_get_root, smr, NULL, &exc);
        void* mapped_rb = NULL;
        if (!exc && is_unity_obj_alive(rb)) {
            void* exc2 = NULL;
            void* ns = s_runtime_invoke(g_m_uobj_get_name, rb, NULL, &exc2);
            if (!exc2 && ns) {
                char raw[64];
                read_il2cpp_str_utf8(ns, raw, sizeof(raw));
                mapped_rb = lookup_bone(bm, raw);
            }
        }
        if (!is_unity_obj_alive(mapped_rb) && is_unity_obj_alive(bm->human[0])) mapped_rb = bm->human[0];
        if (is_unity_obj_alive(mapped_rb)) {
            void* ra[1] = { mapped_rb };
            void* exc3 = NULL;
            s_runtime_invoke(g_m_smr_set_root, smr, ra, &exc3);
        }
    }
}

static int name_in_pipe_list(const char* name, const char* pipe_list) {
    if (!pipe_list || !pipe_list[0]) return 1;
    if (!name || !name[0]) return 0;
    size_t nlen = strlen(name);
    const char* p = pipe_list;
    while (*p) {
        const char* bar = strchr(p, '|');
        size_t tlen = bar ? (size_t)(bar - p) : strlen(p);
        if (tlen == nlen && strncmp(p, name, nlen) == 0) return 1;
        if (!bar) break;
        p = bar + 1;
    }
    return 0;
}

/* Keep all BRC props natively on the live hidden-mesh orig rig (exact BRC scale/axes/IK).
 * Reparenting onto arbitrary CrewBoom rigs double-rotates/scales props when local axes or
 * rig scales (e.g. 0.32x) differ from BRC's skate(Clone) rig. */
static int g_moved_prop_count = 0;
#define MAX_PROP_WATCH 8
typedef struct { void* tf; char name[32]; int32_t last_cnt; int logs_left; } PropWatch;
static PropWatch g_prop_watch[MAX_PROP_WATCH];
static int g_prop_watch_count = 0;

static void* find_tf_by_name_ci(void* root_tf, void* skip_tf, const char* target, int depth) {
    if (!is_unity_obj_alive(root_tf) || root_tf == skip_tf || depth > 40) return NULL;
    if (g_m_uobj_get_name) {
        void* exc = NULL;
        void* ns = s_runtime_invoke(g_m_uobj_get_name, root_tf, NULL, &exc);
        if (!exc && ns) {
            char nm[64];
            read_il2cpp_str_utf8(ns, nm, sizeof(nm));
            if (strcasecmp(nm, target) == 0) return root_tf;
        }
    }
    if (!g_m_tf_child_cnt || !g_m_tf_get_child) return NULL;
    void* exc = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, root_tf, NULL, &exc);
    if (exc || !cbox) return NULL;
    int32_t n = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    for (int32_t i = 0; i < n; i++) {
        void* a[1] = { &i };
        void* exc2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, root_tf, a, &exc2);
        if (!exc2 && is_unity_obj_alive(ch)) {
            void* found = find_tf_by_name_ci(ch, skip_tf, target, depth + 1);
            if (found) return found;
        }
    }
    return NULL;
}

static int is_field_unity_obj_ref(void* field) {
    if (!field || !g_k_unity_obj || !s_field_get_type || !s_class_from_type || !s_class_is_valuetype) return 0;
    void* ft = s_field_get_type(field);
    if (!ft) return 0;
    void* fc = s_class_from_type(ft);
    if (!fc) return 0;
    if (s_class_is_valuetype(fc)) return 0;
    if (fc == g_k_unity_obj) return 1;
    return (s_class_is_subclass_of && s_class_is_subclass_of(fc, g_k_unity_obj, 0)) ? 1 : 0;
}
static int is_obj_instance_of(void* obj, void* klass) {
    if (!obj || !klass || !s_object_get_class) return 0;
    void* ok = s_object_get_class(obj);
    if (!ok) return 0;
    if (ok == klass) return 1;
    return (s_class_is_subclass_of && s_class_is_subclass_of(ok, klass, 0)) ? 1 : 0;
}
static int is_vfx_renderer(void* r) {
    if (!is_unity_obj_alive(r)) return 0;
    return is_obj_instance_of(r, g_k_psr) || is_obj_instance_of(r, g_k_trail) ||
           is_obj_instance_of(r, g_k_line) || is_obj_instance_of(r, g_k_sprite);
}
static int is_prop_or_vfx_name(const char* nm) {
    if (!nm || !nm[0]) return 0;
    static const char* const exact[] = {
        "propl", "propr", "skateoffsetl", "skateoffsetr", "jetpackpos",
        "boostpack", "spraycan", "phone", "movestyleprops", NULL
    };
    for (int i = 0; exact[i]; i++) {
        if (strcasecmp(nm, exact[i]) == 0) return 1;
    }
    char low[96];
    int j = 0;
    for (int i = 0; nm[i] && j < 95; i++) low[j++] = (char)tolower((unsigned char)nm[i]);
    low[j] = '\0';
    static const char* const subs[] = {
        "skateboard", "specialskate", "hoverboard", "skate_board", "deck",
        "inlineskate", "skateleft", "skateright", "movestyle", "bmx", "bike", "wheel",
        "boostpack", "jetpack", "spraycan", "spray", "phone", "graffiti",
        "vfx", "particle", "spark", "flame", "fire", "trail", "dust", "smoke",
        "effect", "flare", "glow", "speedline", "fx_", "_fx", "boost_", NULL
    };
    for (int i = 0; subs[i]; i++) {
        if (strstr(low, subs[i])) return 1;
    }
    return 0;
}
static void get_obj_name_safe(void* obj, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    if (!is_unity_obj_alive(obj) || !g_m_uobj_get_name) return;
    void* exc = NULL;
    void* ns = s_runtime_invoke(g_m_uobj_get_name, obj, NULL, &exc);
    if (!exc && ns) read_il2cpp_str_utf8(ns, out, cap);
}
static void get_obj_class_name_safe(void* obj, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    if (!obj || !s_object_get_class || !s_class_get_type || !s_type_get_name) return;
    void* k = s_object_get_class(obj);
    void* t = k ? s_class_get_type(k) : NULL;
    char* tn = t ? s_type_get_name(t) : NULL;
    if (tn) {
        const char* dot = strrchr(tn, '.');
        snprintf(out, (size_t)cap, "%s", (dot && dot[1]) ? (dot + 1) : tn);
        if (s_il2cpp_free) s_il2cpp_free(tn);
    }
}
static int is_tf_under_prop_or_vfx(void* tf, void* stop_tf, void* msp_tf) {
    void* cur = tf;
    int depth = 0;
    char nm[96];
    while (is_unity_obj_alive(cur) && depth < 24) {
        if (msp_tf && cur == msp_tf) return 1;
        for (int mi = 0; mi < g_msp_tf_count; mi++) {
            if (g_msp_tfs[mi] && cur == g_msp_tfs[mi]) return 1;
        }
        get_obj_name_safe(cur, nm, sizeof(nm));
        if (is_prop_or_vfx_name(nm)) return 1;
        if (stop_tf && cur == stop_tf) break;
        if (!g_m_tf_get_parent) break;
        void* ep = NULL;
        void* par = s_runtime_invoke(g_m_tf_get_parent, cur, NULL, &ep);
        if (ep || !is_unity_obj_alive(par) || par == cur) break;
        cur = par;
        depth++;
    }
    return 0;
}
static Quat quat_normalize(Quat q) {
    float n = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n < 1e-6f || !isfinite(n)) return (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
    float inv = 1.0f / n;
    return (Quat){ q.x * inv, q.y * inv, q.z * inv, q.w * inv };
}
static int tf_get_vec3(void* method, void* tf, Vec3* out) {
    if (!method || !is_unity_obj_alive(tf) || !out) return 0;
    void* exc = NULL;
    void* b = s_runtime_invoke(method, tf, NULL, &exc);
    if (exc || !b) return 0;
    const void* p = s_object_unbox ? s_object_unbox(b) : (const void*)((const uint8_t*)b + 0x10);
    *out = *(const Vec3*)p;
    return 1;
}
static int tf_get_quat(void* method, void* tf, Quat* out) {
    if (!method || !is_unity_obj_alive(tf) || !out) return 0;
    void* exc = NULL;
    void* b = s_runtime_invoke(method, tf, NULL, &exc);
    if (exc || !b) return 0;
    const void* p = s_object_unbox ? s_object_unbox(b) : (const void*)((const uint8_t*)b + 0x10);
    *out = quat_normalize(*(const Quat*)p);
    return 1;
}
static void get_tf_parent_chain(void* tf, char* out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!is_unity_obj_alive(tf) || !g_m_tf_get_parent) return;
    size_t pos = 0;
    void* cur = tf;
    for (int depth = 0; depth < 3 && is_unity_obj_alive(cur); depth++) {
        void* ep = NULL;
        void* par = s_runtime_invoke(g_m_tf_get_parent, cur, NULL, &ep);
        if (ep || !is_unity_obj_alive(par) || par == cur) break;
        char pnm[48];
        get_obj_name_safe(par, pnm, sizeof(pnm));
        if (!pnm[0]) break;
        int n = snprintf(out + pos, cap - pos, "%s%s", pos ? "<-" : "", pnm);
        if (n <= 0 || (size_t)n >= cap - pos) break;
        pos += (size_t)n;
        cur = par;
    }
}
static void log_tf_state(const char* tag, void* tf) {
    if (!is_unity_obj_alive(tf)) return;
    char nm[64], chain[192];
    get_obj_name_safe(tf, nm, sizeof(nm));
    get_tf_parent_chain(tf, chain, sizeof(chain));
    Vec3 lp = {0.0f, 0.0f, 0.0f}, ls = {1.0f, 1.0f, 1.0f}, ws = {1.0f, 1.0f, 1.0f};
    Quat lr = {0.0f, 0.0f, 0.0f, 1.0f}, wr = {0.0f, 0.0f, 0.0f, 1.0f};
    tf_get_vec3(g_m_tf_get_lpos, tf, &lp);
    tf_get_quat(g_m_tf_get_lrot, tf, &lr);
    tf_get_vec3(g_m_tf_get_lscale, tf, &ls);
    tf_get_quat(g_m_tf_get_rot, tf, &wr);
    tf_get_vec3(g_m_tf_get_lossy_scale, tf, &ws);
    diag_log(tag, "'%s' par=[%s] lpos=(%.2f,%.2f,%.2f) lrot=(%.2f,%.2f,%.2f,%.2f) lscale=(%.2f,%.2f,%.2f) wrot=(%.2f,%.2f,%.2f,%.2f) ws=(%.2f,%.2f,%.2f)",
             nm, chain, lp.x, lp.y, lp.z, lr.x, lr.y, lr.z, lr.w, ls.x, ls.y, ls.z,
             wr.x, wr.y, wr.z, wr.w, ws.x, ws.y, ws.z);
}
static int g_key_props_dumped_flags = 0;
static void dump_key_prop_tf(void* root_tf, const char* target, int depth, int* logged, int max_log) {
    if (!is_unity_obj_alive(root_tf) || depth > 40 || *logged >= max_log) return;
    char nm[64];
    get_obj_name_safe(root_tf, nm, sizeof(nm));
    int matched = 0;
    if (nm[0] && target && target[0]) {
        char low[64], tlow[64];
        int i;
        for (i = 0; nm[i] && i < 63; i++) low[i] = (char)tolower((unsigned char)nm[i]);
        low[i] = '\0';
        for (i = 0; target[i] && i < 63; i++) tlow[i] = (char)tolower((unsigned char)target[i]);
        tlow[i] = '\0';
        if (strstr(low, tlow)) matched = 1;
    }
    if (matched) {
        log_tf_state("PROP_TF", root_tf);
        (*logged)++;
    }
    if (!g_m_tf_child_cnt || !g_m_tf_get_child) return;
    void* exc = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, root_tf, NULL, &exc);
    if (exc || !cbox) return;
    int32_t n = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    for (int32_t i = 0; i < n && *logged < max_log; i++) {
        void* a[1] = { &i };
        void* exc2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, root_tf, a, &exc2);
        if (!exc2 && is_unity_obj_alive(ch)) dump_key_prop_tf(ch, target, depth + 1, logged, max_log);
    }
}
static void dump_key_props_once(void* root_tf, int bit, const char* const* targets) {
    if (!is_unity_obj_alive(root_tf) || (g_key_props_dumped_flags & bit)) return;
    int total = 0;
    for (int i = 0; targets[i] && total < 12; i++) {
        dump_key_prop_tf(root_tf, targets[i], 0, &total, 12);
    }
    if (total > 0) g_key_props_dumped_flags |= bit;
}
static int32_t get_tf_child_count_safe(void* tf) {
    if (!is_unity_obj_alive(tf) || !g_m_tf_child_cnt) return 0;
    void* exc = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, tf, NULL, &exc);
    return (!exc && cbox) ? *(const int32_t*)((const uint8_t*)cbox + 0x10) : 0;
}
static void restore_one_saved_tf(void* tf, int* saved, const float lp[3], const float lr[4], const float ls[3]) {
    if (!*saved) return;
    if (is_unity_obj_alive(tf)) {
        Vec3 p = { lp[0], lp[1], lp[2] };
        Quat q = { lr[0], lr[1], lr[2], lr[3] };
        Vec3 sc = { ls[0], ls[1], ls[2] };
        if (g_m_tf_set_lpos) { void* a[1] = { &p }; void* e = NULL; s_runtime_invoke(g_m_tf_set_lpos, tf, a, &e); }
        if (g_m_tf_set_lrot) { void* a[1] = { &q }; void* e = NULL; s_runtime_invoke(g_m_tf_set_lrot, tf, a, &e); }
        if (g_m_tf_set_lscale) { void* a[1] = { &sc }; void* e = NULL; s_runtime_invoke(g_m_tf_set_lscale, tf, a, &e); }
    }
    *saved = 0;
}
static void restore_moved_props(void) {
    restore_one_saved_tf(g_orig_skate_l_tf, &g_orig_skate_l_saved, g_orig_skate_l_lpos, g_orig_skate_l_lrot, g_orig_skate_l_lscale);
    restore_one_saved_tf(g_orig_skate_r_tf, &g_orig_skate_r_saved, g_orig_skate_r_lpos, g_orig_skate_r_lrot, g_orig_skate_r_lscale);
    restore_one_saved_tf(g_orig_hand_l_tgt, &g_orig_hand_l_saved, g_orig_hand_l_lpos, g_orig_hand_l_lrot, g_orig_hand_l_lscale);
    restore_one_saved_tf(g_orig_hand_r_tgt, &g_orig_hand_r_saved, g_orig_hand_r_lpos, g_orig_hand_r_lrot, g_orig_hand_r_lscale);
    if (g_has_orig_head_tf && g_f_pl_head_tf && s_field_set &&
        is_unity_obj_alive(g_orig_head_tf_pl) && is_unity_obj_alive(g_orig_head_tf_val)) {
        void* ov = g_orig_head_tf_val;
        s_field_set(g_orig_head_tf_pl, g_f_pl_head_tf, &ov);
    }
    g_has_orig_head_tf = 0; g_orig_head_tf_pl = NULL; g_orig_head_tf_val = NULL;
    if (g_has_orig_phone_dir && g_f_pl_phone_dir && s_field_set &&
        is_unity_obj_alive(g_orig_phone_dir_pl) && is_unity_obj_alive(g_orig_phone_dir_val)) {
        void* ov = g_orig_phone_dir_val;
        s_field_set(g_orig_phone_dir_pl, g_f_pl_phone_dir, &ov);
    }
    g_has_orig_phone_dir = 0; g_orig_phone_dir_pl = NULL; g_orig_phone_dir_val = NULL;
    g_orig_prop_l_tf = NULL; g_orig_prop_r_tf = NULL;
    g_orig_hand_l_tf = NULL; g_orig_hand_r_tf = NULL;
    g_custom_prop_l_tf = NULL; g_custom_prop_r_tf = NULL;
    g_custom_hand_l_tf = NULL; g_custom_hand_r_tf = NULL;
    g_custom_l_upper_tf = NULL; g_custom_l_lower_tf = NULL;
    g_custom_r_upper_tf = NULL; g_custom_r_lower_tf = NULL;
    g_bmx_ik_logged_l = 0; g_bmx_ik_logged_r = 0;
    g_has_last_jp_target = 0;
    g_orig_hand_l_tgt = NULL; g_orig_hand_r_tgt = NULL;
    g_hand_sync_logged_l = 0; g_hand_sync_logged_r = 0;
    memset(g_anim_layer_sync_hits, 0, sizeof(g_anim_layer_sync_hits));
    memset(g_anim_layer_last_w, 0, sizeof(g_anim_layer_last_w));
    g_anim_layers_logged = 0;
    g_anim_sync_log_count = 0;
    g_anim_params_ctrl = NULL;
    g_anim_param_count = 0;
    g_cb_orig_fs_hash = 0; g_cb_cust_fs_hash = 0;
    g_cb_orig_bn_hash = 0; g_cb_cust_bn_hash = 0;
    g_cb_anim_logged = 0;
    if (g_orig_jetpack_saved) {
        if (is_unity_obj_alive(g_orig_jetpack_tf) && g_m_tf_set_lpos) {
            Vec3 p = { g_orig_jetpack_lpos[0], g_orig_jetpack_lpos[1], g_orig_jetpack_lpos[2] };
            void* a[1] = { &p }; void* e = NULL;
            s_runtime_invoke(g_m_tf_set_lpos, g_orig_jetpack_tf, a, &e);
        }
        g_orig_jetpack_saved = 0;
    }
    g_moved_prop_count = 0;
    g_prop_watch_count = 0;
    g_key_props_dumped_flags = 0;
    g_custom_skate_off_l_tf = NULL;
    g_custom_skate_off_r_tf = NULL;
    g_custom_foot_l_tf = NULL;
    g_custom_foot_r_tf = NULL;
    g_orig_skate_l_tf = NULL;
    g_orig_skate_r_tf = NULL;
    g_skate_sync_logged_l = 0;
    g_skate_sync_logged_r = 0;
    if (g_m_rend_set_en && g_boost_vfx_was_hidden) {
        for (int bi = 0; bi < g_boost_vfx_count; bi++) {
            if (g_boost_vfx_forced_off[bi] && is_unity_obj_alive(g_boost_vfx_rends[bi])) {
                uint8_t on = g_boost_vfx_orig_en[bi];
                void* a[1] = { &on }; void* e = NULL;
                s_runtime_invoke(g_m_rend_set_en, g_boost_vfx_rends[bi], a, &e);
            }
            g_boost_vfx_forced_off[bi] = 0;
        }
    }
    if (g_m_tf_set_lpos) {
        for (int bti = 0; bti < g_boost_sync_tf_count; bti++) {
            if (g_boost_sync_saved[bti] && is_unity_obj_alive(g_boost_sync_tfs[bti])) {
                Vec3 lp = { g_boost_sync_lpos[bti][0], g_boost_sync_lpos[bti][1], g_boost_sync_lpos[bti][2] };
                void* a[1] = { &lp }; void* e = NULL;
                s_runtime_invoke(g_m_tf_set_lpos, g_boost_sync_tfs[bti], a, &e);
            }
            g_boost_sync_saved[bti] = 0;
            g_boost_sync_tfs[bti] = NULL;
        }
    }
    g_boost_sync_tf_count = 0;
    g_boost_sync_tf_logged = 0;
    g_orig_skateboard_tf = NULL;
    g_custom_skateboard_tf = NULL;
    g_board_late_logged = 0;
    g_late_sync_logged = 0;
    g_boost_vfx_count = 0;
    g_boost_vfx_was_hidden = 0;
    g_boost_vfx_logged = 0;
    if (g_has_orig_hth && g_f_pl_height_to_head && s_field_set && is_unity_obj_alive(g_orig_hth_pl)) {
        float oh = g_orig_height_to_head;
        s_field_set(g_orig_hth_pl, g_f_pl_height_to_head, &oh);
    }
    g_has_orig_hth = 0;
    g_orig_hth_pl = NULL;
    g_custom_head_tf = NULL;
    g_orig_jetpack_tf = NULL;
    g_custom_jetpack_tf = NULL;
    g_custom_jetpack_is_fallback = 0;
    g_custom_jetpack_base_up = 0.0f;
    g_custom_jetpack_base_back = 0.0f;
    g_custom_rig_scale = 1.0f;
    g_custom_jetpack_mode = "none";
    g_jetpack_sync_logged = 0;
    g_skate_search_cv_tf = NULL;
    g_skate_skip_inst_tf = NULL;
    g_msp_tf_count = 0;
    g_hide_check_tick = 0;
    g_prop_watch_tick = 0;
    g_anim_phase_tick = 0;
}
static void add_prop_watch(void* tf, const char* label) {
    if (!is_unity_obj_alive(tf) || g_prop_watch_count >= MAX_PROP_WATCH) return;
    for (int i = 0; i < g_prop_watch_count; i++) {
        if (g_prop_watch[i].tf == tf) return;
    }
    PropWatch* w = &g_prop_watch[g_prop_watch_count++];
    w->tf = tf;
    snprintf(w->name, sizeof(w->name), "%s", (label && label[0]) ? label : "prop");
    w->last_cnt = get_tf_child_count_safe(tf);
    w->logs_left = 4;
}
static void register_orig_prop_watch(void* cv, void* cv_tf, void* inst_tf) {
    g_moved_prop_count = 0;
    g_prop_watch_count = 0;
    void* char_obj = NULL;
    void* search_root = cv_tf;
    if (g_f_cv_char_obj && (!s_field_get_type || is_field_unity_obj_ref(g_f_cv_char_obj))) {
        s_field_get(cv, g_f_cv_char_obj, &char_obj);
    }
    if (is_unity_obj_alive(char_obj) && g_m_go_get_tf) {
        void* exc = NULL;
        void* cotf = s_runtime_invoke(g_m_go_get_tf, char_obj, NULL, &exc);
        if (!exc && is_unity_obj_alive(cotf)) search_root = cotf;
    }
    static const char* const watch_names[] = {
        "skateboard", "jetpack", "jetpackPos", "footl", "footr", NULL
    };
    for (int i = 0; watch_names[i]; i++) {
        void* tf = find_tf_by_name_ci(search_root, inst_tf, watch_names[i], 0);
        if (!tf && search_root != cv_tf) tf = find_tf_by_name_ci(cv_tf, inst_tf, watch_names[i], 0);
        if (is_unity_obj_alive(tf)) add_prop_watch(tf, watch_names[i]);
    }
    diag_log("PROP", "native_mode=1 watching=%d (no reparenting onto custom rig)", g_prop_watch_count);
}

static void init_anim_param_hashes(void* pl) {
    if (!g_anim_hashes_init) {
        memset(g_anim_param_hashes, 0, sizeof(g_anim_param_hashes));
        g_anim_hashes_init = 1;
    }
    if (is_unity_obj_alive(pl)) {
        if (g_f_pl_h_pdx) s_field_get(pl, g_f_pl_h_pdx, &g_anim_param_hashes[0]);
        if (g_f_pl_h_pdy) s_field_get(pl, g_f_pl_h_pdy, &g_anim_param_hashes[1]);
        if (g_f_pl_h_tdx) s_field_get(pl, g_f_pl_h_tdx, &g_anim_param_hashes[2]);
        if (g_f_pl_h_tdx2) s_field_get(pl, g_f_pl_h_tdx2, &g_anim_param_hashes[3]);
        if (g_f_pl_h_tdx3) s_field_get(pl, g_f_pl_h_tdx3, &g_anim_param_hashes[4]);
        if (g_f_pl_h_tdsk) s_field_get(pl, g_f_pl_h_tdsk, &g_anim_param_hashes[5]);
    }
    if (g_m_anim_str_hash && s_string_new) {
        static const char* const pnames[6] = {
            "phoneDirectionX", "phoneDirectionY", "turnDirectionX",
            "turnDirectionX2", "turnDirectionX3", "turnDirectionSkateboard"
        };
        for (int i = 0; i < 6; i++) {
            if (g_anim_param_hashes[i] == 0) {
                void* ps = s_string_new(pnames[i]);
                if (ps) {
                    void* a[1] = { ps };
                    void* exc = NULL;
                    void* hbox = s_runtime_invoke(g_m_anim_str_hash, NULL, a, &exc);
                    if (!exc && hbox) g_anim_param_hashes[i] = *(const int32_t*)((const uint8_t*)hbox + 0x10);
                }
            }
        }
    }
}

static void sync_custom_animator(void* pl, void* cv) {
    if (g_in_late_hook) return;
    if (!g_anim_is_human || !is_unity_obj_alive(g_custom_anim) || !is_unity_obj_alive(cv) || !g_f_cv_anim) return;
    void* cv_anim = NULL;
    s_field_get(cv, g_f_cv_anim, &cv_anim);
    if (!is_unity_obj_alive(cv_anim)) return;

    /* 1. Sync runtimeAnimatorController */
    set_crash_step("sync_anim_enable");
    if (g_m_behav_set_en) {
        int need_en = 1;
        if (g_m_behav_get_en) {
            void* eg = NULL;
            void* eb = s_runtime_invoke(g_m_behav_get_en, g_custom_anim, NULL, &eg);
            if (!eg && eb && *(const uint8_t*)((const uint8_t*)eb + 0x10) != 0) need_en = 0;
        }
        if (need_en) {
            uint8_t on = 1; void* ea[1] = { &on }; void* e0 = NULL;
            s_runtime_invoke(g_m_behav_set_en, g_custom_anim, ea, &e0);
        }
    }
    set_crash_step("sync_anim_ctrl");
    if (g_m_anim_get_ctrl && g_m_anim_set_ctrl) {
        void* exc = NULL;
        void* src_ctrl = s_runtime_invoke(g_m_anim_get_ctrl, cv_anim, NULL, &exc);
        if (!exc && is_unity_obj_alive(src_ctrl)) {
            void* exc_c = NULL;
            void* dst_ctrl = s_runtime_invoke(g_m_anim_get_ctrl, g_custom_anim, NULL, &exc_c);
            if (src_ctrl != g_last_anim_ctrl || dst_ctrl != src_ctrl) {
                void* sa[1] = { src_ctrl };
                void* e2 = NULL;
                s_runtime_invoke(g_m_anim_set_ctrl, g_custom_anim, sa, &e2);
                if (g_m_anim_set_cull) {
                    int32_t cm = 0; void* ca1[1] = { &cm }; void* e3 = NULL;
                    s_runtime_invoke(g_m_anim_set_cull, g_custom_anim, ca1, &e3);
                }
                g_last_anim_ctrl = src_ctrl;
                for (int i = 0; i < 8; i++) {
                    g_last_anim_state[i] = 0;
                    g_anim_layer_sync_hits[i] = 0;
                    g_anim_layer_last_w[i] = -1.0f;
                }
                g_anim_layers_logged = 0;
                g_anim_sync_log_count = 0;
                g_anim_params_ctrl = NULL;
                g_anim_param_count = 0;
            }
        }
    }

    /* 2. Sync speed */
    set_crash_step("sync_anim_speed");
    if (g_m_anim_get_speed && g_m_anim_set_speed) {
        void* exc = NULL;
        void* sbox = s_runtime_invoke(g_m_anim_get_speed, cv_anim, NULL, &exc);
        if (!exc && sbox) {
            float spd = *(const float*)((const uint8_t*)sbox + 0x10);
            void* sa[1] = { &spd };
            void* e2 = NULL;
            s_runtime_invoke(g_m_anim_set_speed, g_custom_anim, sa, &e2);
        }
    }

    /* 3. Sync layers & current state info */
    set_crash_step("sync_anim_layers");
    int32_t layers = 1;
    if (g_m_anim_get_layers) {
        void* exc = NULL;
        void* lbox = s_runtime_invoke(g_m_anim_get_layers, cv_anim, NULL, &exc);
        if (!exc && lbox) layers = *(const int32_t*)((const uint8_t*)lbox + 0x10);
        if (layers > 8) layers = 8;
        if (layers < 1) layers = 1;
    }
    if (!g_anim_layers_logged) {
        g_anim_layers_logged = 1;
        char lbuf[256];
        int ln = snprintf(lbuf, sizeof(lbuf), "count=%d", (int)layers);
        for (int32_t L = 0; L < layers && ln + 4 < (int)sizeof(lbuf); L++) {
            char nm[48];
            nm[0] = '\0';
            if (g_m_anim_get_layer_name) {
                void* ga[1] = { &L };
                void* el = NULL;
                void* ns = s_runtime_invoke(g_m_anim_get_layer_name, cv_anim, ga, &el);
                if (!el && ns) read_il2cpp_str_utf8(ns, nm, sizeof(nm));
            }
            ln += snprintf(lbuf + ln, sizeof(lbuf) - (size_t)ln, " L%d='%s'", (int)L, nm);
        }
        diag_log("ANIM_LAYERS", "%s", lbuf);
    }

    int did_state_change = 0;
    int32_t l0_short = 0;
    float l0_nt = 0.0f;
    int l0_in_tr = 0;
    int check_phase_now = ((g_anim_phase_tick++ % 6) == 0);
    void* m_hash = g_m_asi_full_hash ? g_m_asi_full_hash : g_m_asi_short_hash;
    for (int32_t L = 0; L < layers; L++) {
        float layer_w = (L == 0) ? 1.0f : 0.0f;
        if (g_m_anim_get_lw && g_m_anim_set_lw) {
            void* ga[1] = { &L };
            void* exc = NULL;
            void* wbox = s_runtime_invoke(g_m_anim_get_lw, cv_anim, ga, &exc);
            if (!exc && wbox) {
                layer_w = *(const float*)((const uint8_t*)wbox + 0x10);
                void* sa[2] = { &L, &layer_w };
                void* e2 = NULL;
                s_runtime_invoke(g_m_anim_set_lw, g_custom_anim, sa, &e2);
            }
        }
        int w_woke = (L > 0 && g_anim_layer_last_w[L] >= 0.0f && g_anim_layer_last_w[L] <= 0.001f && layer_w > 0.001f);
        int w_cross = (g_anim_layer_last_w[L] < 0.0f) ||
                      ((g_anim_layer_last_w[L] <= 0.01f) != (layer_w <= 0.01f)) ||
                      ((g_anim_layer_last_w[L] >= 0.99f) != (layer_w >= 0.99f));
        g_anim_layer_last_w[L] = layer_w;
        if (w_woke) g_last_anim_state[L] = 0;

        int in_tr = 0;
        if (g_m_anim_is_in_trans) {
            void* ta[1] = { &L };
            void* et = NULL;
            void* tb = s_runtime_invoke(g_m_anim_is_in_trans, cv_anim, ta, &et);
            if (!et && tb && *(const uint8_t*)((const uint8_t*)tb + 0x10) != 0) in_tr = 1;
        }
        if (L == 0) l0_in_tr = in_tr;

        if (g_m_anim_get_state && m_hash && g_m_asi_norm_time && g_m_anim_play_hash) {
            void* ga[1] = { &L };
            void* exc = NULL;
            void* st_box = s_runtime_invoke(g_m_anim_get_state, cv_anim, ga, &exc);
            if (!exc && st_box) {
                void* unboxed = s_object_unbox ? s_object_unbox(st_box) : (void*)((uint8_t*)st_box + 0x10);
                void* e1 = NULL;
                void* hbox = s_runtime_invoke(m_hash, unboxed, NULL, &e1);
                int32_t cur_short = 0;
                if (g_m_asi_short_hash) {
                    void* es = NULL; void* sbox = s_runtime_invoke(g_m_asi_short_hash, unboxed, NULL, &es);
                    if (!es && sbox) cur_short = *(const int32_t*)((const uint8_t*)sbox + 0x10);
                }
                int is_loop = 1;
                if (g_m_asi_loop) {
                    void* el = NULL; void* lbox = s_runtime_invoke(g_m_asi_loop, unboxed, NULL, &el);
                    if (!el && lbox) is_loop = (*(const uint8_t*)((const uint8_t*)lbox + 0x10) != 0) ? 1 : 0;
                }
                void* e2 = NULL;
                void* tbox = s_runtime_invoke(g_m_asi_norm_time, unboxed, NULL, &e2);
                if (!e1 && hbox && !e2 && tbox) {
                    int32_t sh_hash = *(const int32_t*)((const uint8_t*)hbox + 0x10);
                    float norm_t = *(const float*)((const uint8_t*)tbox + 0x10);
                    if (!isfinite(norm_t)) norm_t = 0.0f;
                    if (L == 0) { l0_short = cur_short; l0_nt = norm_t; }

                    int same_as_l0 = 0;
                    if (L > 0 && l0_short != 0 && cur_short == l0_short) {
                        float f_cur = norm_t - floorf(norm_t);
                        float f_l0 = l0_nt - floorf(l0_nt);
                        float d0 = fabsf(f_cur - f_l0);
                        if (d0 > 0.5f) d0 = 1.0f - d0;
                        if (d0 < 0.08f) {
                            same_as_l0 = 1;
                            if (g_anim_layer_sync_hits[L] < 10) g_anim_layer_sync_hits[L]++;
                        }
                    }
                    /* Never call Animator.Play on inactive or Unity Synchronized layers */
                    int is_sync_or_off = (L > 0 && (layer_w <= 0.001f || same_as_l0 ||
                                                    g_anim_layer_sync_hits[L] >= 2 ||
                                                    (in_tr && l0_in_tr)));
                    if (sh_hash != 0 && !is_sync_or_off) {
                        int32_t play_hash = sh_hash;
                        int is_cb_override = 0;
                        if (g_cb_orig_fs_hash != 0 && g_cb_cust_fs_hash != 0 &&
                            g_cb_orig_fs_hash != g_cb_cust_fs_hash &&
                            (cur_short == g_cb_orig_fs_hash || sh_hash == g_cb_orig_fs_hash)) {
                            play_hash = g_cb_cust_fs_hash;
                            is_cb_override = 1;
                        } else if (g_cb_orig_bn_hash != 0 && g_cb_cust_bn_hash != 0 &&
                                   g_cb_orig_bn_hash != g_cb_cust_bn_hash &&
                                   (cur_short == g_cb_orig_bn_hash || sh_hash == g_cb_orig_bn_hash)) {
                            play_hash = g_cb_cust_bn_hash;
                            is_cb_override = 1;
                        }
                        float play_nt = is_loop ? (norm_t - floorf(norm_t)) : (norm_t < 0.0f ? 0.0f : (norm_t > 1.0f ? 1.0f : norm_t));
                        if (play_nt < 0.0f) play_nt = 0.0f;
                        int need_play = (play_hash != g_last_anim_state[L]);
                        if (!need_play && check_phase_now) {
                            void* ec = NULL;
                            void* c_box = s_runtime_invoke(g_m_anim_get_state, g_custom_anim, ga, &ec);
                            if (!ec && c_box) {
                                void* cu = s_object_unbox ? s_object_unbox(c_box) : (void*)((uint8_t*)c_box + 0x10);
                                void* cmp_m = (is_cb_override && g_m_asi_short_hash) ? g_m_asi_short_hash : m_hash;
                                void* ec1 = NULL; void* chb = s_runtime_invoke(cmp_m, cu, NULL, &ec1);
                                void* ec2 = NULL; void* ctb = s_runtime_invoke(g_m_asi_norm_time, cu, NULL, &ec2);
                                if (!ec1 && chb && !ec2 && ctb) {
                                    int32_t c_hash = *(const int32_t*)((const uint8_t*)chb + 0x10);
                                    float c_nt = *(const float*)((const uint8_t*)ctb + 0x10);
                                    if (!isfinite(c_nt)) c_nt = 0.0f;
                                    float c_eff = is_loop ? (c_nt - floorf(c_nt)) : (c_nt < 0.0f ? 0.0f : (c_nt > 1.0f ? 1.0f : c_nt));
                                    float diff = fabsf(play_nt - c_eff);
                                    if (is_loop && diff > 0.5f) diff = 1.0f - diff;
                                    if (c_hash != play_hash || (is_loop && diff > 0.15f) || (!is_loop && play_nt < 0.99f && diff > 0.25f)) {
                                        need_play = 1;
                                    }
                                }
                            }
                        }
                        if (need_play) {
                            set_crash_step("sync_anim_play");
                            void* pa[3] = { &play_hash, &L, &play_nt };
                            void* ep = NULL;
                            s_runtime_invoke(g_m_anim_play_hash, g_custom_anim, pa, &ep);
                            int state_changed = (play_hash != g_last_anim_state[L]);
                            if (state_changed || ep || (w_cross && L > 0)) {
                                if (g_anim_sync_log_count < 48) {
                                    g_anim_sync_log_count++;
                                    diag_log("ANIM_SYNC", "L=%d w=%.2f sh=0x%x full=0x%x nt=%.2f lp=%d tr=%d exc=%d",
                                             (int)L, layer_w, (unsigned)cur_short, (unsigned)play_hash,
                                             play_nt, is_loop, in_tr, ep ? 1 : 0);
                                }
                            }
                            if (state_changed) {
                                did_state_change = 1;
                                g_last_anim_state[L] = play_hash;
                            }
                        }
                    } else if (w_cross && L > 0 && g_anim_sync_log_count < 48) {
                        g_anim_sync_log_count++;
                        diag_log("ANIM_SYNC", "skip L=%d w=%.2f sh=0x%x l0=0x%x sync_hits=%d tr=%d",
                                 (int)L, layer_w, (unsigned)cur_short, (unsigned)l0_short,
                                 g_anim_layer_sync_hits[L], in_tr);
                    }
                }
            }
        }
    }
    if (did_state_change && g_m_anim_update && is_unity_obj_alive(g_custom_anim)) {
        set_crash_step("sync_anim_update");
        float dt0 = 0.0f;
        void* ua[1] = { &dt0 };
        void* eu = NULL;
        s_runtime_invoke(g_m_anim_update, g_custom_anim, ua, &eu);
    }

    /* 4. Sync ALL Animator Float/Int/Bool parameters (cached per controller) */
    set_crash_step("sync_anim_params");
    if (g_last_anim_ctrl && g_anim_params_ctrl != g_last_anim_ctrl) {
        g_anim_params_ctrl = g_last_anim_ctrl;
        g_anim_param_count = 0;
        if (g_m_anim_get_params && g_m_acp_get_hash && g_m_acp_get_type) {
            void* pe = NULL;
            void* parr = s_runtime_invoke(g_m_anim_get_params, cv_anim, NULL, &pe);
            if (!pe && parr) {
                int32_t plen = *(const int32_t*)((const uint8_t*)parr + 0x18);
                void** pitems = (void**)((uint8_t*)parr + 0x20);
                for (int32_t i = 0; i < plen && g_anim_param_count < 64; i++) {
                    void* prm = pitems[i];
                    if (!prm) continue;
                    void* eh = NULL; void* hbox = s_runtime_invoke(g_m_acp_get_hash, prm, NULL, &eh);
                    void* et = NULL; void* tbox = s_runtime_invoke(g_m_acp_get_type, prm, NULL, &et);
                    if (!eh && hbox && !et && tbox) {
                        int32_t ty = *(const int32_t*)((const uint8_t*)tbox + 0x10);
                        if (ty == 1 || ty == 3 || ty == 4) {
                            g_anim_param_hash[g_anim_param_count] = *(const int32_t*)((const uint8_t*)hbox + 0x10);
                            g_anim_param_type[g_anim_param_count] = ty;
                            g_anim_param_count++;
                        }
                    }
                }
            }
        }
        diag_log("ANIM_PARAMS", "cached=%d ctrl=%p", g_anim_param_count, g_last_anim_ctrl);
    }
    if (g_anim_param_count > 0) {
        for (int i = 0; i < g_anim_param_count; i++) {
            int32_t h = g_anim_param_hash[i];
            int32_t ty = g_anim_param_type[i];
            void* ga[1] = { &h };
            void* exc = NULL;
            if (ty == 1 && g_m_anim_get_float && g_m_anim_set_float) {
                void* box = s_runtime_invoke(g_m_anim_get_float, cv_anim, ga, &exc);
                if (!exc && box) {
                    float fv = *(const float*)((const uint8_t*)box + 0x10);
                    void* sa[2] = { &h, &fv }; void* e2 = NULL;
                    s_runtime_invoke(g_m_anim_set_float, g_custom_anim, sa, &e2);
                }
            } else if (ty == 3 && g_m_anim_get_int && g_m_anim_set_int) {
                void* box = s_runtime_invoke(g_m_anim_get_int, cv_anim, ga, &exc);
                if (!exc && box) {
                    int32_t iv = *(const int32_t*)((const uint8_t*)box + 0x10);
                    void* sa[2] = { &h, &iv }; void* e2 = NULL;
                    s_runtime_invoke(g_m_anim_set_int, g_custom_anim, sa, &e2);
                }
            } else if (ty == 4 && g_m_anim_get_bool && g_m_anim_set_bool) {
                void* box = s_runtime_invoke(g_m_anim_get_bool, cv_anim, ga, &exc);
                if (!exc && box) {
                    uint8_t bv = (*(const uint8_t*)((const uint8_t*)box + 0x10) != 0) ? 1 : 0;
                    void* sa[2] = { &h, &bv }; void* e2 = NULL;
                    s_runtime_invoke(g_m_anim_set_bool, g_custom_anim, sa, &e2);
                }
            }
        }
    } else {
        init_anim_param_hashes(pl);
        if (g_m_anim_get_float && g_m_anim_set_float) {
            for (int i = 0; i < 6; i++) {
                int32_t h = g_anim_param_hashes[i];
                if (h == 0) continue;
                void* ga[1] = { &h };
                void* exc = NULL;
                void* fbox = s_runtime_invoke(g_m_anim_get_float, cv_anim, ga, &exc);
                if (!exc && fbox) {
                    float fv = *(const float*)((const uint8_t*)fbox + 0x10);
                    void* sa[2] = { &h, &fv };
                    void* e2 = NULL;
                    s_runtime_invoke(g_m_anim_set_float, g_custom_anim, sa, &e2);
                }
            }
        }
    }
    set_crash_step("sync_anim_done");
}

static float clamp_scale_axis(float v) {
    if (!isfinite(v)) return 1.0f;
    if (v < 0.05f) return 0.05f;
    if (v > 10.0f) return 10.0f;
    return v;
}

static Vec3 quat_rotate_vec3(Quat q, Vec3 v) {
    float tx = 2.0f * (q.y * v.z - q.z * v.y);
    float ty = 2.0f * (q.z * v.x - q.x * v.z);
    float tz = 2.0f * (q.x * v.y - q.y * v.x);
    Vec3 out;
    out.x = v.x + q.w * tx + (q.y * tz - q.z * ty);
    out.y = v.y + q.w * ty + (q.z * tx - q.x * tz);
    out.z = v.z + q.w * tz + (q.x * ty - q.y * tx);
    return out;
}

static void* get_custom_human_bone(int32_t bone_id) {
    if (!is_unity_obj_alive(g_custom_anim) || !g_anim_is_human || !g_m_anim_get_bone) return NULL;
    void* ba[1] = { &bone_id };
    void* exc = NULL;
    void* btf = s_runtime_invoke(g_m_anim_get_bone, g_custom_anim, ba, &exc);
    if (exc || !is_unity_obj_alive(btf)) return NULL;
    return btf;
}

static int is_boost_vfx_name_safe(const char* nm) {
    if (!nm || !nm[0]) return 0;
    if (str_contains_ci(nm, "grind") || str_contains_ci(nm, "spark") ||
        str_contains_ci(nm, "rail") || str_contains_ci(nm, "skate") ||
        str_contains_ci(nm, "bmx") || str_contains_ci(nm, "board") ||
        str_contains_ci(nm, "spray") || str_contains_ci(nm, "phone") ||
        str_contains_ci(nm, "dust") || str_contains_ci(nm, "ring")) return 0;
    return str_contains_ci(nm, "boost") || str_contains_ci(nm, "jetpack") ||
           str_contains_ci(nm, "flame") || str_contains_ci(nm, "fire") ||
           str_contains_ci(nm, "trail");
}

static int is_boost_trail_rend(void* r) {
    if (!is_unity_obj_alive(r)) return 0;
    if (g_k_trail && is_obj_instance_of(r, g_k_trail)) return 1;
    char rnm[64];
    get_obj_name_safe(r, rnm, sizeof(rnm));
    return str_contains_ci(rnm, "trail");
}

static void add_boost_vfx_rend(void* r) {
    if (!is_unity_obj_alive(r) || g_boost_vfx_count >= MAX_BOOST_VFX) return;
    for (int i = 0; i < g_boost_vfx_count; i++) {
        if (g_boost_vfx_rends[i] == r) return;
    }
    uint8_t en = 1;
    if (g_m_rend_get_en) {
        void* exc = NULL;
        void* b = s_runtime_invoke(g_m_rend_get_en, r, NULL, &exc);
        if (!exc && b) en = *(const uint8_t*)((const uint8_t*)b + 0x10);
    }
    g_boost_vfx_rends[g_boost_vfx_count] = r;
    g_boost_vfx_orig_en[g_boost_vfx_count] = en;
    g_boost_vfx_is_trail[g_boost_vfx_count] = is_boost_trail_rend(r) ? 1 : 0;
    g_boost_vfx_forced_off[g_boost_vfx_count] = 0;
    g_boost_vfx_count++;
}

static void collect_boost_vfx_from_obj(void* obj, int require_name_match) {
    if (!is_unity_obj_alive(obj) || !g_t_renderer || !g_m_go_get_comps_children) return;
    void* go = obj;
    if (g_k_component && is_obj_instance_of(obj, g_k_component) && g_m_comp_get_go) {
        void* eg = NULL;
        go = s_runtime_invoke(g_m_comp_get_go, obj, NULL, &eg);
        if (eg || !is_unity_obj_alive(go)) return;
    }
    if (!g_k_gameobject || !is_obj_instance_of(go, g_k_gameobject)) return;
    uint8_t inc = 1;
    void* ra[2] = { g_t_renderer, &inc };
    void* exc = NULL;
    void* rarr = s_runtime_invoke(g_m_go_get_comps_children, go, ra, &exc);
    if (exc || !rarr) return;
    int32_t rlen = *(const int32_t*)((const uint8_t*)rarr + 0x18);
    void** ritems = (void**)((uint8_t*)rarr + 0x20);
    for (int32_t i = 0; i < rlen && g_boost_vfx_count < MAX_BOOST_VFX; i++) {
        void* r = ritems[i];
        if (!is_unity_obj_alive(r)) continue;
        if (require_name_match) {
            char rnm[64];
            get_obj_name_safe(r, rnm, sizeof(rnm));
            int ok = is_boost_vfx_name_safe(rnm);
            if (!ok && is_vfx_renderer(r)) ok = 1;
            if (!ok) continue;
        }
        add_boost_vfx_rend(r);
    }
}

static int is_tf_descendant_of(void* tf, void* anc) {
    if (!is_unity_obj_alive(tf) || !is_unity_obj_alive(anc) || !g_m_tf_get_parent) return 0;
    void* cur = tf;
    for (int d = 0; d < 24 && is_unity_obj_alive(cur); d++) {
        if (cur == anc) return 1;
        void* ep = NULL;
        cur = s_runtime_invoke(g_m_tf_get_parent, cur, NULL, &ep);
        if (ep) break;
    }
    return 0;
}

static void register_boost_sync_tf(void* obj, const char* tag) {
    if (!is_unity_obj_alive(obj) || g_boost_sync_tf_count >= MAX_BOOST_SYNC_TFS) return;
    void* tf = NULL;
    if (g_k_transform && is_obj_instance_of(obj, g_k_transform)) {
        tf = obj;
    } else if (g_k_gameobject && is_obj_instance_of(obj, g_k_gameobject) && g_m_go_get_tf) {
        void* et = NULL; tf = s_runtime_invoke(g_m_go_get_tf, obj, NULL, &et);
        if (et) tf = NULL;
    } else if (g_k_component && is_obj_instance_of(obj, g_k_component) && g_m_comp_get_tf) {
        void* et = NULL; tf = s_runtime_invoke(g_m_comp_get_tf, obj, NULL, &et);
        if (et) tf = NULL;
    }
    if (!is_unity_obj_alive(tf)) return;
    int is_child_jp = is_tf_descendant_of(tf, g_orig_jetpack_tf);
    if (!g_boost_sync_tf_logged) {
        char par[128]; par[0] = 0;
        get_tf_parent_chain(tf, par, sizeof(par));
        diag_log("BOOST_VFX_TF", "field='%s' tf=%p under_jp=%d par=[%s]", tag ? tag : "?", tf, is_child_jp, par);
    }
    if (is_child_jp) return;
    for (int i = 0; i < g_boost_sync_tf_count; i++) {
        if (g_boost_sync_tfs[i] == tf) return;
    }
    g_boost_sync_tfs[g_boost_sync_tf_count] = tf;
    g_boost_sync_saved[g_boost_sync_tf_count] = 0;
    g_boost_sync_tf_count++;
}

static void collect_boost_vfx_renderers(void* pl, void* cv) {
    g_boost_vfx_count = 0;
    g_boost_vfx_was_hidden = 0;
    g_boost_sync_tf_count = 0;
    g_boost_sync_tf_logged = 0;
    if (g_f_pl_boost_trail && is_unity_obj_alive(pl) && is_field_unity_obj_ref(g_f_pl_boost_trail)) {
        void* bt = NULL;
        s_field_get(pl, g_f_pl_boost_trail, &bt);
        if (is_unity_obj_alive(bt)) {
            add_boost_vfx_rend(bt);
            register_boost_sync_tf(bt, "Player.boostpackTrail");
        }
    }
    if (g_f_cv_vfx && is_unity_obj_alive(cv) && s_field_get_type && s_class_from_type &&
        s_class_is_valuetype && s_class_get_fields && s_field_get_name && s_field_get_offset && s_field_get) {
        void* vft = s_field_get_type(g_f_cv_vfx);
        void* vfc = vft ? s_class_from_type(vft) : NULL;
        if (vfc) {
            int is_vt = s_class_is_valuetype(vfc) ? 1 : 0;
            uint8_t vbuf[512];
            memset(vbuf, 0, sizeof(vbuf));
            void* vfx_ref = NULL;
            int can_read = 0;
            if (!is_vt) {
                s_field_get(cv, g_f_cv_vfx, &vfx_ref);
                if (vfx_ref) can_read = 1;
            } else {
                int32_t sz = s_class_instance_size ? s_class_instance_size(vfc) : 0;
                int32_t hdr = (int32_t)(2 * sizeof(void*));
                if (sz >= hdr && (sz - hdr) <= (int32_t)sizeof(vbuf)) {
                    s_field_get(cv, g_f_cv_vfx, vbuf);
                    can_read = 1;
                }
            }
            if (can_read) {
                void* iter = NULL;
                void* sf = NULL;
                while ((sf = s_class_get_fields(vfc, &iter)) != NULL) {
                    if (!is_field_unity_obj_ref(sf)) continue;
                    const char* fname = s_field_get_name(sf);
                    if (!fname) continue;
                    if (!str_contains_ci(fname, "boost") && !str_contains_ci(fname, "jetpack")) continue;
                    void* fobj = NULL;
                    if (!is_vt) {
                        s_field_get(vfx_ref, sf, &fobj);
                    } else {
                        size_t raw_off = s_field_get_offset(sf);
                        size_t hdr = 2 * sizeof(void*);
                        if (raw_off >= hdr && (raw_off - hdr) + sizeof(void*) <= sizeof(vbuf)) {
                            memcpy(&fobj, vbuf + (raw_off - hdr), sizeof(void*));
                        }
                    }
                    if (is_unity_obj_alive(fobj)) {
                        collect_boost_vfx_from_obj(fobj, 0);
                        register_boost_sync_tf(fobj, fname);
                    }
                }
            }
        }
    }
    if (is_unity_obj_alive(g_orig_jetpack_tf)) {
        collect_boost_vfx_from_obj(g_orig_jetpack_tf, 1);
    }
    g_boost_sync_tf_logged = 1;
    if (!g_boost_vfx_logged) {
        g_boost_vfx_logged = 1;
        int n_trails = 0;
        for (int ti = 0; ti < g_boost_vfx_count; ti++) {
            if (g_boost_vfx_is_trail[ti]) n_trails++;
        }
        int hide_all = __atomic_load_n(&g_hide_boost_vfx, __ATOMIC_RELAXED);
        int hide_burst = __atomic_load_n(&g_hide_boost_burst, __ATOMIC_RELAXED);
        diag_log("BOOST_VFX", "collected=%d trails=%d bursts=%d sync_tfs=%d hide_all=%d hide_burst=%d",
                 g_boost_vfx_count, n_trails, g_boost_vfx_count - n_trails,
                 g_boost_sync_tf_count, hide_all, hide_burst);
    }
}

static void enforce_boost_vfx_visibility(void) {
    if (!g_m_rend_set_en || g_boost_vfx_count <= 0) return;
    int hide_all = __atomic_load_n(&g_hide_boost_vfx, __ATOMIC_RELAXED);
    int hide_burst = __atomic_load_n(&g_hide_boost_burst, __ATOMIC_RELAXED);
    int mode = (hide_all ? 1 : 0) | (hide_burst ? 2 : 0);
    if (!mode && !g_boost_vfx_was_hidden) return;
    int hidden_cnt = 0;
    int restored_cnt = 0;
    for (int i = 0; i < g_boost_vfx_count; i++) {
        void* r = g_boost_vfx_rends[i];
        if (!is_unity_obj_alive(r)) {
            g_boost_vfx_forced_off[i] = 0;
            continue;
        }
        int should_hide = hide_all || (hide_burst && !g_boost_vfx_is_trail[i]);
        if (should_hide) {
            hidden_cnt++;
            if (g_m_rend_get_en) {
                void* exc = NULL;
                void* enb = s_runtime_invoke(g_m_rend_get_en, r, NULL, &exc);
                if (!exc && enb && *(const uint8_t*)((const uint8_t*)enb + 0x10) == 0) continue;
            }
            uint8_t off = 0;
            void* a[1] = { &off }; void* exc = NULL;
            s_runtime_invoke(g_m_rend_set_en, r, a, &exc);
            g_boost_vfx_forced_off[i] = 1;
        } else if (g_boost_vfx_forced_off[i]) {
            uint8_t on = g_boost_vfx_orig_en[i];
            void* a[1] = { &on }; void* exc = NULL;
            s_runtime_invoke(g_m_rend_set_en, r, a, &exc);
            g_boost_vfx_forced_off[i] = 0;
            restored_cnt++;
        }
    }
    if (mode != g_boost_vfx_was_hidden) {
        g_boost_vfx_was_hidden = mode;
        diag_log("BOOST_VFX", "mode=%d hidden=%d restored=%d total=%d",
                 mode, hidden_cnt, restored_cnt, g_boost_vfx_count);
    }
}

static void cache_custom_skate_offsets(void* pl, void* cv, void* inst_tf, void* cv_tf) {
    g_custom_skate_off_l_tf = NULL;
    g_custom_skate_off_r_tf = NULL;
    g_custom_foot_l_tf = NULL;
    g_custom_foot_r_tf = NULL;
    g_orig_skate_l_tf = NULL;
    g_orig_skate_r_tf = NULL;
    g_orig_skate_l_saved = 0;
    g_orig_skate_r_saved = 0;
    g_skate_sync_logged_l = 0;
    g_skate_sync_logged_r = 0;
    g_orig_jetpack_tf = NULL;
    g_custom_jetpack_tf = NULL;
    g_orig_jetpack_saved = 0;
    g_jetpack_sync_logged = 0;
    g_custom_jetpack_is_fallback = 0;
    g_custom_jetpack_base_up = 0.0f;
    g_custom_jetpack_base_back = 0.0f;
    g_custom_rig_scale = 1.0f;
    g_custom_jetpack_mode = "none";
    g_custom_head_tf = NULL;
    g_boost_vfx_logged = 0;
    g_skate_search_cv_tf = cv_tf;
    g_skate_skip_inst_tf = inst_tf;
    if (!is_unity_obj_alive(inst_tf)) return;

    g_custom_skate_off_l_tf = find_tf_by_name_ci(inst_tf, NULL, "skateOffsetL", 0);
    g_custom_skate_off_r_tf = find_tf_by_name_ci(inst_tf, NULL, "skateOffsetR", 0);
    g_custom_foot_l_tf = find_tf_by_name_ci(inst_tf, NULL, "footl", 0);
    g_custom_foot_r_tf = find_tf_by_name_ci(inst_tf, NULL, "footr", 0);

    /* Measure custom rig height scale + update Player.heightToHead (CrewBoom parity) */
    g_custom_head_tf = get_custom_human_bone(10 /* Head */);
    if (!is_unity_obj_alive(g_custom_head_tf)) {
        g_custom_head_tf = find_tf_by_name_ci(inst_tf, NULL, "head", 0);
    }
    Vec3 root_p = {0.0f, 0.0f, 0.0f}, head_p = {0.0f, 0.0f, 0.0f};
    if (is_unity_obj_alive(g_custom_head_tf) &&
        tf_get_vec3(g_m_tf_get_pos, inst_tf, &root_p) &&
        tf_get_vec3(g_m_tf_get_pos, g_custom_head_tf, &head_p)) {
        float h = head_p.y - root_p.y;
        if (isfinite(h) && h > 0.35f && h < 3.5f) {
            float rs = h / 1.55f;
            if (rs < 0.45f) rs = 0.45f;
            if (rs > 1.85f) rs = 1.85f;
            g_custom_rig_scale = rs;
            if (g_f_pl_height_to_head && s_field_set && is_unity_obj_alive(pl)) {
                if (!g_has_orig_hth || g_orig_hth_pl != pl) {
                    float cur_h = h;
                    if (s_field_get) s_field_get(pl, g_f_pl_height_to_head, &cur_h);
                    g_orig_height_to_head = cur_h;
                    g_orig_hth_pl = pl;
                    g_has_orig_hth = 1;
                }
                s_field_set(pl, g_f_pl_height_to_head, &h);
            }
        }
    }

    /* Resolve custom back anchor: explicit jetpack/jetpackPos -> humanoid UpperChest/Chest/Spine -> name search */
    g_custom_jetpack_tf = find_tf_by_name_ci(inst_tf, NULL, "jetpack", 0);
    if (is_unity_obj_alive(g_custom_jetpack_tf)) {
        g_custom_jetpack_mode = "jetpack";
    } else {
        g_custom_jetpack_tf = find_tf_by_name_ci(inst_tf, NULL, "jetpackPos", 0);
        if (is_unity_obj_alive(g_custom_jetpack_tf)) {
            g_custom_jetpack_mode = "jetpackPos";
        }
    }
    if (is_unity_obj_alive(g_custom_jetpack_tf) && !g_custom_jetpack_is_fallback) {
        Vec3 jlp = {0.0f, 0.0f, 0.0f};
        float jlen = 1.0f, plen = 1.0f;
        if (tf_get_vec3(g_m_tf_get_lpos, g_custom_jetpack_tf, &jlp)) {
            jlen = sqrtf(jlp.x * jlp.x + jlp.y * jlp.y + jlp.z * jlp.z);
        }
        if (g_m_tf_get_parent) {
            void* pe = NULL;
            void* jpar = s_runtime_invoke(g_m_tf_get_parent, g_custom_jetpack_tf, NULL, &pe);
            if (!pe && is_unity_obj_alive(jpar)) {
                Vec3 plp = {0.0f, 0.0f, 0.0f};
                if (tf_get_vec3(g_m_tf_get_lpos, jpar, &plp)) {
                    plen = sqrtf(plp.x * plp.x + plp.y * plp.y + plp.z * plp.z);
                }
            }
        }
        if (jlen < 0.04f && plen < 0.04f) {
            g_custom_jetpack_is_fallback = 1;
            g_custom_jetpack_base_up = 0.00f;
            g_custom_jetpack_base_back = 0.17f;
            g_custom_jetpack_mode = "jetpack(origin_back)";
        }
    }
    if (!is_unity_obj_alive(g_custom_jetpack_tf)) {
        void* bt = get_custom_human_bone(54 /* UpperChest */);
        if (is_unity_obj_alive(bt)) {
            g_custom_jetpack_tf = bt;
            g_custom_jetpack_is_fallback = 1;
            g_custom_jetpack_base_up = 0.00f;
            g_custom_jetpack_base_back = 0.16f;
            g_custom_jetpack_mode = "UpperChest";
        }
    }
    if (!is_unity_obj_alive(g_custom_jetpack_tf)) {
        void* bt = get_custom_human_bone(8 /* Chest */);
        if (is_unity_obj_alive(bt)) {
            g_custom_jetpack_tf = bt;
            g_custom_jetpack_is_fallback = 1;
            g_custom_jetpack_base_up = 0.06f;
            g_custom_jetpack_base_back = 0.16f;
            g_custom_jetpack_mode = "Chest";
        }
    }
    if (!is_unity_obj_alive(g_custom_jetpack_tf)) {
        void* bt = get_custom_human_bone(7 /* Spine */);
        if (is_unity_obj_alive(bt)) {
            g_custom_jetpack_tf = bt;
            g_custom_jetpack_is_fallback = 1;
            g_custom_jetpack_base_up = 0.16f;
            g_custom_jetpack_base_back = 0.16f;
            g_custom_jetpack_mode = "Spine";
        }
    }
    if (!is_unity_obj_alive(g_custom_jetpack_tf)) {
        static const char* const back_names[] = { "upperchest", "chest", "spine2", "spine1", "spine", NULL };
        for (int bi = 0; back_names[bi]; bi++) {
            void* bt = find_tf_by_name_ci(inst_tf, NULL, back_names[bi], 0);
            if (is_unity_obj_alive(bt)) {
                g_custom_jetpack_tf = bt;
                g_custom_jetpack_is_fallback = 1;
                g_custom_jetpack_base_up = (bi >= 3) ? 0.14f : 0.04f;
                g_custom_jetpack_base_back = 0.16f;
                g_custom_jetpack_mode = back_names[bi];
                break;
            }
        }
    }

    /* Resolve native BRC boostpack bone: CharacterVisual.boostpackBone first, then name search */
    if (g_f_cv_boostbone && is_unity_obj_alive(cv) && is_field_unity_obj_ref(g_f_cv_boostbone)) {
        void* bb = NULL;
        s_field_get(cv, g_f_cv_boostbone, &bb);
        if (is_unity_obj_alive(bb)) g_orig_jetpack_tf = bb;
    }
    if (is_unity_obj_alive(cv_tf)) {
        if (!is_unity_obj_alive(g_orig_jetpack_tf)) {
            g_orig_jetpack_tf = find_tf_by_name_ci(cv_tf, inst_tf, "jetpack", 0);
        }
        if (!is_unity_obj_alive(g_orig_jetpack_tf)) {
            g_orig_jetpack_tf = find_tf_by_name_ci(cv_tf, inst_tf, "jetpackPos", 0);
        }
        if (!is_unity_obj_alive(g_orig_jetpack_tf)) {
            g_orig_jetpack_tf = find_tf_by_name_ci(cv_tf, inst_tf, "boostPos", 0);
        }
        g_orig_skate_l_tf = find_tf_by_name_ci(cv_tf, inst_tf, "skateLeft(Clone)", 0);
        g_orig_skate_r_tf = find_tf_by_name_ci(cv_tf, inst_tf, "skateRight(Clone)", 0);
        g_orig_skateboard_tf = find_tf_by_name_ci(cv_tf, inst_tf, "skateboard", 0);
        if (is_unity_obj_alive(inst_tf)) g_custom_skateboard_tf = find_tf_by_name_ci(inst_tf, NULL, "skateboard", 0);
    }

    collect_boost_vfx_renderers(pl, cv);

    Vec3 p = {0.0f, 0.0f, 0.0f}, sc = {1.0f, 1.0f, 1.0f}, ws = {1.0f, 1.0f, 1.0f};
    Quat q = {0.0f, 0.0f, 0.0f, 1.0f};
    if (is_unity_obj_alive(g_custom_skate_off_l_tf) &&
        tf_get_vec3(g_m_tf_get_lpos, g_custom_skate_off_l_tf, &p) &&
        tf_get_quat(g_m_tf_get_lrot, g_custom_skate_off_l_tf, &q) &&
        tf_get_vec3(g_m_tf_get_lscale, g_custom_skate_off_l_tf, &sc)) {
        tf_get_vec3(g_m_tf_get_lossy_scale, g_custom_skate_off_l_tf, &ws);
        diag_log("SKATE_OFF", "L lpos=(%.3f,%.3f,%.3f) lrot=(%.3f,%.3f,%.3f,%.3f) lscale=(%.3f,%.3f,%.3f) ws=(%.3f,%.3f,%.3f)",
                 p.x, p.y, p.z, q.x, q.y, q.z, q.w, sc.x, sc.y, sc.z, ws.x, ws.y, ws.z);
    }
    if (is_unity_obj_alive(g_custom_skate_off_r_tf) &&
        tf_get_vec3(g_m_tf_get_lpos, g_custom_skate_off_r_tf, &p) &&
        tf_get_quat(g_m_tf_get_lrot, g_custom_skate_off_r_tf, &q) &&
        tf_get_vec3(g_m_tf_get_lscale, g_custom_skate_off_r_tf, &sc)) {
        tf_get_vec3(g_m_tf_get_lossy_scale, g_custom_skate_off_r_tf, &ws);
        diag_log("SKATE_OFF", "R lpos=(%.3f,%.3f,%.3f) lrot=(%.3f,%.3f,%.3f,%.3f) lscale=(%.3f,%.3f,%.3f) ws=(%.3f,%.3f,%.3f)",
                 p.x, p.y, p.z, q.x, q.y, q.z, q.w, sc.x, sc.y, sc.z, ws.x, ws.y, ws.z);
    }
    if (is_unity_obj_alive(g_orig_jetpack_tf) && is_unity_obj_alive(g_custom_jetpack_tf)) {
        char onm[64];
        get_obj_name_safe(g_orig_jetpack_tf, onm, sizeof(onm));
        diag_log("JETPACK_SYNC", "init orig='%s'(%p) src='%s'(%p) fallback=%d rig_scale=%.2f",
                 onm, g_orig_jetpack_tf, g_custom_jetpack_mode, g_custom_jetpack_tf,
                 g_custom_jetpack_is_fallback, g_custom_rig_scale);
    } else {
        diag_log("JETPACK_SYNC", "init missing orig=%p custom=%p src='%s'",
                 g_orig_jetpack_tf, g_custom_jetpack_tf, g_custom_jetpack_mode);
    }
}

static void sync_one_inline_skate(const char* tag, void** cached_tf, const char* skate_name,
                                  void* custom_off_tf, void* custom_foot_tf,
                                  int* saved, float sv_lp[3], float sv_lr[4], float sv_ls[3],
                                  int* logged) {
    if (!is_unity_obj_alive(*cached_tf) && is_unity_obj_alive(g_skate_search_cv_tf)) {
        *cached_tf = find_tf_by_name_ci(g_skate_search_cv_tf, g_skate_skip_inst_tf, skate_name, 0);
    }
    void* stf = *cached_tf;
    if (!is_unity_obj_alive(stf) || !g_m_tf_get_parent) return;
    void* ep = NULL;
    void* par = s_runtime_invoke(g_m_tf_get_parent, stf, NULL, &ep);
    if (ep || !is_unity_obj_alive(par)) return;
    char pnm[64];
    get_obj_name_safe(par, pnm, sizeof(pnm));
    if (!str_contains_ci(pnm, "foot")) return;

    if (!*saved) {
        Vec3 lp = {0.0f, 0.0f, 0.0f}, ls = {1.0f, 1.0f, 1.0f};
        Quat lr = {0.0f, 0.0f, 0.0f, 1.0f};
        if (tf_get_vec3(g_m_tf_get_lpos, stf, &lp) &&
            tf_get_quat(g_m_tf_get_lrot, stf, &lr) &&
            tf_get_vec3(g_m_tf_get_lscale, stf, &ls)) {
            sv_lp[0] = lp.x; sv_lp[1] = lp.y; sv_lp[2] = lp.z;
            sv_lr[0] = lr.x; sv_lr[1] = lr.y; sv_lr[2] = lr.z; sv_lr[3] = lr.w;
            sv_ls[0] = ls.x; sv_ls[1] = ls.y; sv_ls[2] = ls.z;
            *saved = 1;
        }
    }

    int has_off = is_unity_obj_alive(custom_off_tf);
    void* src_tf = has_off ? custom_off_tf : custom_foot_tf;
    if (!is_unity_obj_alive(src_tf)) return;

    Vec3 wp = {0.0f, 0.0f, 0.0f};
    if (g_m_tf_set_pos && tf_get_vec3(g_m_tf_get_pos, src_tf, &wp)) {
        void* a[1] = { &wp }; void* e2 = NULL;
        s_runtime_invoke(g_m_tf_set_pos, stf, a, &e2);
    }
    if (has_off) {
        Quat wr = {0.0f, 0.0f, 0.0f, 1.0f};
        if (g_m_tf_set_rot && tf_get_quat(g_m_tf_get_rot, custom_off_tf, &wr)) {
            void* a[1] = { &wr }; void* e2 = NULL;
            s_runtime_invoke(g_m_tf_set_rot, stf, a, &e2);
        }
        Vec3 ows = {1.0f, 1.0f, 1.0f}, pws = {1.0f, 1.0f, 1.0f};
        if (g_m_tf_set_lscale &&
            tf_get_vec3(g_m_tf_get_lossy_scale, custom_off_tf, &ows) &&
            tf_get_vec3(g_m_tf_get_lossy_scale, par, &pws)) {
            float pavg = (fabsf(pws.x) + fabsf(pws.y) + fabsf(pws.z)) * (1.0f / 3.0f);
            if (pavg < 1e-4f || !isfinite(pavg)) pavg = 1.0f;
            int uni = (fabsf(pws.x - pws.y) < 0.02f && fabsf(pws.x - pws.z) < 0.02f);
            float px = uni ? pavg : (fabsf(pws.x) > 1e-4f ? fabsf(pws.x) : 1.0f);
            float py = uni ? pavg : (fabsf(pws.y) > 1e-4f ? fabsf(pws.y) : 1.0f);
            float pz = uni ? pavg : (fabsf(pws.z) > 1e-4f ? fabsf(pws.z) : 1.0f);
            Vec3 ts = {
                clamp_scale_axis(fabsf(ows.x) / px),
                clamp_scale_axis(fabsf(ows.y) / py),
                clamp_scale_axis(fabsf(ows.z) / pz)
            };
            void* a[1] = { &ts }; void* e2 = NULL;
            s_runtime_invoke(g_m_tf_set_lscale, stf, a, &e2);
            if (!*logged) {
                *logged = 1;
                diag_log("SKATE_SYNC", "%s par='%s' ows=(%.3f,%.3f,%.3f) pws=(%.3f,%.3f,%.3f) -> lscale=(%.3f,%.3f,%.3f)",
                         tag, pnm, ows.x, ows.y, ows.z, pws.x, pws.y, pws.z, ts.x, ts.y, ts.z);
            }
        }
    } else if (!*logged) {
        *logged = 1;
        diag_log("SKATE_SYNC", "%s par='%s' fallback=custom_foot (no skateOffset)", tag, pnm);
    }
}

static void sync_jetpack_to_custom_back(void) {
    if (!g_m_tf_set_pos || !g_m_tf_get_pos) return;
    if (!is_unity_obj_alive(g_orig_jetpack_tf) && is_unity_obj_alive(g_skate_search_cv_tf)) {
        g_orig_jetpack_tf = find_tf_by_name_ci(g_skate_search_cv_tf, g_skate_skip_inst_tf, "jetpack", 0);
    }
    if (!is_unity_obj_alive(g_orig_jetpack_tf) || !is_unity_obj_alive(g_custom_jetpack_tf)) return;
    if (!g_orig_jetpack_saved) {
        Vec3 lp = {0.0f, 0.0f, 0.0f};
        if (tf_get_vec3(g_m_tf_get_lpos, g_orig_jetpack_tf, &lp)) {
            g_orig_jetpack_lpos[0] = lp.x; g_orig_jetpack_lpos[1] = lp.y; g_orig_jetpack_lpos[2] = lp.z;
            g_orig_jetpack_saved = 1;
        }
    }
    Vec3 wp = {0.0f, 0.0f, 0.0f};
    if (!tf_get_vec3(g_m_tf_get_pos, g_custom_jetpack_tf, &wp)) return;

    float off_y = 0.0f, off_z = 0.0f;
    pthread_mutex_lock(&g_skin_lock);
    off_y = g_boost_off_y;
    off_z = g_boost_off_z;
    pthread_mutex_unlock(&g_skin_lock);

    float total_up = (g_custom_jetpack_is_fallback ? (g_custom_jetpack_base_up * g_custom_rig_scale) : 0.0f) + off_y;
    float total_back = (g_custom_jetpack_is_fallback ? (g_custom_jetpack_base_back * g_custom_rig_scale) : 0.0f) + off_z;

    Vec3 tp = wp;
    if (fabsf(total_up) > 1e-4f || fabsf(total_back) > 1e-4f) {
        Quat cv_rot = {0.0f, 0.0f, 0.0f, 1.0f};
        if (is_unity_obj_alive(g_skate_search_cv_tf)) {
            tf_get_quat(g_m_tf_get_rot, g_skate_search_cv_tf, &cv_rot);
        }
        Vec3 local_off = { 0.0f, total_up, -total_back };
        Vec3 w_off = quat_rotate_vec3(cv_rot, local_off);
        tp.x += w_off.x;
        tp.y += w_off.y;
        tp.z += w_off.z;
    }

    g_last_jp_target[0] = tp.x;
    g_last_jp_target[1] = tp.y;
    g_last_jp_target[2] = tp.z;
    g_has_last_jp_target = 1;
    void* a[1] = { &tp }; void* e2 = NULL;
    s_runtime_invoke(g_m_tf_set_pos, g_orig_jetpack_tf, a, &e2);
    for (int bti = 0; bti < g_boost_sync_tf_count; bti++) {
        void* btf = g_boost_sync_tfs[bti];
        if (!is_unity_obj_alive(btf)) continue;
        if (!g_boost_sync_saved[bti]) {
            Vec3 lp = {0.0f, 0.0f, 0.0f};
            if (tf_get_vec3(g_m_tf_get_lpos, btf, &lp)) {
                g_boost_sync_lpos[bti][0] = lp.x;
                g_boost_sync_lpos[bti][1] = lp.y;
                g_boost_sync_lpos[bti][2] = lp.z;
                g_boost_sync_saved[bti] = 1;
            }
        }
        void* ba[1] = { &tp }; void* be = NULL;
        s_runtime_invoke(g_m_tf_set_pos, btf, ba, &be);
    }
    if (!g_jetpack_sync_logged) {
        g_jetpack_sync_logged = 1;
        diag_log("JETPACK_SYNC", "synced src='%s' fb=%d custom=(%.3f,%.3f,%.3f) -> target=(%.3f,%.3f,%.3f) off=(%.2f,%.2f)",
                 g_custom_jetpack_mode, g_custom_jetpack_is_fallback,
                 wp.x, wp.y, wp.z, tp.x, tp.y, tp.z, off_y, off_z);
    }
}

static int32_t invoke_cv_anim_getter(void* method, void* cv, int32_t char_id) {
    if (!method || !s_runtime_invoke) return 0;
    int is_static = 1;
    if (s_method_get_flags) {
        is_static = (s_method_get_flags(method, NULL) & 0x0010u) != 0;
    }
    void* obj = is_static ? NULL : cv;
    if (!is_static && !is_unity_obj_alive(obj)) return 0;
    void* a[1] = { &char_id };
    void* exc = NULL;
    void* box = s_runtime_invoke(method, obj, a, &exc);
    if (exc || !box) return 0;
    return *(const int32_t*)((const uint8_t*)box + 0x10);
}

static void cache_cb_hands_and_anims(void* pl, void* cv, void* inst_tf, void* cv_tf, const SkinManifest* man) {
    g_orig_prop_l_tf = NULL; g_orig_prop_r_tf = NULL;
    g_orig_hand_l_tf = NULL; g_orig_hand_r_tf = NULL;
    g_custom_prop_l_tf = NULL; g_custom_prop_r_tf = NULL;
    g_custom_hand_l_tf = NULL; g_custom_hand_r_tf = NULL;
    g_orig_hand_l_tgt = NULL; g_orig_hand_r_tgt = NULL;
    g_orig_hand_l_saved = 0; g_orig_hand_r_saved = 0;
    g_hand_sync_logged_l = 0; g_hand_sync_logged_r = 0;
    g_cb_orig_fs_hash = 0; g_cb_cust_fs_hash = 0;
    g_cb_orig_bn_hash = 0; g_cb_cust_bn_hash = 0;
    g_cb_anim_logged = 0;

    if (is_unity_obj_alive(inst_tf)) {
        g_custom_prop_l_tf = find_tf_by_name_ci(inst_tf, NULL, "propl", 0);
        g_custom_prop_r_tf = find_tf_by_name_ci(inst_tf, NULL, "propr", 0);
        g_custom_l_upper_tf = get_custom_human_bone(13 /* LeftUpperArm */);
        g_custom_l_lower_tf = get_custom_human_bone(15 /* LeftLowerArm */);
        g_custom_r_upper_tf = get_custom_human_bone(14 /* RightUpperArm */);
        g_custom_r_lower_tf = get_custom_human_bone(16 /* RightLowerArm */);
        g_custom_hand_l_tf = find_tf_by_name_ci(inst_tf, NULL, "handl", 0);
        if (!is_unity_obj_alive(g_custom_hand_l_tf)) g_custom_hand_l_tf = get_custom_human_bone(17 /* LeftHand */);
        g_custom_hand_r_tf = find_tf_by_name_ci(inst_tf, NULL, "handr", 0);
        if (!is_unity_obj_alive(g_custom_hand_r_tf)) g_custom_hand_r_tf = get_custom_human_bone(18 /* RightHand */);

        /* Keep Player.headTf & Player.phoneDirBone on native metalHead(Clone) transforms:
           overwriting them causes NullReferenceException in Player.LateUpdateAnimation()
           (Transform.get_localRotation) on SPR/graffiti; Player.heightToHead stays updated. */
    }

    if (is_unity_obj_alive(cv)) {
        if (g_f_cv_handl && is_field_unity_obj_ref(g_f_cv_handl)) s_field_get(cv, g_f_cv_handl, &g_orig_hand_l_tf);
        if (g_f_cv_handr && is_field_unity_obj_ref(g_f_cv_handr)) s_field_get(cv, g_f_cv_handr, &g_orig_hand_r_tf);
    }
    if (is_unity_obj_alive(cv_tf)) {
        g_orig_prop_l_tf = find_tf_by_name_ci(cv_tf, inst_tf, "propl", 0);
        g_orig_prop_r_tf = find_tf_by_name_ci(cv_tf, inst_tf, "propr", 0);
        if (!is_unity_obj_alive(g_orig_hand_l_tf)) g_orig_hand_l_tf = find_tf_by_name_ci(cv_tf, inst_tf, "handl", 0);
        if (!is_unity_obj_alive(g_orig_hand_r_tf)) g_orig_hand_r_tf = find_tf_by_name_ci(cv_tf, inst_tf, "handr", 0);
    }

    diag_log("HAND_SYNC", "init L orig(prop=%p,hand=%p) cust(prop=%p,hand=%p) R orig(prop=%p,hand=%p) cust(prop=%p,hand=%p)",
             g_orig_prop_l_tf, g_orig_hand_l_tf, g_custom_prop_l_tf, g_custom_hand_l_tf,
             g_orig_prop_r_tf, g_orig_hand_r_tf, g_custom_prop_r_tf, g_custom_hand_r_tf);

    /* CrewBoom freestyleAnim & bounceAnim overrides (safe Animator Play substitution) */
    if (man && man->valid && is_unity_obj_alive(pl) && g_f_pl_char && s_field_get) {
        int32_t cur_ch = -1;
        s_field_get(pl, g_f_pl_char, &cur_ch);
        if (cur_ch >= 0 && cur_ch < 32) {
            if (man->has_freestyle_anim && man->freestyle_anim >= 0 && man->freestyle_anim < 32 && g_m_cv_get_freestyle) {
                g_cb_orig_fs_hash = invoke_cv_anim_getter(g_m_cv_get_freestyle, cv, cur_ch);
                g_cb_cust_fs_hash = invoke_cv_anim_getter(g_m_cv_get_freestyle, cv, (int32_t)man->freestyle_anim);
            }
            if (man->has_bounce_anim && man->bounce_anim >= 0 && man->bounce_anim < 32 && g_m_cv_get_bounce) {
                g_cb_orig_bn_hash = invoke_cv_anim_getter(g_m_cv_get_bounce, cv, cur_ch);
                g_cb_cust_bn_hash = invoke_cv_anim_getter(g_m_cv_get_bounce, cv, (int32_t)man->bounce_anim);
            }
        }
        if (!g_cb_anim_logged) {
            g_cb_anim_logged = 1;
            diag_log("CB_ANIM", "char=%d fs=%d(0x%x->0x%x) bn=%d(0x%x->0x%x)",
                     (int)cur_ch,
                     man->has_freestyle_anim ? man->freestyle_anim : -1,
                     (unsigned)g_cb_orig_fs_hash, (unsigned)g_cb_cust_fs_hash,
                     man->has_bounce_anim ? man->bounce_anim : -1,
                     (unsigned)g_cb_orig_bn_hash, (unsigned)g_cb_cust_bn_hash);
        }
    }
}

static void sync_one_hand_or_prop(const char* tag,
                                  void* orig_prop_tf, void* orig_hand_tf,
                                  void* cust_prop_tf, void* cust_hand_tf,
                                  void** saved_tgt, int* saved,
                                  float sv_lp[3], float sv_lr[4], float sv_ls[3],
                                  int* logged) {
    if (!g_m_tf_set_pos || !g_m_tf_get_pos) return;
    void* tgt = NULL;
    void* src = NULL;
    const char* mode = "none";
    if (is_unity_obj_alive(orig_prop_tf) && is_unity_obj_alive(cust_prop_tf)) {
        tgt = orig_prop_tf; src = cust_prop_tf; mode = "prop->prop";
    } else if (is_unity_obj_alive(orig_prop_tf) && is_unity_obj_alive(cust_hand_tf)) {
        tgt = orig_prop_tf; src = cust_hand_tf; mode = "hand->prop";
    } else if (is_unity_obj_alive(orig_hand_tf) && is_unity_obj_alive(cust_hand_tf)) {
        tgt = orig_hand_tf; src = cust_hand_tf; mode = "hand->hand";
    }
    if (!tgt || !src) return;
    if (!*saved) {
        Vec3 lp = {0.0f, 0.0f, 0.0f}, ls = {1.0f, 1.0f, 1.0f};
        Quat lr = {0.0f, 0.0f, 0.0f, 1.0f};
        if (tf_get_vec3(g_m_tf_get_lpos, tgt, &lp) &&
            tf_get_quat(g_m_tf_get_lrot, tgt, &lr) &&
            tf_get_vec3(g_m_tf_get_lscale, tgt, &ls)) {
            sv_lp[0] = lp.x; sv_lp[1] = lp.y; sv_lp[2] = lp.z;
            sv_lr[0] = lr.x; sv_lr[1] = lr.y; sv_lr[2] = lr.z; sv_lr[3] = lr.w;
            sv_ls[0] = ls.x; sv_ls[1] = ls.y; sv_ls[2] = ls.z;
            *saved_tgt = tgt;
            *saved = 1;
        }
    }
    Vec3 wp = {0.0f, 0.0f, 0.0f};
    if (tf_get_vec3(g_m_tf_get_pos, src, &wp)) {
        void* a[1] = { &wp }; void* e2 = NULL;
        s_runtime_invoke(g_m_tf_set_pos, tgt, a, &e2);
    }
    Quat wr = {0.0f, 0.0f, 0.0f, 1.0f};
    if (g_m_tf_set_rot && tf_get_quat(g_m_tf_get_rot, src, &wr)) {
        void* a[1] = { &wr }; void* e2 = NULL;
        s_runtime_invoke(g_m_tf_set_rot, tgt, a, &e2);
    }
    if (!*logged) {
        *logged = 1;
        char tnm[64], snm[64];
        get_obj_name_safe(tgt, tnm, sizeof(tnm));
        get_obj_name_safe(src, snm, sizeof(snm));
        diag_log("HAND_SYNC", "%s %s tgt='%s' src='%s'", tag, mode, tnm, snm);
    }
}

static Vec3 vec3_sub(Vec3 a, Vec3 b) { return (Vec3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static Vec3 vec3_add(Vec3 a, Vec3 b) { return (Vec3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static Vec3 vec3_scale(Vec3 a, float s) { return (Vec3){ a.x * s, a.y * s, a.z * s }; }
static float vec3_dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 vec3_cross(Vec3 a, Vec3 b) {
    return (Vec3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
static float vec3_len(Vec3 a) { return sqrtf(vec3_dot(a, a)); }
static Vec3 vec3_norm(Vec3 a) {
    float l = vec3_len(a);
    if (l < 1e-6f || !isfinite(l)) return (Vec3){ 0.0f, 0.0f, 0.0f };
    float inv = 1.0f / l;
    return (Vec3){ a.x * inv, a.y * inv, a.z * inv };
}
static Quat quat_mul(Quat a, Quat b) {
    Quat o;
    o.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    o.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    o.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    o.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    return quat_normalize(o);
}
static Quat quat_axis_angle(Vec3 axis, float rad) {
    Vec3 a = vec3_norm(axis);
    float s = sinf(rad * 0.5f);
    return quat_normalize((Quat){ a.x * s, a.y * s, a.z * s, cosf(rad * 0.5f) });
}
static Quat quat_from_to(Vec3 from, Vec3 to) {
    Vec3 u = vec3_norm(from);
    Vec3 v = vec3_norm(to);
    float d = vec3_dot(u, v);
    if (d > 0.999999f) return (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
    if (d < -0.999999f) {
        Vec3 ax = vec3_cross((Vec3){ 1.0f, 0.0f, 0.0f }, u);
        if (vec3_len(ax) < 1e-4f) ax = vec3_cross((Vec3){ 0.0f, 1.0f, 0.0f }, u);
        return quat_axis_angle(ax, 3.14159265f);
    }
    Vec3 c = vec3_cross(u, v);
    return quat_normalize((Quat){ c.x, c.y, c.z, 1.0f + d });
}
static Quat cb_quat_conj(Quat q) {
    return quat_normalize((Quat){ -q.x, -q.y, -q.z, q.w });
}
static Quat cb_quat_from_basis(Vec3 r, Vec3 u, Vec3 f) {
    float m00 = r.x, m01 = u.x, m02 = f.x;
    float m10 = r.y, m11 = u.y, m12 = f.y;
    float m20 = r.z, m21 = u.z, m22 = f.z;
    float tr = m00 + m11 + m22;
    Quat q;
    if (tr > 0.0f) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        q = (Quat){ (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s };
    } else if (m00 > m11 && m00 > m22) {
        float s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q = (Quat){ 0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s };
    } else if (m11 > m22) {
        float s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q = (Quat){ (m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s };
    } else {
        float s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q = (Quat){ (m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s };
    }
    return quat_normalize(q);
}
static int cb_make_foot_basis(Vec3 fwd_in_cv, float max_abs_y, Quat* out_q) {
    float fl = vec3_len(fwd_in_cv);
    if (!isfinite(fl) || fl < 0.02f || !out_q) return 0;
    Vec3 f = vec3_norm(fwd_in_cv);
    Vec3 up_ref = { 0.0f, 1.0f, 0.0f };
    float du = vec3_dot(up_ref, f);
    if (!isfinite(du) || fabsf(du) > max_abs_y) return 0;
    Vec3 u = vec3_norm(vec3_sub(up_ref, vec3_scale(f, du)));
    if (vec3_len(u) < 0.1f) return 0;
    Vec3 r = vec3_norm(vec3_cross(u, f));
    if (vec3_len(r) < 0.1f) return 0;
    *out_q = cb_quat_from_basis(r, u, f);
    return 1;
}

static void solve_one_bmx_arm_ik(const char* tag,
                                 void* upper_tf, void* lower_tf, void* hand_tf,
                                 void* target_tf, void* orig_prop_tf,
                                 int* logged) {
    if (!g_m_tf_get_pos || !g_m_tf_get_rot || !g_m_tf_set_rot) return;
    if (!is_unity_obj_alive(upper_tf) || !is_unity_obj_alive(lower_tf) ||
        !is_unity_obj_alive(hand_tf) || !is_unity_obj_alive(target_tf)) return;
    if (target_tf == orig_prop_tf) return;
    if (upper_tf == lower_tf || lower_tf == hand_tf || upper_tf == hand_tf) return;

    Vec3 S, E, W, T;
    Quat S_rot, E_rot;
    if (!tf_get_vec3(g_m_tf_get_pos, upper_tf, &S) ||
        !tf_get_vec3(g_m_tf_get_pos, lower_tf, &E) ||
        !tf_get_vec3(g_m_tf_get_pos, hand_tf, &W) ||
        !tf_get_vec3(g_m_tf_get_pos, target_tf, &T) ||
        !tf_get_quat(g_m_tf_get_rot, upper_tf, &S_rot) ||
        !tf_get_quat(g_m_tf_get_rot, lower_tf, &E_rot)) return;

    Vec3 u = vec3_sub(E, S);
    Vec3 f = vec3_sub(W, E);
    Vec3 ws = vec3_sub(W, S);
    Vec3 tvec = vec3_sub(T, S);
    float len1 = vec3_len(u);
    float len2 = vec3_len(f);
    float d_cur = vec3_len(ws);
    float d_raw = vec3_len(tvec);
    if (!isfinite(len1) || !isfinite(len2) || !isfinite(d_cur) || !isfinite(d_raw)) return;
    if (len1 < 0.05f || len2 < 0.05f || d_cur < 0.02f || d_raw < 0.02f) return;

    float err_before = vec3_len(vec3_sub(T, W));
    if (err_before < 0.002f) return;

    float d_min = fabsf(len1 - len2) + 0.005f;
    float d_max = (len1 + len2) - 0.002f;
    if (d_max <= d_min) return;
    float d = d_raw < d_min ? d_min : (d_raw > d_max ? d_max : d_raw);
    Vec3 t_dir = vec3_norm(tvec);
    Vec3 T_c = vec3_add(S, vec3_scale(t_dir, d));

    Quat q_aim = quat_from_to(ws, tvec);
    Vec3 pole = vec3_cross(u, f);
    if (vec3_len(pole) < 1e-3f * len1 * len2) {
        pole = vec3_cross(ws, (Vec3){ 0.0f, -1.0f, 0.0f });
        if (vec3_len(pole) < 1e-3f * d_cur) pole = vec3_cross(ws, (Vec3){ 1.0f, 0.0f, 0.0f });
    }
    Vec3 bend_axis = vec3_norm(quat_rotate_vec3(q_aim, pole));
    float cos_cur = (len1 * len1 + d_cur * d_cur - len2 * len2) / (2.0f * len1 * d_cur);
    float cos_new = (len1 * len1 + d * d - len2 * len2) / (2.0f * len1 * d);
    if (cos_cur < -1.0f) cos_cur = -1.0f;
    if (cos_cur > 1.0f) cos_cur = 1.0f;
    if (cos_new < -1.0f) cos_new = -1.0f;
    if (cos_new > 1.0f) cos_new = 1.0f;
    float a_delta = acosf(cos_new) - acosf(cos_cur);
    Quat q_sh = quat_mul(quat_axis_angle(bend_axis, -a_delta), q_aim);
    Quat S_new_rot = quat_mul(q_sh, S_rot);
    if (!isfinite(S_new_rot.x) || !isfinite(S_new_rot.y) || !isfinite(S_new_rot.z) || !isfinite(S_new_rot.w)) return;
    void* sa[1] = { &S_new_rot }; void* es = NULL;
    s_runtime_invoke(g_m_tf_set_rot, upper_tf, sa, &es);

    Vec3 E_new = vec3_add(S, quat_rotate_vec3(q_sh, u));
    Vec3 f_new = quat_rotate_vec3(q_sh, f);
    Quat q_el = quat_from_to(f_new, vec3_sub(T_c, E_new));
    Quat E_new_rot = quat_mul(q_el, quat_mul(q_sh, E_rot));
    if (!isfinite(E_new_rot.x) || !isfinite(E_new_rot.y) || !isfinite(E_new_rot.z) || !isfinite(E_new_rot.w)) return;
    void* ea[1] = { &E_new_rot }; void* ee = NULL;
    s_runtime_invoke(g_m_tf_set_rot, lower_tf, ea, &ee);

    if (!*logged) {
        *logged = 1;
        Vec3 W_after = W;
        tf_get_vec3(g_m_tf_get_pos, hand_tf, &W_after);
        float err_after = vec3_len(vec3_sub(T, W_after));
        diag_log("BMX_IK", "%s err=%.3f->%.3f l1=%.3f l2=%.3f d=%.3f/%.3f",
                 tag, err_before, err_after, len1, len2, d_raw, d);
    }
}

static void sync_bmx_hands_ik(void) {
    if (!g_in_late_hook || !g_anim_is_human || !g_f_pl_move_style || !s_field_get) return;
    if (!is_unity_obj_alive(g_applied_pl)) return;
    int32_t ms = -1;
    s_field_get(g_applied_pl, g_f_pl_move_style, &ms);
    if (ms != 1 /* MoveStyle.BMX */) return;
    solve_one_bmx_arm_ik("L", g_custom_l_upper_tf, g_custom_l_lower_tf, g_custom_hand_l_tf,
                         g_orig_hand_l_tf, g_orig_prop_l_tf, &g_bmx_ik_logged_l);
    solve_one_bmx_arm_ik("R", g_custom_r_upper_tf, g_custom_r_lower_tf, g_custom_hand_r_tf,
                         g_orig_hand_r_tf, g_orig_prop_r_tf, &g_bmx_ik_logged_r);
}

static void sync_native_props_to_custom_rig(void) {
    if (!is_unity_obj_alive(g_custom_prefab_go)) return;
    set_crash_step("sync_props_jetpack");
    sync_jetpack_to_custom_back();
    set_crash_step("sync_props_boost_vfx");
    enforce_boost_vfx_visibility();
    set_crash_step("sync_props_bmx_ik");
    sync_bmx_hands_ik();
    set_crash_step("sync_props_skate_l");
    sync_one_inline_skate("L", &g_orig_skate_l_tf, "skateLeft(Clone)",
                          g_custom_skate_off_l_tf, g_custom_foot_l_tf,
                          &g_orig_skate_l_saved, g_orig_skate_l_lpos, g_orig_skate_l_lrot, g_orig_skate_l_lscale,
                          &g_skate_sync_logged_l);
    set_crash_step("sync_props_hand_l");
    sync_one_hand_or_prop("L", g_orig_prop_l_tf, g_orig_hand_l_tf,
                          g_custom_prop_l_tf, g_custom_hand_l_tf,
                          &g_orig_hand_l_tgt, &g_orig_hand_l_saved,
                          g_orig_hand_l_lpos, g_orig_hand_l_lrot, g_orig_hand_l_lscale,
                          &g_hand_sync_logged_l);
    set_crash_step("sync_props_hand_r");
    sync_one_hand_or_prop("R", g_orig_prop_r_tf, g_orig_hand_r_tf,
                          g_custom_prop_r_tf, g_custom_hand_r_tf,
                          &g_orig_hand_r_tgt, &g_orig_hand_r_saved,
                          g_orig_hand_r_lpos, g_orig_hand_r_lrot, g_orig_hand_r_lscale,
                          &g_hand_sync_logged_r);
    sync_one_inline_skate("R", &g_orig_skate_r_tf, "skateRight(Clone)",
                          g_custom_skate_off_r_tf, g_custom_foot_r_tf,
                          &g_orig_skate_r_saved, g_orig_skate_r_lpos, g_orig_skate_r_lrot, g_orig_skate_r_lscale,
                          &g_skate_sync_logged_r);
    set_crash_step("sync_props_done");
}

static void apply_custom_skate_offsets_if_active(void) {
    sync_native_props_to_custom_rig();
}

static void watch_orig_props_diag(void) {
    if (!is_unity_obj_alive(g_custom_prefab_go)) return;
    if (g_prop_watch_count <= 0) return;
    if ((g_prop_watch_tick++ % 15) != 0) return;
    for (int i = 0; i < g_prop_watch_count; i++) {
        PropWatch* w = &g_prop_watch[i];
        if (!is_unity_obj_alive(w->tf)) continue;
        int32_t cnt = get_tf_child_count_safe(w->tf);
        if (cnt != w->last_cnt) {
            if (w->logs_left > 0) {
                w->logs_left--;
                diag_log("PROP_WATCH", "'%s' children %d->%d", w->name, (int)w->last_cnt, (int)cnt);
                log_tf_state("PROP_WATCH_P", w->tf);
                if (g_m_tf_get_child) {
                    for (int32_t j = 0; j < cnt && j < 8; j++) {
                        void* a[1] = { &j };
                        void* exc = NULL;
                        void* ch = s_runtime_invoke(g_m_tf_get_child, w->tf, a, &exc);
                        if (!exc && is_unity_obj_alive(ch)) log_tf_state("PROP_WATCH_C", ch);
                    }
                }
            }
            w->last_cnt = cnt;
        }
    }
}
static void keep_orig_renderers_hidden(void) {
    if (!g_m_rend_set_en || g_orig_rend_count <= 0) return;
    if (!is_unity_obj_alive(g_custom_prefab_go)) return;
    if ((g_hide_check_tick++ % 12) != 0) return;
    for (int i = 0; i < g_orig_rend_count; i++) {
        void* r = g_orig_rends[i];
        if (!is_unity_obj_alive(r)) continue;
        if (g_m_rend_get_en) {
            void* exc = NULL;
            void* enb = s_runtime_invoke(g_m_rend_get_en, r, NULL, &exc);
            if (!exc && enb && *(const uint8_t*)((const uint8_t*)enb + 0x10) == 0) continue;
        }
        uint8_t off = 0;
        void* a[1] = { &off };
        void* exc = NULL;
        s_runtime_invoke(g_m_rend_set_en, r, a, &exc);
    }
}

static void apply_outfit_and_mats_to_inst(void* inst, void* ab, const SkinManifest* man, int outfit_idx, void* sh_ambient, void* sh_cutoff, const char* active_rends) {
    if (!is_unity_obj_alive(inst) || !g_t_renderer || !g_m_go_get_comps_children) return;
    g_mat_clone_log_count = 0;
    int use_cb_own = (inst == g_custom_prefab_go && g_cb_swapped_active && g_cb_own_rend_count > 0);
    int32_t rlen = 0;
    void** ritems = NULL;
    if (use_cb_own) {
        rlen = (int32_t)g_cb_own_rend_count;
        ritems = g_cb_own_rends;
    } else {
        uint8_t inc = 1;
        void* a2[2] = { g_t_renderer, &inc };
        void* e2 = NULL;
        void* rarr = s_runtime_invoke(g_m_go_get_comps_children, inst, a2, &e2);
        if (e2 || !rarr) return;
        rlen = *(const int32_t*)((const uint8_t*)rarr + 0x18);
        ritems = (void**)((uint8_t*)rarr + 0x20);
    }

    const SmOutfit* co = NULL;
    if (man && man->valid && man->outfit_count > 0) {
        int oi = (outfit_idx >= 0 && outfit_idx < man->outfit_count) ? outfit_idx : 0;
        co = &man->outfits[oi];
    }

    int legacy_matched = 0;
    if (!co && active_rends && active_rends[0] && g_m_uobj_get_name) {
        for (int32_t i = 0; i < rlen; i++) {
            void* r = ritems[i];
            if (!is_unity_obj_alive(r)) continue;
            void* e3 = NULL;
            void* ns = s_runtime_invoke(g_m_uobj_get_name, r, NULL, &e3);
            if (!e3 && ns) {
                char rname[128];
                read_il2cpp_str_utf8(ns, rname, sizeof(rname));
                if (name_in_pipe_list(rname, active_rends)) legacy_matched++;
            }
        }
    }

    for (int32_t i = 0; i < rlen; i++) {
        void* r = ritems[i];
        if (!is_unity_obj_alive(r)) continue;
        char rname[128];
        rname[0] = '\0';
        if (g_m_uobj_get_name) {
            void* e3 = NULL;
            void* ns = s_runtime_invoke(g_m_uobj_get_name, r, NULL, &e3);
            if (!e3 && ns) read_il2cpp_str_utf8(ns, rname, sizeof(rname));
        }

        const SmRendMats* rm = NULL;
        int enable_r = 1;
        if (co) {
            for (int k = 0; k < co->rend_count; k++) {
                if (strcmp(co->rends[k].renderer, rname) == 0) { rm = &co->rends[k]; break; }
            }
            if (!rm) {
                for (int k = 0; k < co->rend_count; k++) {
                    if (strcasecmp(co->rends[k].renderer, rname) == 0) { rm = &co->rends[k]; break; }
                }
            }
            if (rm) {
                enable_r = rm->enabled;
            } else if (co->enabled_count > 0) {
                int found_en = 0;
                for (int k = 0; k < co->enabled_count; k++) {
                    if (strcasecmp(co->enabled_rends[k], rname) == 0) { found_en = 1; break; }
                }
                enable_r = found_en;
            }
        } else if (legacy_matched > 0) {
            enable_r = name_in_pipe_list(rname, active_rends);
        }
        /* Never let outfit switching hide runtime game VFX renderers (fallback guard) */
        if (!use_cb_own && !rm && !enable_r && is_vfx_renderer(r)) {
            enable_r = 1;
        }

        if (g_m_comp_get_go && g_m_go_set_active) {
            void* e3 = NULL;
            void* rgo = s_runtime_invoke(g_m_comp_get_go, r, NULL, &e3);
            if (!e3 && is_unity_obj_alive(rgo)) {
                int can_deactivate = 1;
                if (!enable_r && g_m_comp_get_tf && g_m_tf_child_cnt) {
                    void* et = NULL;
                    void* rtf = s_runtime_invoke(g_m_comp_get_tf, r, NULL, &et);
                    if (!et && is_unity_obj_alive(rtf)) {
                        void* ec = NULL;
                        void* cbox = s_runtime_invoke(g_m_tf_child_cnt, rtf, NULL, &ec);
                        if (!ec && cbox && *(const int32_t*)((const uint8_t*)cbox + 0x10) > 0) {
                            can_deactivate = 0;
                        }
                    }
                }
                if (enable_r || can_deactivate) {
                    uint8_t on = (uint8_t)(enable_r ? 1 : 0);
                    void* sa[1] = { &on };
                    void* e4 = NULL;
                    s_runtime_invoke(g_m_go_set_active, rgo, sa, &e4);
                }
            }
        }
        if (g_m_rend_set_en) {
            uint8_t on = (uint8_t)(enable_r ? 1 : 0);
            void* ea[1] = { &on }; void* e3 = NULL;
            s_runtime_invoke(g_m_rend_set_en, r, ea, &e3);
        }
        if (!enable_r) continue;

        if (g_m_rend_get_shmats && g_m_rend_set_shmats && g_k_mat && s_array_new) {
            void* e3 = NULL;
            void* mats = s_runtime_invoke(g_m_rend_get_shmats, r, NULL, &e3);
            int32_t mlen = (!e3 && mats) ? *(const int32_t*)((const uint8_t*)mats + 0x18) : 0;
            void** om = mats ? (void**)((uint8_t*)mats + 0x20) : NULL;
            int32_t out_len = (rm && rm->mat_count > 0) ? rm->mat_count : mlen;
            if (out_len <= 0 || out_len > 64) continue;
            void* nm_arr = s_array_new(g_k_mat, (uintptr_t)out_len);
            if (!nm_arr) continue;
            void** nm = (void**)((uint8_t*)nm_arr + 0x20);
            for (int32_t j = 0; j < out_len; j++) {
                void* src_mat = (om && j < mlen) ? om[j] : NULL;
                int is_cutout = 0;
                int use_shader = 1;
                if (rm && j < rm->mat_count) {
                    is_cutout = rm->mats[j].cutout;
                    use_shader = rm->mats[j].use_shader;
                    if (rm->mats[j].asset[0] && is_unity_obj_alive(ab) && g_m_ab_load_asset && g_t_material && s_string_new) {
                        void* as = s_string_new(rm->mats[j].asset);
                        if (as) {
                            void* la[2] = { as, g_t_material };
                            void* e4 = NULL;
                            void* loaded_m = s_runtime_invoke(g_m_ab_load_asset, ab, la, &e4);
                            if (!e4 && is_unity_obj_alive(loaded_m)) src_mat = loaded_m;
                        }
                    }
                }
                if (is_unity_obj_alive(src_mat)) {
                    nm[j] = clone_mat_android_ex(src_mat, is_cutout, use_shader, sh_ambient, sh_cutoff);
                } else {
                    if (g_mat_clone_log_count < 16) { g_mat_clone_log_count++; diag_log("MAT_CLONE", "dead src r='%s' j=%d mlen=%d", rname, (int)j, (int)mlen); }
                    nm[j] = src_mat;
                }
            }
            void* sa[1] = { nm_arr }; void* e4 = NULL;
            s_runtime_invoke(g_m_rend_set_shmats, r, sa, &e4);
        }
    }
    diag_log("MAT", "outfit=%d co=%p rlen=%d custom_mats=%d", outfit_idx, co, (int)rlen, g_custom_mat_count);
    if (co) __atomic_fetch_or(&g_skin_diag, 1u << 5, __ATOMIC_RELAXED);
}

static void* get_anim_bone_safe(void* anim, int32_t bone_id) {
    if (!is_unity_obj_alive(anim) || !g_m_anim_get_bone) return NULL;
    void* ba[1] = { &bone_id };
    void* exc = NULL;
    void* btf = s_runtime_invoke(g_m_anim_get_bone, anim, ba, &exc);
    if (exc || !is_unity_obj_alive(btf)) return NULL;
    return btf;
}

static void auto_match_custom_scale_to_cv(void* pl, void* cv, void* itf, void* cv_tf) {
    if (!is_unity_obj_alive(itf) || !is_unity_obj_alive(cv_tf) || !g_anim_is_human || !is_unity_obj_alive(g_custom_anim)) {
        return;
    }
    void* cv_anim_cmp = NULL;
    if (g_f_cv_anim && s_field_get && is_unity_obj_alive(cv)) {
        s_field_get(cv, g_f_cv_anim, &cv_anim_cmp);
        if (!is_unity_obj_alive(cv_anim_cmp)) cv_anim_cmp = NULL;
    }

    /* Resolve vanilla head & feet without touching saved originals */
    void* cv_head = get_anim_bone_safe(cv_anim_cmp, 10 /* Head */);
    if (!is_unity_obj_alive(cv_head) && g_f_pl_head_tf && is_unity_obj_alive(pl)) {
        if (g_has_orig_head_tf && g_orig_head_tf_pl == pl && is_unity_obj_alive(g_orig_head_tf_val)) {
            cv_head = g_orig_head_tf_val;
        } else if (s_field_get) {
            void* tmp = NULL;
            s_field_get(pl, g_f_pl_head_tf, &tmp);
            if (is_unity_obj_alive(tmp)) cv_head = tmp;
        }
    }
    if (!is_unity_obj_alive(cv_head)) cv_head = find_tf_by_name_ci(cv_tf, itf, "head", 0);

    void* cv_fl = get_anim_bone_safe(cv_anim_cmp, 5 /* LeftFoot */);
    void* cv_fr = get_anim_bone_safe(cv_anim_cmp, 6 /* RightFoot */);
    if (!is_unity_obj_alive(cv_fl)) cv_fl = find_tf_by_name_ci(cv_tf, itf, "footl", 0);
    if (!is_unity_obj_alive(cv_fr)) cv_fr = find_tf_by_name_ci(cv_tf, itf, "footr", 0);

    /* Resolve custom head & feet */
    void* cust_head = get_custom_human_bone(10 /* Head */);
    if (!is_unity_obj_alive(cust_head)) cust_head = find_tf_by_name_ci(itf, NULL, "head", 0);
    void* cust_fl = get_custom_human_bone(5 /* LeftFoot */);
    void* cust_fr = get_custom_human_bone(6 /* RightFoot */);
    if (!is_unity_obj_alive(cust_fl)) cust_fl = find_tf_by_name_ci(itf, NULL, "footl", 0);
    if (!is_unity_obj_alive(cust_fr)) cust_fr = find_tf_by_name_ci(itf, NULL, "footr", 0);

    float orig_hth = -1.0f;
    if (g_f_pl_height_to_head && is_unity_obj_alive(pl)) {
        if (g_has_orig_hth && g_orig_hth_pl == pl) {
            orig_hth = g_orig_height_to_head;
        } else if (s_field_get) {
            float tmp = -1.0f;
            s_field_get(pl, g_f_pl_height_to_head, &tmp);
            orig_hth = tmp;
        }
    }

    Vec3 cv_rp = {0}, cv_hp = {0}, cu_rp = {0}, cu_hp = {0};
    float cv_h = -1.0f, cust_h = -1.0f;
    if (is_unity_obj_alive(cv_head) && tf_get_vec3(g_m_tf_get_pos, cv_tf, &cv_rp) && tf_get_vec3(g_m_tf_get_pos, cv_head, &cv_hp)) {
        cv_h = cv_hp.y - cv_rp.y;
    }
    if (is_unity_obj_alive(cust_head) && tf_get_vec3(g_m_tf_get_pos, itf, &cu_rp) && tf_get_vec3(g_m_tf_get_pos, cust_head, &cu_hp)) {
        cust_h = cu_hp.y - cu_rp.y;
    }

    Vec3 p1 = {0}, p2 = {0};
    float cv_span = -1.0f, cust_span = -1.0f;
    if (is_unity_obj_alive(cv_head) && is_unity_obj_alive(cv_fl) && is_unity_obj_alive(cv_fr) &&
        tf_get_vec3(g_m_tf_get_pos, cv_fl, &p1) && tf_get_vec3(g_m_tf_get_pos, cv_fr, &p2)) {
        cv_span = cv_hp.y - fminf(p1.y, p2.y);
    }
    if (is_unity_obj_alive(cust_head) && is_unity_obj_alive(cust_fl) && is_unity_obj_alive(cust_fr) &&
        tf_get_vec3(g_m_tf_get_pos, cust_fl, &p1) && tf_get_vec3(g_m_tf_get_pos, cust_fr, &p2)) {
        cust_span = cu_hp.y - fminf(p1.y, p2.y);
    }

    float ratio = 1.0f;
    const char* src = "none";
    if (isfinite(cv_h) && isfinite(cust_h) && cv_h > 0.80f && cust_h > 0.45f) {
        ratio = cv_h / cust_h;
        src = "head_h";
    } else if (isfinite(cv_span) && isfinite(cust_span) && cv_span > 0.70f && cust_span > 0.45f) {
        ratio = cv_span / cust_span;
        src = "span";
    } else if (isfinite(orig_hth) && isfinite(cust_h) && orig_hth > 0.80f && cust_h > 0.45f) {
        ratio = orig_hth / cust_h;
        src = "orig_hth";
    }

    /* [PATCH:scale-auto-red-target] */
    float cv_hs = -1.0f, cust_hs = -1.0f;
    int e_cv = -1, e_cu = -1;
    if (g_m_anim_get_hscale && s_runtime_invoke) {
        if (is_unity_obj_alive(cv_anim_cmp)) {
            void* e = NULL;
            void* b = s_runtime_invoke(g_m_anim_get_hscale, cv_anim_cmp, NULL, &e);
            e_cv = e ? 1 : (b ? 0 : 2);
            if (!e && b) cv_hs = *(const float*)((const uint8_t*)b + 0x10);
        }
        if (is_unity_obj_alive(g_custom_anim)) {
            void* e = NULL;
            void* b = s_runtime_invoke(g_m_anim_get_hscale, g_custom_anim, NULL, &e);
            e_cu = e ? 1 : (b ? 0 : 2);
            if (!e && b) cust_hs = *(const float*)((const uint8_t*)b + 0x10);
        }
    }

    /* Standing rule: BRC animations, BMX frame/bars/saddle/pedals, and boards
     * target vanilla Red (~1.492m). Scale custom Humanoid rigs to match the
     * replaced character's height so hips, hands, and feet align to props. */
    float applied = 1.0f;
    int need_scale = (strcmp(src, "none") != 0 && isfinite(ratio) &&
                      ratio > 0.1f && fabsf(ratio - 1.0f) > 0.03f);
    if (need_scale) {
        float target = ratio;
        if (target < 0.70f) target = 0.70f;
        if (target > 1.65f) target = 1.65f;
        if (g_m_tf_set_lscale) {
            Vec3 sc = { target, target, target };
            void* sa[1] = { &sc };
            void* se = NULL;
            s_runtime_invoke(g_m_tf_set_lscale, itf, sa, &se);
            if (!se) {
                applied = target;
                if (g_m_anim_update && is_unity_obj_alive(g_custom_anim)) {
                    float dt = 0.0f;
                    void* ua[1] = { &dt };
                    void* ue = NULL;
                    s_runtime_invoke(g_m_anim_update, g_custom_anim, ua, &ue);
                }
            }
        }
    }
    diag_log("SCALE_AUTO", "src='%s' applied=%.3f ratio=%.3f cv_hs=%.3f cust_hs=%.3f hs_fn=%p cv_a=%p cu_a=%p e_cv=%d e_cu=%d cv_h=%.3f cust_h=%.3f cv_span=%.3f cust_span=%.3f orig_hth=%.3f",
             src, applied, ratio, cv_hs, cust_hs, g_m_anim_get_hscale, cv_anim_cmp, g_custom_anim, e_cv, e_cu, cv_h, cust_h, cv_span, cust_span, orig_hth);
}

static void setup_prefab_on_cv(void* pl, void* cv, void* inst, void* cv_tf, int32_t cv_layer, void* ab, const SkinManifest* man, int outfit_idx, void* sh_ambient, void* sh_cutoff, const char* active_rends) {
    void* itf = NULL;
    if (g_m_go_get_tf) {
        void* exc = NULL;
        itf = s_runtime_invoke(g_m_go_get_tf, inst, NULL, &exc);
        if (!exc && is_unity_obj_alive(itf)) {
            if (g_m_tf_set_parent) { uint8_t st = 0; void* pa[2] = { cv_tf, &st }; void* e2 = NULL; s_runtime_invoke(g_m_tf_set_parent, itf, pa, &e2); }
            Vec3 p0 = {0.0f, 0.0f, 0.0f};
            Quat q0 = {0.0f, 0.0f, 0.0f, 1.0f};
            if (g_m_tf_set_lpos) { void* a1[1] = { &p0 }; void* e2 = NULL; s_runtime_invoke(g_m_tf_set_lpos, itf, a1, &e2); }
            if (g_m_tf_set_lrot) { void* a1[1] = { &q0 }; void* e2 = NULL; s_runtime_invoke(g_m_tf_set_lrot, itf, a1, &e2); }
            /* Ensure root GameObject is active (without forcing inactive outfit children on!) and set layer recursively */
            if (g_m_go_set_active) { uint8_t on = 1; void* sa[1] = { &on }; void* e2 = NULL; s_runtime_invoke(g_m_go_set_active, inst, sa, &e2); }
            set_layer_recursive(itf, cv_layer, 0);
        }
    }

    /* Check if instantiated prefab has a Humanoid Animator */
    void* inst_anim = NULL;
    int is_human = 0;
    if (g_t_animator && g_m_go_get_comp) {
        void* aa[1] = { g_t_animator };
        void* ea = NULL;
        inst_anim = s_runtime_invoke(g_m_go_get_comp, inst, aa, &ea);
        if (ea || !is_unity_obj_alive(inst_anim)) inst_anim = NULL;
    }
    if (!inst_anim && g_t_animator && g_m_go_get_comps_children) {
        uint8_t inc = 1;
        void* aa[2] = { g_t_animator, &inc };
        void* ea = NULL;
        void* aarr = s_runtime_invoke(g_m_go_get_comps_children, inst, aa, &ea);
        if (!ea && aarr && *(const int32_t*)((const uint8_t*)aarr + 0x18) > 0) {
            inst_anim = ((void**)((uint8_t*)aarr + 0x20))[0];
        }
    }
    if (is_unity_obj_alive(inst_anim) && g_m_anim_get_is_human) {
        void* eh = NULL;
        void* hbox = s_runtime_invoke(g_m_anim_get_is_human, inst_anim, NULL, &eh);
        if (!eh && hbox && *(const uint8_t*)((const uint8_t*)hbox + 0x10) != 0) {
            is_human = 1;
        }
    }

    if (is_human) {
        if (g_m_comp_get_go && g_m_go_set_active) {
            void* eg = NULL;
            void* ago = s_runtime_invoke(g_m_comp_get_go, inst_anim, NULL, &eg);
            if (!eg && is_unity_obj_alive(ago)) {
                uint8_t on = 1; void* sa[1] = { &on }; void* e2 = NULL;
                s_runtime_invoke(g_m_go_set_active, ago, sa, &e2);
            }
        }
        if (g_m_behav_set_en) {
            uint8_t on = 1; void* sa[1] = { &on }; void* e2 = NULL;
            s_runtime_invoke(g_m_behav_set_en, inst_anim, sa, &e2);
        }
        if (g_m_anim_set_root_mot) {
            uint8_t off = 0; void* a1[1] = { &off }; void* e2 = NULL;
            s_runtime_invoke(g_m_anim_set_root_mot, inst_anim, a1, &e2);
        }
        if (g_m_anim_set_cull) {
            int32_t cm = 0; void* a1[1] = { &cm }; void* e2 = NULL;
            s_runtime_invoke(g_m_anim_set_cull, inst_anim, a1, &e2);
        }
        if (g_t_skinned_rend && g_m_go_get_comps_children && g_m_smr_set_offscr) {
            uint8_t inc = 1; void* a2[2] = { g_t_skinned_rend, &inc }; void* e2 = NULL;
            void* sarr = s_runtime_invoke(g_m_go_get_comps_children, inst, a2, &e2);
            if (!e2 && sarr) {
                int32_t slen = *(const int32_t*)((const uint8_t*)sarr + 0x18);
                void** sitems = (void**)((uint8_t*)sarr + 0x20);
                uint8_t on = 1; void* sa[1] = { &on };
                for (int32_t i = 0; i < slen; i++) {
                    if (is_unity_obj_alive(sitems[i])) {
                        void* e3 = NULL;
                        s_runtime_invoke(g_m_smr_set_offscr, sitems[i], sa, &e3);
                    }
                }
            }
        }
        if (s_gchandle_free && g_custom_anim_gc) { s_gchandle_free(g_custom_anim_gc); g_custom_anim_gc = 0; }
        g_custom_anim = inst_anim;
        g_custom_anim_gc = s_gchandle_new ? s_gchandle_new(inst_anim, 0) : 0;
        g_anim_is_human = 1;
        g_last_anim_ctrl = NULL;
        for (int i = 0; i < 8; i++) g_last_anim_state[i] = 0;
        __atomic_fetch_or(&g_skin_diag, 1u << 6, __ATOMIC_RELAXED);
    } else {
        /* Non-humanoid fallback: remap SkinnedMeshRenderer bones to cv bones */
        g_anim_is_human = 0;
        g_custom_anim = NULL;
        g_reparent_count = 0;
        if (g_t_skinned_rend && g_m_go_get_comps_children) {
            uint8_t inc = 1; void* a2[2] = { g_t_skinned_rend, &inc }; void* e2 = NULL;
            void* sarr = s_runtime_invoke(g_m_go_get_comps_children, inst, a2, &e2);
            if (!e2 && sarr) {
                int32_t slen = *(const int32_t*)((const uint8_t*)sarr + 0x18);
                void** sitems = (void**)((uint8_t*)sarr + 0x20);
                for (int32_t i = 0; i < slen; i++) remap_smr_bones(sitems[i], &g_bone_map_buf);
            }
        }
        if (g_m_tf_set_parent) {
            for (int i = 0; i < g_reparent_count; i++) {
                if (is_unity_obj_alive(g_reparents[i].child) && is_unity_obj_alive(g_reparents[i].new_parent)) {
                    uint8_t st = 1;
                    void* pa[2] = { g_reparents[i].new_parent, &st };
                    void* e2 = NULL;
                    s_runtime_invoke(g_m_tf_set_parent, g_reparents[i].child, pa, &e2);
                }
            }
        }
    }

    apply_outfit_and_mats_to_inst(inst, ab, man, outfit_idx, sh_ambient, sh_cutoff, active_rends);

    if (is_unity_obj_alive(itf)) {
        set_crash_step("setup_prefab_sync_anim");
        sync_custom_animator(pl, cv);
        set_crash_step("setup_prefab_watch_props");
        if (man && man->valid && man->has_can_blink && g_f_cv_can_blink && s_field_set && is_unity_obj_alive(cv)) {
            uint8_t cur_b = 0;
            if (s_field_get) s_field_get(cv, g_f_cv_can_blink, &cur_b);
            if (!g_has_orig_cv_blink || g_orig_blink_cv != cv) {
                g_orig_cv_blink = cur_b;
                g_orig_blink_cv = cv;
                g_has_orig_cv_blink = 1;
            }
            uint8_t nb = man->can_blink ? 1 : 0;
            s_field_set(cv, g_f_cv_can_blink, &nb);
        }
        auto_match_custom_scale_to_cv(pl, cv, itf, cv_tf);
        cache_custom_skate_offsets(pl, cv, itf, cv_tf);
        {
            float cv_hs = -1.0f, cust_hs = -1.0f;
            void* cv_anim_cmp = NULL;
            if (g_f_cv_anim && is_unity_obj_alive(cv)) s_field_get(cv, g_f_cv_anim, &cv_anim_cmp);
            if (g_m_anim_get_hscale && is_unity_obj_alive(cv_anim_cmp)) {
                void* e = NULL; void* b = s_runtime_invoke(g_m_anim_get_hscale, cv_anim_cmp, NULL, &e);
                if (!e && b) cv_hs = *(const float*)((const uint8_t*)b + 0x10);
            }
            if (g_m_anim_get_hscale && is_unity_obj_alive(g_custom_anim)) {
                void* e = NULL; void* b = s_runtime_invoke(g_m_anim_get_hscale, g_custom_anim, NULL, &e);
                if (!e && b) cust_hs = *(const float*)((const uint8_t*)b + 0x10);
            }
            Vec3 ils = {1.0f, 1.0f, 1.0f}, cls = {1.0f, 1.0f, 1.0f};
            if (is_unity_obj_alive(itf)) tf_get_vec3(g_m_tf_get_lscale, itf, &ils);
            if (is_unity_obj_alive(cv_tf)) tf_get_vec3(g_m_tf_get_lscale, cv_tf, &cls);
            float ratio = (cv_hs > 0.05f && cust_hs > 0.05f) ? (cust_hs / cv_hs) : -1.0f;
            diag_log("SCALE_CMP", "cv_hs=%.3f cust_hs=%.3f ratio=%.3f m_hs=%p rig_scale=%.2f inst_ls=(%.2f,%.2f,%.2f) cv_ls=(%.2f,%.2f,%.2f)",
                     cv_hs, cust_hs, ratio, g_m_anim_get_hscale, g_custom_rig_scale, ils.x, ils.y, ils.z, cls.x, cls.y, cls.z);
        }
        cache_cb_hands_and_anims(pl, cv, itf, cv_tf, man);
        apply_custom_skate_offsets_if_active();
        register_orig_prop_watch(cv, cv_tf, itf);
        static const char* const init_t[] = { "skateboard", "jetpack", "boostPos", "boostpackTrail", NULL };
        dump_key_props_once(cv_tf, 1, init_t);
    }
    set_crash_step("setup_prefab_done");
}

static void format_il2cpp_exc(void* exc, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    if (!exc) return;
    if (s_object_get_class && s_class_get_method && s_runtime_invoke) {
        void* ek = s_object_get_class(exc);
        void* ts = ek ? s_class_get_method(ek, "ToString", 0) : NULL;
        if (ts) {
            void* e2 = NULL;
            void* es = s_runtime_invoke(ts, exc, NULL, &e2);
            if (!e2 && es) {
                char buf[256];
                read_il2cpp_str_utf8(es, buf, sizeof(buf));
                int j = 0;
                for (int i = 0; buf[i] && j + 1 < cap; i++) {
                    char c = buf[i];
                    if (c == '\n' || c == '\r') { out[j++] = ' '; break; }
                    out[j++] = c;
                }
                out[j] = '\0';
            }
        }
    }
    if (!out[0]) snprintf(out, (size_t)cap, "exc=%p", exc);
}

static int cb_field_is_valuetype(void* field) {
    if (!field || !s_field_get_type || !s_class_from_type || !s_class_is_valuetype) return 0;
    void* ft = s_field_get_type(field);
    if (!ft) return 0;
    void* fk = s_class_from_type(ft);
    if (!fk) return 0;
    return s_class_is_valuetype(fk) ? 1 : 0;
}

static void* cb_get_ref_field(void* obj, void* field) {
    if (!obj || !field || !s_field_get || cb_field_is_valuetype(field)) return NULL;
    void* out = NULL;
    s_field_get(obj, field, &out);
    return out;
}

static void* cb_find_first_active_smr(void* root_go) {
    if (!is_unity_obj_alive(root_go) || !g_t_skinned_rend || !g_m_go_get_comps_children) return NULL;
    uint8_t inc = 0;
    void* a[2] = { g_t_skinned_rend, &inc };
    void* exc = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, root_go, a, &exc);
    if (exc || !arr) return NULL;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    void** items = (void**)((uint8_t*)arr + 0x20);
    void* first_alive = NULL;
    for (int32_t i = 0; i < len; i++) {
        void* r = items[i];
        if (!is_unity_obj_alive(r)) continue;
        if (!first_alive) first_alive = r;
        if (g_m_rend_get_en) {
            void* ee = NULL;
            void* eb = s_runtime_invoke(g_m_rend_get_en, r, NULL, &ee);
            if (!ee && eb && *(const uint8_t*)((const uint8_t*)eb + 0x10) != 0) return r;
        } else {
            return r;
        }
    }
    return first_alive;
}

static void* cb_find_tf_direct_child(void* parent_tf, const char* target) {
    if (!is_unity_obj_alive(parent_tf) || !g_m_tf_child_cnt || !g_m_tf_get_child || !g_m_uobj_get_name || !target) return NULL;
    void* ec = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, parent_tf, NULL, &ec);
    if (ec || !cbox) return NULL;
    int32_t cc = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    for (int32_t i = 0; i < cc; i++) {
        void* ca[1] = { &i };
        void* e2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, parent_tf, ca, &e2);
        if (e2 || !is_unity_obj_alive(ch)) continue;
        char nm[64];
        get_obj_name_safe(ch, nm, sizeof(nm));
        if (strcasecmp(nm, target) == 0) return ch;
    }
    return NULL;
}

static void* cb_get_go_tf(void* obj) {
    if (!is_unity_obj_alive(obj)) return NULL;
    if (g_k_gameobject && g_m_go_get_tf && is_obj_instance_of(obj, g_k_gameobject)) {
        void* e = NULL;
        void* tf = s_runtime_invoke(g_m_go_get_tf, obj, NULL, &e);
        return (!e && is_unity_obj_alive(tf)) ? tf : NULL;
    }
    if (g_k_component && g_m_comp_get_tf && is_obj_instance_of(obj, g_k_component)) {
        void* e = NULL;
        void* tf = s_runtime_invoke(g_m_comp_get_tf, obj, NULL, &e);
        return (!e && is_unity_obj_alive(tf)) ? tf : NULL;
    }
    return NULL;
}

static void* cb_find_tf_substr_ci(void* root_tf, const char* must, const char* deny, int depth) {
    if (!is_unity_obj_alive(root_tf) || !must || depth > 10 || !g_m_tf_child_cnt || !g_m_tf_get_child) return NULL;
    void* ec = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, root_tf, NULL, &ec);
    if (ec || !cbox) return NULL;
    int32_t cc = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    for (int32_t i = 0; i < cc; i++) {
        void* ca[1] = { &i }; void* e2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, root_tf, ca, &e2);
        if (e2 || !is_unity_obj_alive(ch)) continue;
        char nm[96]; nm[0] = '\0';
        get_obj_name_safe(ch, nm, sizeof(nm));
        if (str_contains_ci(nm, must) && (!deny || !str_contains_ci(nm, deny))) return ch;
        void* sub = cb_find_tf_substr_ci(ch, must, deny, depth + 1);
        if (sub) return sub;
    }
    return NULL;
}

typedef struct { Vec3 center; Vec3 extents; } UnityBounds;

static uint64_t cb_mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)(ts.tv_nsec / 1000000l);
}

/* [PATCH:skate-mesh-bounds+model-lift+spec-skate] */
static int g_cb_skate_bounds_logged[2] = { 0, 0 };
static float g_cb_model_skate_lift = 0.0f;
static int g_cb_model_skate_lift_applied = 0;
static int g_cb_skate_lift_have_bounds = 0;
static float g_cb_skate_lift_measured_lfh = 99.0f;
static float g_cb_skate_lift_prev_lfh[2] = { -99.0f, -99.0f };
static int g_cb_skate_lift_calm = 0;
static int g_cb_skate_lift_updates = 0;
static int g_cb_skate_lift_chk_frames = 0;
static int g_cb_skate_lift_chk_logged = 0;
static int g_cb_skate_mesh_logged[2] = { 0, 0 };
static int g_cb_skate_rechk_done = 0;
/* [PATCH:board-pos-multi-anim] */
static int g_cb_board_pos_cnt = 0;
static int32_t g_cb_board_pos_ms[6] = { -1, -1, -1, -1, -1, -1 };
static int32_t g_cb_board_pos_anims[6] = { 0, 0, 0, 0, 0, 0 };
static uint64_t g_cb_board_pos_last_ms = 0;

static int cb_go_try_mesh_verts_y(void* go, float* out_min_y, float* out_max_y,
                                int log_side, float w_cy, float w_ey) {
    int do_log = (log_side >= 0 && log_side < 2 && !g_cb_skate_mesh_logged[log_side]);
    if (do_log) g_cb_skate_mesh_logged[log_side] = 1;
    if (!is_unity_obj_alive(go) || !g_t_mesh_filter || !g_m_go_get_comps_children ||
        !g_m_mf_get_shmesh || !g_m_comp_get_tf || !g_m_tf_get_pos || !g_m_tf_get_rot) {
        if (do_log) diag_log("SKATE_MESH", "%s syms_missing", log_side == 0 ? "L" : "R");
        return 0;
    }
    uint8_t inc = 1;
    void* a[2] = { g_t_mesh_filter, &inc };
    void* e = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, go, a, &e);
    if (e || !arr) return 0;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    if (len <= 0) return 0;
    void** items = (void**)((uint8_t*)arr + 0x20);
    int found = 0;
    float gmin = 0.0f, gmax = 0.0f;
    int32_t tot_v = 0;
    int any_read = 0;
    float lb_cy = 0.0f, lb_ey = 0.0f;
    Vec3 lb_c = { 0.0f, 0.0f, 0.0f }, lb_e = { 0.0f, 0.0f, 0.0f };
    for (int32_t i = 0; i < len; i++) {
        void* mf = items[i];
        if (!is_unity_obj_alive(mf)) continue;
        void* em = NULL;
        void* mesh = s_runtime_invoke(g_m_mf_get_shmesh, mf, NULL, &em);
        if (em || !is_unity_obj_alive(mesh)) continue;
        if (g_m_mesh_get_bounds) {
            void* ebb = NULL;
            void* bb = s_runtime_invoke(g_m_mesh_get_bounds, mesh, NULL, &ebb);
            if (!ebb && bb) {
                UnityBounds lbd;
                memcpy(&lbd, (const uint8_t*)bb + 0x10, sizeof(lbd));
                lb_c = lbd.center;
                lb_e = lbd.extents;
                lb_cy = lbd.center.y;
                lb_ey = lbd.extents.y;
            }
        }
        int readable = 0;
        if (g_m_mesh_get_readable) {
            void* er = NULL;
            void* rb = s_runtime_invoke(g_m_mesh_get_readable, mesh, NULL, &er);
            if (!er && rb) readable = *(const uint8_t*)((const uint8_t*)rb + 0x10) ? 1 : 0;
        }
        if (!readable || !g_m_mesh_get_verts) continue;
        any_read = 1;
        void* ev = NULL;
        void* varr = s_runtime_invoke(g_m_mesh_get_verts, mesh, NULL, &ev);
        if (ev || !varr) continue;
        int32_t vlen = *(const int32_t*)((const uint8_t*)varr + 0x18);
        if (vlen <= 0 || vlen > 20000) continue;
        void* et = NULL;
        void* mtf = s_runtime_invoke(g_m_comp_get_tf, mf, NULL, &et);
        if (et || !is_unity_obj_alive(mtf)) continue;
        Vec3 wpos = { 0.0f, 0.0f, 0.0f }, ws = { 1.0f, 1.0f, 1.0f };
        Quat wrot = { 0.0f, 0.0f, 0.0f, 1.0f };
        if (!tf_get_vec3(g_m_tf_get_pos, mtf, &wpos) || !tf_get_quat(g_m_tf_get_rot, mtf, &wrot)) continue;
        if (g_m_tf_get_lossy_scale) tf_get_vec3(g_m_tf_get_lossy_scale, mtf, &ws);
        const Vec3* vs = (const Vec3*)((const uint8_t*)varr + 0x20);
        for (int32_t vi = 0; vi < vlen; vi++) {
            Vec3 v = vs[vi];
            if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z)) continue;
            Vec3 sv = { v.x * ws.x, v.y * ws.y, v.z * ws.z };
            Vec3 wv = vec3_add(wpos, quat_rotate_vec3(wrot, sv));
            if (!isfinite(wv.y)) continue;
            if (!found || wv.y < gmin) gmin = wv.y;
            if (!found || wv.y > gmax) gmax = wv.y;
            found = 1;
        }
        tot_v += vlen;
    }
    if (do_log) {
        diag_log("SKATE_MESH", "%s mf=%d read=%d verts=%d ok=%d lb=(%.3f,%.3f) lb_c=(%.3f,%.3f,%.3f) lb_e=(%.3f,%.3f,%.3f) wb=(%.3f,%.3f) vy=(%.3f,%.3f)",
                 log_side == 0 ? "L" : "R", (int)len, any_read, (int)tot_v, found,
                 lb_cy, lb_ey, lb_c.x, lb_c.y, lb_c.z, lb_e.x, lb_e.y, lb_e.z, w_cy, w_ey, gmin, gmax);
    }
    if (found && (gmax - gmin) > 0.04f && (gmax - gmin) < 0.70f) {
        if (out_min_y) *out_min_y = gmin;
        if (out_max_y) *out_max_y = gmax;
        return 1;
    }
    return 0;
}

/* [PATCH:skate-mesh-obb] Project the 8 corners of MeshFilter.sharedMesh.bounds
 * into world space (no world-AABB tilt inflation, works on non-readable meshes). */
static int cb_go_try_mesh_bounds_obb_y(void* go, float* out_min_y, float* out_max_y, int log_side) {
    if (!is_unity_obj_alive(go) || !g_t_mesh_filter || !g_m_go_get_comps_children ||
        !g_m_mf_get_shmesh || !g_m_mesh_get_bounds || !g_m_comp_get_tf ||
        !g_m_tf_get_pos || !g_m_tf_get_rot) return 0;
    uint8_t inc = 1;
    void* a[2] = { g_t_mesh_filter, &inc };
    void* e = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, go, a, &e);
    if (e || !arr) return 0;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    if (len <= 0) return 0;
    void** items = (void**)((uint8_t*)arr + 0x20);
    int found = 0;
    float gmin = 0.0f, gmax = 0.0f;
    for (int32_t i = 0; i < len; i++) {
        void* mf = items[i];
        if (!is_unity_obj_alive(mf)) continue;
        void* em = NULL;
        void* mesh = s_runtime_invoke(g_m_mf_get_shmesh, mf, NULL, &em);
        if (em || !is_unity_obj_alive(mesh)) continue;
        void* ebb = NULL;
        void* bb = s_runtime_invoke(g_m_mesh_get_bounds, mesh, NULL, &ebb);
        if (ebb || !bb) continue;
        UnityBounds lbd;
        memcpy(&lbd, (const uint8_t*)bb + 0x10, sizeof(lbd));
        if (!isfinite(lbd.center.x) || !isfinite(lbd.center.y) || !isfinite(lbd.center.z) ||
            !isfinite(lbd.extents.x) || !isfinite(lbd.extents.y) || !isfinite(lbd.extents.z)) continue;
        if (fabsf(lbd.extents.x) < 1e-4f && fabsf(lbd.extents.y) < 1e-4f && fabsf(lbd.extents.z) < 1e-4f) continue;
        void* et = NULL;
        void* mtf = s_runtime_invoke(g_m_comp_get_tf, mf, NULL, &et);
        if (et || !is_unity_obj_alive(mtf)) continue;
        Vec3 wpos = { 0.0f, 0.0f, 0.0f }, ws = { 1.0f, 1.0f, 1.0f };
        Quat wrot = { 0.0f, 0.0f, 0.0f, 1.0f };
        if (!tf_get_vec3(g_m_tf_get_pos, mtf, &wpos) || !tf_get_quat(g_m_tf_get_rot, mtf, &wrot)) continue;
        if (g_m_tf_get_lossy_scale) tf_get_vec3(g_m_tf_get_lossy_scale, mtf, &ws);
        for (int ci = 0; ci < 8; ci++) {
            float sx = (ci & 1) ? lbd.extents.x : -lbd.extents.x;
            float sy = (ci & 2) ? lbd.extents.y : -lbd.extents.y;
            float sz = (ci & 4) ? lbd.extents.z : -lbd.extents.z;
            Vec3 lc = { (lbd.center.x + sx) * ws.x, (lbd.center.y + sy) * ws.y, (lbd.center.z + sz) * ws.z };
            Vec3 wv = vec3_add(wpos, quat_rotate_vec3(wrot, lc));
            if (!isfinite(wv.y)) continue;
            if (!found || wv.y < gmin) gmin = wv.y;
            if (!found || wv.y > gmax) gmax = wv.y;
            found = 1;
        }
    }
    if (log_side >= 0 && log_side < 2) {
        diag_log("SKATE_OBB", "%s ok=%d min=%.3f max=%.3f h=%.3f",
                 log_side == 0 ? "L" : "R", found, gmin, gmax, found ? (gmax - gmin) : 0.0f);
    }
    if (found && (gmax - gmin) > 0.04f && (gmax - gmin) < 0.70f) {
        if (out_min_y) *out_min_y = gmin;
        if (out_max_y) *out_max_y = gmax;
        return 1;
    }
    return 0;
}

static int cb_go_get_min_max_y(void* go, float* out_min_y, float* out_max_y,
                               int log_side, const char** out_src) {
    if (out_src) *out_src = "none";
    if (!is_unity_obj_alive(go) || !g_t_renderer || !g_m_go_get_comps_children || !g_m_rend_get_bounds) return 0;
    uint8_t inc = 1;
    void* a[2] = { g_t_renderer, &inc };
    void* e = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, go, a, &e);
    if (e || !arr) return 0;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    if (len <= 0) return 0;
    void** items = (void**)((uint8_t*)arr + 0x20);
    int do_log = (log_side >= 0 && log_side < 2 && !g_cb_skate_bounds_logged[log_side]);
    if (do_log) g_cb_skate_bounds_logged[log_side] = 1;
    int has_mesh_cls = (g_k_mesh_rend || g_k_smr) ? 1 : 0;
    int found_en = 0, found_any = 0, used_cy_clamp = 0;
    float en_min = 0.0f, en_max = 0.0f;
    float any_min = 0.0f, any_max = 0.0f;
    float first_cy = 0.0f, first_ey = 0.0f;
    float avg_ws = 1.0f;
    void* go_tf = cb_get_go_tf(go);
    if (is_unity_obj_alive(go_tf) && g_m_tf_get_lossy_scale) {
        Vec3 ws = { 1.0f, 1.0f, 1.0f };
        if (tf_get_vec3(g_m_tf_get_lossy_scale, go_tf, &ws)) {
            float m = (fabsf(ws.x) + fabsf(ws.y) + fabsf(ws.z)) * (1.0f / 3.0f);
            if (isfinite(m) && m > 0.5f && m < 2.0f) avg_ws = m;
        }
    }
    const float real_ey_thresh = 0.135f * avg_ws;
    const float real_ey_cap    = 0.088f * avg_ws;
    for (int32_t i = 0; i < len; i++) {
        void* r = items[i];
        if (!is_unity_obj_alive(r)) continue;
        int is_vfx = is_vfx_renderer(r);
        int is_mesh = !has_mesh_cls ||
                      (g_k_mesh_rend && is_obj_instance_of(r, g_k_mesh_rend)) ||
                      (g_k_smr && is_obj_instance_of(r, g_k_smr));
        int is_en = 1;
        if (g_m_rend_get_en) {
            void* ee = NULL;
            void* enb = s_runtime_invoke(g_m_rend_get_en, r, NULL, &ee);
            if (!ee && enb) is_en = *(const uint8_t*)((const uint8_t*)enb + 0x10) ? 1 : 0;
        }
        void* eb = NULL;
        void* bb = s_runtime_invoke(g_m_rend_get_bounds, r, NULL, &eb);
        UnityBounds bd;
        memset(&bd, 0, sizeof(bd));
        int ok_b = 0;
        if (!eb && bb) {
            memcpy(&bd, (const uint8_t*)bb + 0x10, sizeof(bd));
            if (isfinite(bd.center.y) && isfinite(bd.extents.y) &&
                isfinite(bd.extents.x) && isfinite(bd.extents.z) &&
                !(bd.extents.x < 1e-4f && bd.extents.y < 1e-4f && bd.extents.z < 1e-4f)) {
                ok_b = 1;
            }
        }
        float raw_ey = fabsf(bd.extents.y);
        float eff_ey = raw_ey;
        int clamped = 0;
        if (ok_b && !is_vfx && is_mesh && raw_ey > real_ey_thresh) {
            eff_ey = real_ey_cap;
            clamped = 1;
        }
        float lo = ok_b ? (bd.center.y - eff_ey) : 0.0f;
        float hi = ok_b ? (bd.center.y + eff_ey) : 0.0f;
        if (do_log && i < 8) {
            char rn[64] = "?", rc[32] = "?";
            get_obj_name_safe(r, rn, sizeof(rn));
            get_obj_class_name_safe(r, rc, sizeof(rc));
            diag_log("SKATE_BOUNDS", "%s [%d] '%s' (%s) en=%d vfx=%d mesh=%d ok=%d cy=%.3f ey=%.3f eff=%.3f cl=%d lo=%.3f hi=%.3f",
                     log_side == 0 ? "L" : "R", (int)i, rn, rc, is_en, is_vfx, is_mesh, ok_b,
                     bd.center.y, raw_ey, eff_ey, clamped, lo, hi);
        }
        if (is_vfx || !is_mesh || !ok_b) continue;
        if (!found_any) { first_cy = bd.center.y; first_ey = raw_ey; }
        if (clamped) used_cy_clamp = 1;
        if (!found_any || lo < any_min) any_min = lo;
        if (!found_any || hi > any_max) any_max = hi;
        found_any = 1;
        if (is_en) {
            if (!found_en || lo < en_min) en_min = lo;
            if (!found_en || hi > en_max) en_max = hi;
            found_en = 1;
        }
    }
    /* Prefer exact transformed mesh vertices when readable, then 8-corner OBB (zero AABB inflation) */
    float vmin = 0.0f, vmax = 0.0f;
    if (cb_go_try_mesh_verts_y(go, &vmin, &vmax, log_side, first_cy, first_ey)) {
        if (out_min_y) *out_min_y = vmin;
        if (out_max_y) *out_max_y = vmax;
        if (out_src) *out_src = "verts";
        return 1;
    }
    if (cb_go_try_mesh_bounds_obb_y(go, &vmin, &vmax, do_log ? log_side : -1)) {
        if (out_min_y) *out_min_y = vmin;
        if (out_max_y) *out_max_y = vmax;
        if (out_src) *out_src = "obb";
        return 1;
    }
    if (found_en) {
        if (out_min_y) *out_min_y = en_min;
        if (out_max_y) *out_max_y = en_max;
        if (out_src) *out_src = used_cy_clamp ? "bounds_cy" : "bounds";
        return 1;
    }
    if (found_any) {
        if (out_min_y) *out_min_y = any_min;
        if (out_max_y) *out_max_y = any_max;
        if (out_src) *out_src = used_cy_clamp ? "bounds_cy" : "bounds";
        return 1;
    }
    return 0;
}

static int g_cb_orig_skate_ok[2] = { 0, 0 };
static Quat g_cb_orig_skate_rel_q[2] = { {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f} };
static Quat g_cb_orig_skate_basis_q[2] = { {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f} };
static Vec3 g_cb_orig_skate_ws[2] = { {1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f} };
static float g_cb_orig_skate_fh[2] = { 0.0f, 0.0f };
static void* cb_obj_to_go(void* obj);
static int g_cb_orig_skate_has_lpos[2] = { 0, 0 };
static Vec3 g_cb_orig_skate_d_cv[2] = { {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f} };
static int g_cb_orig_skate_sampled = 0;
static int g_cb_orig_skate_bot_ok[2] = { 0, 0 };
static float g_cb_orig_skate_sink[2] = { 0.0f, 0.0f };
static float g_cb_orig_skate_drop[2] = { 0.0f, 0.0f };
static int g_cb_skate_fb_applied[2] = { 0, 0 };
static void* g_cb_skate_fb_tf[2] = { NULL, NULL };
static Quat g_cb_skate_fb_q[2] = { {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f} };
static int g_cb_skate_fb_lsc_ok[2] = { 0, 0 };
static Vec3 g_cb_skate_fb_lsc[2] = { {1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f} };
static int g_cb_skate_fb_lpos_init[2] = { 0, 0 };
static int g_cb_skate_fb_lpos_ok[2] = { 0, 0 };
static Vec3 g_cb_skate_fb_lpos[2] = { {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f} };
static int g_cb_skate_fb_frames[2] = { 0, 0 };
static int g_cb_skate_fb_logged[2] = { 0, 0 };
static int g_cb_skate_fb_lift_logged[2] = { 0, 0 };
static int g_cb_bmx_elbow_logged[2] = { 0, 0 };
static void* g_cb_bmx_bars_tf = NULL;
static int g_cb_bmx_state_logs = 0;
static uint64_t g_cb_bmx_last_log_ms = 0;
/* [PATCH:bmx-board-vanilla-scale] */
static int g_cb_bmx_scale_applied = 0;
static int g_cb_bmx_scale_logged = 0;
static int g_cb_bmx_cache_ok = 0;
static void* g_cb_bmx_bone_tfs[7] = { NULL, NULL, NULL, NULL, NULL, NULL, NULL };
static void* g_cb_bmx_clone_tfs[7] = { NULL, NULL, NULL, NULL, NULL, NULL, NULL };
static uint8_t g_cb_bmx_is_root[7] = { 0, 0, 0, 0, 0, 0, 0 };
static int g_cb_bmx_prev_lp_ok[7] = { 0, 0, 0, 0, 0, 0, 0 };
static Vec3 g_cb_bmx_prev_lp[7];
static Vec3 g_cb_bmx_last_raw_lp[7];

static void cb_sample_orig_inline_skate_basis(void) {
    for (int i = 0; i < 2; i++) {
        g_cb_orig_skate_ok[i] = 0;
        g_cb_orig_skate_rel_q[i] = (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
        g_cb_orig_skate_basis_q[i] = (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
        g_cb_orig_skate_ws[i] = (Vec3){ 1.0f, 1.0f, 1.0f };
        g_cb_orig_skate_fh[i] = 0.0f;
        g_cb_orig_skate_has_lpos[i] = 0;
        g_cb_orig_skate_d_cv[i] = (Vec3){ 0.0f, 0.0f, 0.0f };
        g_cb_orig_skate_bot_ok[i] = 0;
        g_cb_orig_skate_sink[i] = 0.0f;
        g_cb_orig_skate_drop[i] = 0.0f;
    }
    g_cb_orig_skate_sampled = 1;
    if (!is_unity_obj_alive(g_cb_orig_cv)) return;
    void* o_cv_tf = cb_get_go_tf(g_cb_orig_cv);
    Quat o_cv_q = { 0.0f, 0.0f, 0.0f, 1.0f };
    Vec3 o_cv_p = { 0.0f, 0.0f, 0.0f };
    if (!is_unity_obj_alive(o_cv_tf) || !tf_get_quat(g_m_tf_get_rot, o_cv_tf, &o_cv_q)) return;
    tf_get_vec3(g_m_tf_get_pos, o_cv_tf, &o_cv_p);
    Quat inv_o_cv = cb_quat_conj(o_cv_q);
    void* o_anim = cb_get_ref_field(g_cb_orig_cv, g_f_cv_anim);
    static const int32_t foot_ids[2] = { 5 /* LeftFoot */, 6 /* RightFoot */ };
    static const int32_t toe_ids[2]  = { 19 /* LeftToes */, 20 /* RightToes */ };
    static const char* s_names[2] = { "skateleft", "skateright" };
    static const char* side_nm[2] = { "L", "R" };
    for (int i = 0; i < 2; i++) {
        void* o_foot = cb_get_ref_field(g_cb_orig_cv, i == 0 ? g_f_cv_footl : g_f_cv_footr);
        if (!is_unity_obj_alive(o_foot)) o_foot = get_anim_bone_safe(o_anim, foot_ids[i]);
        void* o_toe = get_anim_bone_safe(o_anim, toe_ids[i]);
        if (!is_unity_obj_alive(o_toe) && is_unity_obj_alive(o_foot)) {
            o_toe = cb_find_tf_substr_ci(o_foot, "toe", NULL, 0);
        }
        if (!is_unity_obj_alive(o_foot) || !is_unity_obj_alive(o_toe)) {
            diag_log("SKATE_ORIG", "%s missing foot=%p toe=%p", side_nm[i], o_foot, o_toe);
            continue;
        }
        void* o_skate = cb_find_tf_substr_ci(o_foot, s_names[i], NULL, 0);
        Vec3 o_fw, o_tw;
        Quat o_fq, o_sq;
        Vec3 o_lp = { 0.0f, 0.0f, 0.0f }, o_ws = { 1.0f, 1.0f, 1.0f };
        if (!tf_get_vec3(g_m_tf_get_pos, o_foot, &o_fw) ||
            !tf_get_vec3(g_m_tf_get_pos, o_toe, &o_tw) ||
            !tf_get_quat(g_m_tf_get_rot, o_foot, &o_fq)) continue;
        if (is_unity_obj_alive(o_skate) && tf_get_quat(g_m_tf_get_rot, o_skate, &o_sq)) {
            tf_get_vec3(g_m_tf_get_lpos, o_skate, &o_lp);
            Vec3 tws = { 1.0f, 1.0f, 1.0f };
            if (tf_get_vec3(g_m_tf_get_lossy_scale, o_skate, &tws)) {
                if (isfinite(tws.x) && fabsf(tws.x) > 0.2f && fabsf(tws.x) < 4.0f &&
                    isfinite(tws.y) && fabsf(tws.y) > 0.2f && fabsf(tws.y) < 4.0f &&
                    isfinite(tws.z) && fabsf(tws.z) > 0.2f && fabsf(tws.z) < 4.0f) {
                    o_ws = (Vec3){ fabsf(tws.x), fabsf(tws.y), fabsf(tws.z) };
                }
            }
            Vec3 o_sw = o_fw;
            if (tf_get_vec3(g_m_tf_get_pos, o_skate, &o_sw)) {
                Vec3 o_d_sk = quat_rotate_vec3(inv_o_cv, vec3_sub(o_sw, o_fw));
                if (isfinite(o_d_sk.x) && isfinite(o_d_sk.y) && isfinite(o_d_sk.z) &&
                    vec3_len(o_d_sk) > 0.002f && vec3_len(o_d_sk) < 0.35f) {
                    g_cb_orig_skate_has_lpos[i] = 1;
                    g_cb_orig_skate_d_cv[i] = o_d_sk;
                }
            }
        } else {
            o_sq = o_fq;
        }
        Vec3 o_d_cv = quat_rotate_vec3(inv_o_cv, vec3_sub(o_tw, o_fw));
        Quat o_basis = { 0.0f, 0.0f, 0.0f, 1.0f };
        if (!cb_make_foot_basis(o_d_cv, 0.85f, &o_basis)) {
            diag_log("SKATE_ORIG", "%s degenerate d_cv=(%.3f,%.3f,%.3f)", side_nm[i], o_d_cv.x, o_d_cv.y, o_d_cv.z);
            continue;
        }
        Quat o_sk_cv = quat_mul(inv_o_cv, o_sq);
        g_cb_orig_skate_basis_q[i] = o_basis;
        g_cb_orig_skate_ws[i] = o_ws;
        g_cb_orig_skate_fh[i] = o_fw.y - o_cv_p.y;
        g_cb_orig_skate_rel_q[i] = quat_mul(cb_quat_conj(o_basis), o_sk_cv);
        const char* osrc = "none";
        if (is_unity_obj_alive(o_skate)) {
            void* o_sgo = cb_obj_to_go(o_skate);
            float omin = 0.0f, omax = 0.0f;
            if (is_unity_obj_alive(o_sgo) && cb_go_get_min_max_y(o_sgo, &omin, &omax, -1, &osrc) &&
                (omax - omin) > 0.04f && (omax - omin) < 0.70f) {
                float osink = o_cv_p.y - omin;
                float odrop = o_fw.y - omin;
                g_cb_orig_skate_sink[i] = osink;
                g_cb_orig_skate_drop[i] = odrop;
                if (isfinite(osink) && osink > -0.10f && osink < 0.22f &&
                    (o_fw.y - o_cv_p.y) > 0.05f && (o_fw.y - o_cv_p.y) < 0.25f) {
                    g_cb_orig_skate_bot_ok[i] = 1;
                }
            }
        }
        g_cb_orig_skate_ok[i] = 1;
        char fn[48] = "?", tn[48] = "?";
        get_obj_name_safe(o_foot, fn, sizeof(fn));
        get_obj_name_safe(o_toe, tn, sizeof(tn));
        diag_log("SKATE_ORIG", "%s ok foot='%s' toe='%s' skate=%p d_cv=(%.3f,%.3f,%.3f) rel_q=(%.3f,%.3f,%.3f,%.3f) o_lpos=(%.3f,%.3f,%.3f) o_ws=(%.2f,%.2f,%.2f) o_fh=%.3f bot_ok=%d o_src=%s o_sink=%.3f o_drop=%.3f",
                 side_nm[i], fn, tn, o_skate, o_d_cv.x, o_d_cv.y, o_d_cv.z,
                 g_cb_orig_skate_rel_q[i].x, g_cb_orig_skate_rel_q[i].y,
                 g_cb_orig_skate_rel_q[i].z, g_cb_orig_skate_rel_q[i].w,
                 o_lp.x, o_lp.y, o_lp.z, o_ws.x, o_ws.y, o_ws.z, o_fw.y - o_cv_p.y,
                 g_cb_orig_skate_bot_ok[i], osrc, g_cb_orig_skate_sink[i], g_cb_orig_skate_drop[i]);
    }
}

/* [PATCH:orig-props-diag] Log vanilla Red BMX & skateboard transforms before deactivating orig_cv_go. */
static void cb_sample_orig_props_diag(void* orig_cv) {
    if (!is_unity_obj_alive(orig_cv) || !g_f_cv_move_style_props) return;
    void* o_cv_tf = cb_get_go_tf(orig_cv);
    if (!is_unity_obj_alive(o_cv_tf)) return;
    Vec3 o_cv_p = { 0.0f, 0.0f, 0.0f };
    Quat o_cv_q = { 0.0f, 0.0f, 0.0f, 1.0f };
    if (!tf_get_vec3(g_m_tf_get_pos, o_cv_tf, &o_cv_p) || !tf_get_quat(g_m_tf_get_rot, o_cv_tf, &o_cv_q)) return;
    Quat inv_o_cv = cb_quat_conj(o_cv_q);
    void* o_anim = cb_get_ref_field(orig_cv, g_f_cv_anim);
    void* o_hips = get_anim_bone_safe(o_anim, 0 /* Hips */);
    Vec3 o_hd = { 0.0f, 0.0f, 0.0f };
    int have_h = 0;
    if (is_unity_obj_alive(o_hips)) {
        Vec3 hp = { 0.0f, 0.0f, 0.0f };
        if (tf_get_vec3(g_m_tf_get_pos, o_hips, &hp)) {
            o_hd = quat_rotate_vec3(inv_o_cv, vec3_sub(hp, o_cv_p));
            have_h = 1;
        }
    }
    void* msp = cb_get_ref_field(orig_cv, g_f_cv_move_style_props);
    if (!is_obj_alive(msp) || !s_object_get_class || !s_class_get_field) return;
    void* mk = s_object_get_class(msp);
    static const char* const k_bmx_orig[7] = {
        "bmxFrame", "bmxHandlebars", "bmxWheelF", "bmxWheelR",
        "bmxGear", "bmxPedalL", "bmxPedalR"
    };
    for (int i = 0; i < 7; i++) {
        void* f = s_class_get_field(mk, k_bmx_orig[i]);
        void* tf = f ? cb_get_go_tf(cb_get_ref_field(msp, f)) : NULL;
        if (!is_unity_obj_alive(tf)) continue;
        Vec3 lp = { 0 }, wp = { 0 };
        Quat lr = { 0, 0, 0, 1 };
        tf_get_vec3(g_m_tf_get_lpos, tf, &lp);
        tf_get_quat(g_m_tf_get_lrot, tf, &lr);
        tf_get_vec3(g_m_tf_get_pos, tf, &wp);
        Vec3 dc = quat_rotate_vec3(inv_o_cv, vec3_sub(wp, o_cv_p));
        diag_log("BMX_ORIG", "%s lpos=(%.3f,%.3f,%.3f) lrot=(%.3f,%.3f,%.3f,%.3f) d_cv=(%.3f,%.3f,%.3f) o_hips=(%d:%.3f,%.3f,%.3f)",
                 k_bmx_orig[i], lp.x, lp.y, lp.z, lr.x, lr.y, lr.z, lr.w, dc.x, dc.y, dc.z,
                 have_h, o_hd.x, o_hd.y, o_hd.z);
    }
    static const char* const k_brd_orig[2] = { "skateboard", "specialSkateBoard" };
    for (int i = 0; i < 2; i++) {
        void* f = s_class_get_field(mk, k_brd_orig[i]);
        if (!f && i == 1) f = s_class_get_field(mk, "specialSkateboard");
        void* tf = f ? cb_get_go_tf(cb_get_ref_field(msp, f)) : NULL;
        if (!is_unity_obj_alive(tf)) continue;
        Vec3 lp = { 0 }, ls = { 1, 1, 1 }, wp = { 0 };
        Quat lr = { 0, 0, 0, 1 };
        tf_get_vec3(g_m_tf_get_lpos, tf, &lp);
        tf_get_quat(g_m_tf_get_lrot, tf, &lr);
        tf_get_vec3(g_m_tf_get_lscale, tf, &ls);
        tf_get_vec3(g_m_tf_get_pos, tf, &wp);
        Vec3 dc = quat_rotate_vec3(inv_o_cv, vec3_sub(wp, o_cv_p));
        diag_log("BOARD_ORIG", "%s lpos=(%.3f,%.3f,%.3f) lrot=(%.3f,%.3f,%.3f,%.3f) lsc=(%.2f,%.2f,%.2f) d_cv=(%.3f,%.3f,%.3f)",
                 k_brd_orig[i], lp.x, lp.y, lp.z, lr.x, lr.y, lr.z, lr.w, ls.x, ls.y, ls.z, dc.x, dc.y, dc.z);
    }
}

static void cb_cache_inline_skate_offsets(void* new_cv) {
    g_cb_skate_off_l_tf = NULL;
    g_cb_skate_off_r_tf = NULL;
    g_cb_skate_l_go = NULL;
    g_cb_skate_r_go = NULL;
    g_cb_skate_off_logged = 0;
    g_cb_skate_diag_logged = 0;
    for (int i = 0; i < 2; i++) {
        g_cb_skate_fb_applied[i] = 0;
        g_cb_skate_fb_tf[i] = NULL;
        g_cb_skate_fb_lsc_ok[i] = 0;
        g_cb_skate_fb_lpos_init[i] = 0;
        g_cb_skate_fb_lpos_ok[i] = 0;
        g_cb_skate_fb_frames[i] = 0;
        g_cb_skate_fb_logged[i] = 0;
        g_cb_skate_fb_lift_logged[i] = 0;
        g_cb_skate_bounds_logged[i] = 0;
        g_cb_skate_mesh_logged[i] = 0;
        g_cb_skate_lift_prev_lfh[i] = -99.0f;
    }
    g_cb_model_skate_lift = 0.0f;
    g_cb_model_skate_lift_applied = 0;
    g_cb_skate_lift_have_bounds = 0;
    g_cb_skate_lift_measured_lfh = 99.0f;
    g_cb_skate_lift_calm = 0;
    g_cb_skate_lift_updates = 0;
    g_cb_skate_lift_chk_frames = 0;
    g_cb_skate_lift_chk_logged = 0;
    g_cb_skate_rechk_done = 0;
    if (!g_cb_orig_skate_sampled) cb_sample_orig_inline_skate_basis();
    if (!is_unity_obj_alive(new_cv)) return;
    void* cv_tf = cb_get_go_tf(new_cv);
    void* fl = cb_get_ref_field(new_cv, g_f_cv_footl);
    void* fr = cb_get_ref_field(new_cv, g_f_cv_footr);
    if (is_unity_obj_alive(fl)) g_cb_skate_off_l_tf = find_tf_by_name_ci(fl, NULL, "skateOffsetL", 0);
    if (!is_unity_obj_alive(g_cb_skate_off_l_tf) && is_unity_obj_alive(cv_tf)) g_cb_skate_off_l_tf = find_tf_by_name_ci(cv_tf, NULL, "skateOffsetL", 0);
    if (is_unity_obj_alive(fr)) g_cb_skate_off_r_tf = find_tf_by_name_ci(fr, NULL, "skateOffsetR", 0);
    if (!is_unity_obj_alive(g_cb_skate_off_r_tf) && is_unity_obj_alive(cv_tf)) g_cb_skate_off_r_tf = find_tf_by_name_ci(cv_tf, NULL, "skateOffsetR", 0);
    void* msp = cb_get_ref_field(new_cv, g_f_cv_move_style_props);
    if (is_obj_alive(msp) && s_object_get_class && s_class_get_field) {
        void* mk = s_object_get_class(msp);
        void* f_sl = s_class_get_field(mk, "skateL");
        void* f_sr = s_class_get_field(mk, "skateR");
        if (f_sl) g_cb_skate_l_go = cb_get_ref_field(msp, f_sl);
        if (f_sr) g_cb_skate_r_go = cb_get_ref_field(msp, f_sr);
    }
}

static int cb_is_tf_human_bone(void* anim, void* tf) {
    if (!is_unity_obj_alive(anim) || !is_unity_obj_alive(tf)) return 0;
    static const int32_t ids[] = { 0, 7, 8, 54, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 1, 2, 3, 4, 5, 6 };
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        if (get_anim_bone_safe(anim, ids[i]) == tf) return 1;
    }
    return 0;
}

static void cb_log_jp_children_rec(void* tf, int depth, int* budget) {
    if (!is_unity_obj_alive(tf) || depth > 3 || *budget <= 0 || !g_m_tf_child_cnt || !g_m_tf_get_child) return;
    void* ec = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, tf, NULL, &ec);
    if (ec || !cbox) return;
    int32_t cc = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    for (int32_t i = 0; i < cc && *budget > 0; i++) {
        void* ca[1] = { &i }; void* e2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, tf, ca, &e2);
        if (e2 || !is_unity_obj_alive(ch)) continue;
        char nm[64];
        get_obj_name_safe(ch, nm, sizeof(nm));
        Vec3 lp = {0.0f, 0.0f, 0.0f}, wp = {0.0f, 0.0f, 0.0f};
        Vec3 ls = {1.0f, 1.0f, 1.0f}, ws = {1.0f, 1.0f, 1.0f};
        Quat lr = {0.0f, 0.0f, 0.0f, 1.0f}, wr = {0.0f, 0.0f, 0.0f, 1.0f};
        tf_get_vec3(g_m_tf_get_lpos, ch, &lp);
        tf_get_vec3(g_m_tf_get_pos, ch, &wp);
        tf_get_quat(g_m_tf_get_lrot, ch, &lr);
        tf_get_quat(g_m_tf_get_rot, ch, &wr);
        tf_get_vec3(g_m_tf_get_lscale, ch, &ls);
        tf_get_vec3(g_m_tf_get_lossy_scale, ch, &ws);
        diag_log("CB_JP_DIAG", "  d=%d '%s' lpos=(%.3f,%.3f,%.3f) lrot=(%.2f,%.2f,%.2f,%.2f) lsc=(%.2f,%.2f,%.2f) ws=(%.2f,%.2f,%.2f) wrot=(%.2f,%.2f,%.2f,%.2f) wpos=(%.3f,%.3f,%.3f)",
                 depth, nm, lp.x, lp.y, lp.z, lr.x, lr.y, lr.z, lr.w,
                 ls.x, ls.y, ls.z, ws.x, ws.y, ws.z,
                 wr.x, wr.y, wr.z, wr.w, wp.x, wp.y, wp.z);
        (*budget)--;
        cb_log_jp_children_rec(ch, depth + 1, budget);
    }
}

/* Re-enables origin-stuck jetpack / boost VFX offset & visibility inside CB_SWAP
   for any CrewBoom skin WITHOUT ever moving a Humanoid skeleton bone. */
static int g_cb_orig_jp_valid = 0;
static int g_cb_jp_use_orig_off = 0;
static Vec3 g_cb_orig_jp_rel_off = { 0.0f, 0.0f, 0.0f };
static Quat g_cb_orig_jp_rel_rot = { 0.0f, 0.0f, 0.0f, 1.0f };
static int g_cb_orig_jp_child_ok[3] = { 0, 0, 0 };
static Quat g_cb_orig_jp_child_lr[3] = { {0.0f,0.0f,0.0f,1.0f}, {0.0f,0.0f,0.0f,1.0f}, {0.0f,0.0f,0.0f,1.0f} };
static void* g_cb_new_jp_child_tf[3] = { NULL, NULL, NULL };

static void cb_setup_jetpack_and_vfx(void* pl, void* new_cv, void* wrap_tf, void* model_tf, void* new_anim, float rig_scale) {
    g_cb_jp_move_tf = NULL;
    g_cb_jp_back_tf = NULL;
    g_cb_jp_is_fallback = 0;
    g_cb_jp_base_up = 0.0f;
    g_cb_jp_base_back = 0.0f;
    g_cb_jp_logged = 0;
    g_cb_orig_jp_valid = 0;
    g_cb_jp_use_orig_off = 0;
    g_cb_orig_jp_rel_off = (Vec3){ 0.0f, 0.0f, 0.0f };
    g_cb_orig_jp_rel_rot = (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
    for (int ci = 0; ci < 3; ci++) {
        g_cb_orig_jp_child_ok[ci] = 0;
        g_cb_orig_jp_child_lr[ci] = (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
        g_cb_new_jp_child_tf[ci] = NULL;
    }
    g_orig_jetpack_tf = NULL;
    g_custom_jetpack_tf = NULL;
    g_custom_rig_scale = (isfinite(rig_scale) && rig_scale > 0.4f && rig_scale < 2.0f) ? rig_scale : 1.0f;
    g_boost_vfx_logged = 0;

    void* bp_tf = cb_get_ref_field(new_cv, g_f_cv_boostbone);
    if (!is_unity_obj_alive(bp_tf) && is_unity_obj_alive(wrap_tf)) {
        bp_tf = find_tf_by_name_ci(wrap_tf, NULL, "jetpack", 0);
        if (!is_unity_obj_alive(bp_tf)) bp_tf = find_tf_by_name_ci(wrap_tf, NULL, "jetpackPos", 0);
        if (!is_unity_obj_alive(bp_tf)) bp_tf = find_tf_by_name_ci(wrap_tf, NULL, "boostPos", 0);
    }
    g_orig_jetpack_tf = bp_tf;
    collect_boost_vfx_renderers(pl, new_cv);

    char bpnm[64] = "(null)", pnm[64] = "(null)";
    Vec3 blp = {0.0f, 0.0f, 0.0f}, plp = {0.0f, 0.0f, 0.0f};
    float jlen = 99.0f, plen = 99.0f;
    void* bpar = NULL;
    if (is_unity_obj_alive(bp_tf)) {
        get_obj_name_safe(bp_tf, bpnm, sizeof(bpnm));
        if (tf_get_vec3(g_m_tf_get_lpos, bp_tf, &blp)) {
            jlen = sqrtf(blp.x * blp.x + blp.y * blp.y + blp.z * blp.z);
        }
        if (g_m_tf_get_parent) {
            void* ep = NULL;
            void* pr = s_runtime_invoke(g_m_tf_get_parent, bp_tf, NULL, &ep);
            if (!ep && is_unity_obj_alive(pr)) {
                bpar = pr;
                get_obj_name_safe(pr, pnm, sizeof(pnm));
                if (tf_get_vec3(g_m_tf_get_lpos, pr, &plp)) {
                    plen = sqrtf(plp.x * plp.x + plp.y * plp.y + plp.z * plp.z);
                }
            }
        }
        diag_log("CB_JP_DIAG", "bp='%s'(%p) par='%s' lpos=(%.3f,%.3f,%.3f) plen=%.3f jlen=%.3f rig_scale=%.2f",
                 bpnm, bp_tf, pnm, blp.x, blp.y, blp.z, plen, jlen, g_custom_rig_scale);
        int budget = 18;
        cb_log_jp_children_rec(bp_tf, 1, &budget);
    } else {
        diag_log("CB_JP_DIAG", "bp=(null) vfx_rends=%d", g_boost_vfx_count);
    }

    void* move_tf = NULL;
    if (is_unity_obj_alive(bp_tf)) {
        if (!cb_is_tf_human_bone(new_anim, bp_tf)) {
            move_tf = bp_tf;
        } else {
            void* bp_child = find_tf_by_name_ci(bp_tf, NULL, "boostPos", 0);
            if (!is_unity_obj_alive(bp_child)) bp_child = find_tf_by_name_ci(bp_tf, NULL, "jetpack", 0);
            if (is_unity_obj_alive(bp_child) && !cb_is_tf_human_bone(new_anim, bp_child)) {
                move_tf = bp_child;
            }
        }
    }

    void* back_tf = NULL;
    float base_up = 0.0f, base_back = 0.0f;
    int is_fb = 0;
    Vec3 bp_wp = {0.0f, 0.0f, 0.0f}, wr_wp = {0.0f, 0.0f, 0.0f};
    int have_bp_wp = is_unity_obj_alive(bp_tf) && tf_get_vec3(g_m_tf_get_pos, bp_tf, &bp_wp);
    int have_wr_wp = is_unity_obj_alive(wrap_tf) && tf_get_vec3(g_m_tf_get_pos, wrap_tf, &wr_wp);
    float est_hth = g_custom_rig_scale * 1.55f;
    int low_stuck = (have_bp_wp && have_wr_wp && est_hth > 0.5f && (bp_wp.y - wr_wp.y) < 0.45f * est_hth);
    int origin_stuck_no_wp = (!(have_bp_wp && have_wr_wp) && jlen < 0.04f && plen < 0.04f);
    int bpos_fix = 0;
    Vec3 bpos_wp = {0.0f, 0.0f, 0.0f};
    if (low_stuck || origin_stuck_no_wp) {
        is_fb = 1;
        base_up = 0.00f;
        base_back = 0.17f;
        back_tf = get_anim_bone_safe(new_anim, 54 /* UpperChest */);
        if (!is_unity_obj_alive(back_tf)) {
            back_tf = get_anim_bone_safe(new_anim, 8 /* Chest */);
            if (is_unity_obj_alive(back_tf)) { base_up = 0.06f; base_back = 0.16f; }
        }
        if (!is_unity_obj_alive(back_tf)) {
            back_tf = get_anim_bone_safe(new_anim, 7 /* Spine */);
            if (is_unity_obj_alive(back_tf)) { base_up = 0.16f; base_back = 0.16f; }
        }
        if (!is_unity_obj_alive(back_tf) && is_unity_obj_alive(model_tf)) {
            static const char* const bns[] = { "upperchest", "chest", "spine2", "spine1", "spine", NULL };
            for (int bi = 0; bns[bi]; bi++) {
                void* bt = find_tf_by_name_ci(model_tf, NULL, bns[bi], 0);
                if (is_unity_obj_alive(bt)) {
                    back_tf = bt;
                    base_up = (bi >= 3) ? 0.14f : 0.04f;
                    base_back = 0.16f;
                    break;
                }
            }
        }
    } else {
        if (is_unity_obj_alive(bpar)) back_tf = bpar;
        /* Universal guard: some rigs put jetpack on the spine correctly (low_stuck=0)
           but leave child boostPos far below near feet/origin (e.g. lpos.y=-0.843).
           Move only boostPos so any stowed skateboard on jetpack stays intact. */
        if (is_unity_obj_alive(bp_tf) && have_wr_wp && est_hth > 0.5f) {
            void* bpos_tf = cb_find_tf_direct_child(bp_tf, "boostPos");
            if (is_unity_obj_alive(bpos_tf) && !cb_is_tf_human_bone(new_anim, bpos_tf)) {
                Vec3 bpos_lp = {0.0f, 0.0f, 0.0f};
                float bpos_len = 0.0f;
                if (tf_get_vec3(g_m_tf_get_lpos, bpos_tf, &bpos_lp)) {
                    bpos_len = sqrtf(bpos_lp.x * bpos_lp.x + bpos_lp.y * bpos_lp.y + bpos_lp.z * bpos_lp.z);
                }
                if (tf_get_vec3(g_m_tf_get_pos, bpos_tf, &bpos_wp) &&
                    bpos_len > 0.45f && (bpos_wp.y - wr_wp.y) < 0.45f * est_hth) {
                    move_tf = bpos_tf;
                    back_tf = bp_tf;
                    is_fb = 1;
                    bpos_fix = 1;
                    base_up = 0.00f;
                    base_back = 0.12f;
                }
            }
        }
    }

    /* Sample vanilla orig_cv jetpack -> boostPos offset & rotation (universal for broken/tilted rigs). */
    if (is_unity_obj_alive(g_cb_orig_cv)) {
        void* o_cv_tf = cb_get_go_tf(g_cb_orig_cv);
        void* o_bp_tf = cb_get_go_tf(cb_get_ref_field(g_cb_orig_cv, g_f_cv_boostbone));
        if (!is_unity_obj_alive(o_bp_tf) && is_unity_obj_alive(o_cv_tf)) {
            o_bp_tf = find_tf_by_name_ci(o_cv_tf, NULL, "jetpack", 0);
        }
        void* o_bpos_tf = NULL;
        if (is_unity_obj_alive(o_bp_tf)) o_bpos_tf = cb_find_tf_direct_child(o_bp_tf, "boostPos");
        if (!is_unity_obj_alive(o_bpos_tf) && is_unity_obj_alive(o_cv_tf)) {
            o_bpos_tf = find_tf_by_name_ci(o_cv_tf, NULL, "boostPos", 0);
        }
        if (is_unity_obj_alive(o_cv_tf) && is_unity_obj_alive(o_bp_tf) && is_unity_obj_alive(o_bpos_tf)) {
            Quat o_cv_q = {0.0f, 0.0f, 0.0f, 1.0f}, o_bpos_q = {0.0f, 0.0f, 0.0f, 1.0f};
            Vec3 o_bp_wp = {0.0f, 0.0f, 0.0f}, o_bpos_wp = {0.0f, 0.0f, 0.0f};
            if (tf_get_quat(g_m_tf_get_rot, o_cv_tf, &o_cv_q) &&
                tf_get_vec3(g_m_tf_get_pos, o_bp_tf, &o_bp_wp) &&
                tf_get_vec3(g_m_tf_get_pos, o_bpos_tf, &o_bpos_wp) &&
                tf_get_quat(g_m_tf_get_rot, o_bpos_tf, &o_bpos_q)) {
                Quat inv_cv_q = quat_normalize((Quat){ -o_cv_q.x, -o_cv_q.y, -o_cv_q.z, o_cv_q.w });
                Vec3 dw = { o_bpos_wp.x - o_bp_wp.x, o_bpos_wp.y - o_bp_wp.y, o_bpos_wp.z - o_bp_wp.z };
                Vec3 roff = quat_rotate_vec3(inv_cv_q, dw);
                float rlen = sqrtf(roff.x * roff.x + roff.y * roff.y + roff.z * roff.z);
                float sr = (isfinite(g_cb_orig_hth) && g_cb_orig_hth > 0.5f && est_hth > 0.5f)
                               ? (est_hth / g_cb_orig_hth) : 1.0f;
                if (sr < 0.5f) sr = 0.5f;
                if (sr > 2.0f) sr = 2.0f;
                if (isfinite(rlen) && rlen <= 0.45f) {
                    g_cb_orig_jp_rel_off = (Vec3){ roff.x * sr, roff.y * sr, roff.z * sr };
                    g_cb_orig_jp_rel_rot = quat_normalize(quat_mul(inv_cv_q, o_bpos_q));
                    g_cb_orig_jp_valid = 1;
                    if (bpos_fix) g_cb_jp_use_orig_off = 1;
                }
                char obn[48] = "?", obpn[48] = "?";
                get_obj_name_safe(o_bp_tf, obn, sizeof(obn));
                get_obj_name_safe(o_bpos_tf, obpn, sizeof(obpn));
                diag_log("CB_JP_ORIG", "valid=%d use_off=%d bp='%s' bpos='%s' sr=%.2f rel_off=(%.3f,%.3f,%.3f) rel_q=(%.2f,%.2f,%.2f,%.2f) o_cv_q=(%.2f,%.2f,%.2f,%.2f) o_bpos_q=(%.2f,%.2f,%.2f,%.2f)",
                         g_cb_orig_jp_valid, g_cb_jp_use_orig_off, obn, obpn, sr,
                         g_cb_orig_jp_rel_off.x, g_cb_orig_jp_rel_off.y, g_cb_orig_jp_rel_off.z,
                         g_cb_orig_jp_rel_rot.x, g_cb_orig_jp_rel_rot.y, g_cb_orig_jp_rel_rot.z, g_cb_orig_jp_rel_rot.w,
                         o_cv_q.x, o_cv_q.y, o_cv_q.z, o_cv_q.w,
                         o_bpos_q.x, o_bpos_q.y, o_bpos_q.z, o_bpos_q.w);
                if (is_unity_obj_alive(move_tf)) {
                    Quat o_bp_q = {0.0f,0.0f,0.0f,1.0f}, o_bpos_lq = {0.0f,0.0f,0.0f,1.0f};
                    Quat n_bp_q = {0.0f,0.0f,0.0f,1.0f}, n_bpos_lq = {0.0f,0.0f,0.0f,1.0f};
                    tf_get_quat(g_m_tf_get_rot, o_bp_tf, &o_bp_q);
                    tf_get_quat(g_m_tf_get_lrot, o_bpos_tf, &o_bpos_lq);
                    if (is_unity_obj_alive(bp_tf)) tf_get_quat(g_m_tf_get_rot, bp_tf, &n_bp_q);
                    tf_get_quat(g_m_tf_get_lrot, move_tf, &n_bpos_lq);
                    diag_log("CB_JP_CHILD", "hdr o_bp_q=(%.2f,%.2f,%.2f,%.2f) o_bpos_lq=(%.2f,%.2f,%.2f,%.2f) n_bp_q=(%.2f,%.2f,%.2f,%.2f) n_bpos_lq=(%.2f,%.2f,%.2f,%.2f)",
                             o_bp_q.x, o_bp_q.y, o_bp_q.z, o_bp_q.w, o_bpos_lq.x, o_bpos_lq.y, o_bpos_lq.z, o_bpos_lq.w,
                             n_bp_q.x, n_bp_q.y, n_bp_q.z, n_bp_q.w, n_bpos_lq.x, n_bpos_lq.y, n_bpos_lq.z, n_bpos_lq.w);
                    static const char* const c_lbl[3] = { "boost", "boostEffect", "boostBlueEffect" };
                    void* o_ch[3];
                    void* n_ch[3];
                    o_ch[0] = cb_find_tf_direct_child(o_bpos_tf, "boost");
                    n_ch[0] = cb_find_tf_direct_child(move_tf, "boost");
                    o_ch[1] = cb_find_tf_substr_ci(o_bpos_tf, "boosteffect", "blue", 0);
                    n_ch[1] = cb_find_tf_substr_ci(move_tf, "boosteffect", "blue", 0);
                    o_ch[2] = cb_find_tf_substr_ci(o_bpos_tf, "boostblueeffect", NULL, 0);
                    n_ch[2] = cb_find_tf_substr_ci(move_tf, "boostblueeffect", NULL, 0);
                    for (int ci = 0; ci < 3; ci++) {
                        Quat olr = {0.0f,0.0f,0.0f,1.0f}, nlr = {0.0f,0.0f,0.0f,1.0f}, orel = {0.0f,0.0f,0.0f,1.0f}, owr = {0.0f,0.0f,0.0f,1.0f};
                        Vec3 ols = {1.0f,1.0f,1.0f}, nls = {1.0f,1.0f,1.0f};
                        int ho = is_unity_obj_alive(o_ch[ci]) && tf_get_quat(g_m_tf_get_lrot, o_ch[ci], &olr);
                        int hn = is_unity_obj_alive(n_ch[ci]) && tf_get_quat(g_m_tf_get_lrot, n_ch[ci], &nlr);
                        if (ho) {
                            tf_get_vec3(g_m_tf_get_lscale, o_ch[ci], &ols);
                            if (tf_get_quat(g_m_tf_get_rot, o_ch[ci], &owr)) orel = quat_mul(inv_cv_q, owr);
                            g_cb_orig_jp_child_lr[ci] = olr;
                            g_cb_orig_jp_child_ok[ci] = 1;
                        }
                        if (hn) {
                            tf_get_vec3(g_m_tf_get_lscale, n_ch[ci], &nls);
                            g_cb_new_jp_child_tf[ci] = n_ch[ci];
                        }
                        Vec3 ofwd = quat_rotate_vec3(orel, (Vec3){ 0.0f, 0.0f, 1.0f });
                        Vec3 oup  = quat_rotate_vec3(orel, (Vec3){ 0.0f, 1.0f, 0.0f });
                        diag_log("CB_JP_CHILD", "%s ho=%d hn=%d o_lr=(%.2f,%.2f,%.2f,%.2f) n_lr=(%.2f,%.2f,%.2f,%.2f) o_rel=(%.2f,%.2f,%.2f,%.2f) o_fwd=(%.2f,%.2f,%.2f) o_up=(%.2f,%.2f,%.2f) o_lsc=(%.2f,%.2f,%.2f) n_lsc=(%.2f,%.2f,%.2f)",
                                 c_lbl[ci], ho, hn,
                                 olr.x, olr.y, olr.z, olr.w, nlr.x, nlr.y, nlr.z, nlr.w,
                                 orel.x, orel.y, orel.z, orel.w,
                                 ofwd.x, ofwd.y, ofwd.z, oup.x, oup.y, oup.z,
                                 ols.x, ols.y, ols.z, nls.x, nls.y, nls.z);
                    }
                }
            }
        } else {
            diag_log("CB_JP_ORIG", "valid=0 cv=%p bp=%p bpos=%p", o_cv_tf, o_bp_tf, o_bpos_tf);
        }
    }

    g_cb_jp_move_tf = move_tf;
    g_cb_jp_back_tf = back_tf;
    g_cb_jp_is_fallback = is_fb;
    g_cb_jp_base_up = base_up;
    g_cb_jp_base_back = base_back;
    g_custom_jetpack_tf = back_tf;
    g_custom_jetpack_is_fallback = is_fb;
    Vec3 bk_wp = {0.0f, 0.0f, 0.0f};
    if (is_unity_obj_alive(back_tf)) tf_get_vec3(g_m_tf_get_pos, back_tf, &bk_wp);
    diag_log("CB_JP_DIAG", "plan move=%p back=%p fb=%d low=%d bpos_fix=%d up=%.2f back=%.2f vfx=%d sync_tfs=%d bp_w=(%.2f,%.2f,%.2f) wr_w=(%.2f,%.2f,%.2f) bk_w=(%.2f,%.2f,%.2f) bpos_w=(%.2f,%.2f,%.2f)",
             move_tf, back_tf, is_fb, low_stuck, bpos_fix, base_up, base_back, g_boost_vfx_count, g_boost_sync_tf_count,
             bp_wp.x, bp_wp.y, bp_wp.z, wr_wp.x, wr_wp.y, wr_wp.z, bk_wp.x, bk_wp.y, bk_wp.z,
             bpos_wp.x, bpos_wp.y, bpos_wp.z);
}

static void apply_cb_jetpack_back_offset(void) {
    if (!g_cb_swapped_active || !g_m_tf_get_pos || !g_m_tf_set_pos) return;
    enforce_boost_vfx_visibility();
    if (!is_unity_obj_alive(g_cb_jp_back_tf)) return;
    int has_move = is_unity_obj_alive(g_cb_jp_move_tf);
    if (!has_move && g_boost_sync_tf_count <= 0) return;
    float off_y = 0.0f, off_z = 0.0f;
    pthread_mutex_lock(&g_skin_lock);
    off_y = g_boost_off_y;
    off_z = g_boost_off_z;
    pthread_mutex_unlock(&g_skin_lock);
    if (!g_cb_jp_is_fallback && fabsf(off_y) < 1e-4f && fabsf(off_z) < 1e-4f) return;

    Vec3 wp = {0.0f, 0.0f, 0.0f};
    if (!tf_get_vec3(g_m_tf_get_pos, g_cb_jp_back_tf, &wp)) return;
    float total_up = 0.0f, total_back = 0.0f;
    Quat cv_rot = {0.0f, 0.0f, 0.0f, 1.0f};
    if (is_unity_obj_alive(g_cb_new_cv_go)) {
        void* wtf = cb_get_go_tf(g_cb_new_cv_go);
        if (is_unity_obj_alive(wtf)) tf_get_quat(g_m_tf_get_rot, wtf, &cv_rot);
    }
    Vec3 local_off = { 0.0f, 0.0f, 0.0f };
    if (g_cb_jp_use_orig_off && g_cb_orig_jp_valid) {
        local_off.x = g_cb_orig_jp_rel_off.x;
        local_off.y = g_cb_orig_jp_rel_off.y + off_y;
        local_off.z = g_cb_orig_jp_rel_off.z - off_z;
        total_up = local_off.y;
        total_back = -local_off.z;
    } else {
        total_up = (g_cb_jp_is_fallback ? (g_cb_jp_base_up * g_custom_rig_scale) : 0.0f) + off_y;
        total_back = (g_cb_jp_is_fallback ? (g_cb_jp_base_back * g_custom_rig_scale) : 0.0f) + off_z;
        local_off.y = total_up;
        local_off.z = -total_back;
    }
    Vec3 w_off = quat_rotate_vec3(cv_rot, local_off);
    Vec3 tp = { wp.x + w_off.x, wp.y + w_off.y, wp.z + w_off.z };
    void* a[1] = { &tp };
    Quat target_rot = {0.0f, 0.0f, 0.0f, 1.0f};
    int apply_rot = (g_cb_jp_is_fallback && g_cb_orig_jp_valid && g_m_tf_set_rot);
    if (apply_rot) target_rot = quat_normalize(quat_mul(cv_rot, g_cb_orig_jp_rel_rot));
    void* ra[1] = { &target_rot };
    if (has_move) {
        void* e = NULL;
        s_runtime_invoke(g_m_tf_set_pos, g_cb_jp_move_tf, a, &e);
        if (apply_rot) {
            void* re = NULL;
            s_runtime_invoke(g_m_tf_set_rot, g_cb_jp_move_tf, ra, &re);
            if (g_m_tf_set_lrot) {
                for (int ci = 0; ci < 3; ci++) {
                    if (!g_cb_orig_jp_child_ok[ci] || !is_unity_obj_alive(g_cb_new_jp_child_tf[ci])) continue;
                    void* ca[1] = { &g_cb_orig_jp_child_lr[ci] }; void* ce = NULL;
                    s_runtime_invoke(g_m_tf_set_lrot, g_cb_new_jp_child_tf[ci], ca, &ce);
                }
            }
        }
    }
    for (int bti = 0; bti < g_boost_sync_tf_count; bti++) {
        void* btf = g_boost_sync_tfs[bti];
        if (!is_unity_obj_alive(btf)) continue;
        if (has_move && is_tf_descendant_of(btf, g_cb_jp_move_tf)) continue;
        void* be = NULL;
        s_runtime_invoke(g_m_tf_set_pos, btf, a, &be);
        if (apply_rot) {
            void* re = NULL;
            s_runtime_invoke(g_m_tf_set_rot, btf, ra, &re);
        }
    }
    if (!g_cb_jp_logged) {
        g_cb_jp_logged = 1;
        Quat mv_q = {0.0f, 0.0f, 0.0f, 1.0f};
        if (has_move) tf_get_quat(g_m_tf_get_rot, g_cb_jp_move_tf, &mv_q);
        diag_log("CB_JP_SYNC", "moved=%p back=%p fb=%d sync=%d (%.3f,%.3f,%.3f)->(%.3f,%.3f,%.3f) off=(%.2f,%.2f) tot=(%.2f,%.2f) cv_q=(%.2f,%.2f,%.2f,%.2f) mv_q=(%.2f,%.2f,%.2f,%.2f)",
                 g_cb_jp_move_tf, g_cb_jp_back_tf, g_cb_jp_is_fallback, g_boost_sync_tf_count,
                 wp.x, wp.y, wp.z, tp.x, tp.y, tp.z, off_y, off_z, total_up, total_back,
                 cv_rot.x, cv_rot.y, cv_rot.z, cv_rot.w, mv_q.x, mv_q.y, mv_q.z, mv_q.w);
    }
}

static void cb_log_bmx_children_rec(void* tf, int depth, int* budget) {
    if (!is_unity_obj_alive(tf) || depth > 4 || *budget <= 0 || !g_m_tf_child_cnt || !g_m_tf_get_child) return;
    void* ec = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, tf, NULL, &ec);
    if (ec || !cbox) return;
    int32_t cc = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    for (int32_t i = 0; i < cc && *budget > 0; i++) {
        void* ca[1] = { &i }; void* e2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, tf, ca, &e2);
        if (e2 || !is_unity_obj_alive(ch)) continue;
        char nm[64];
        get_obj_name_safe(ch, nm, sizeof(nm));
        Vec3 wp = {0.0f, 0.0f, 0.0f};
        tf_get_vec3(g_m_tf_get_pos, ch, &wp);
        diag_log("BMX_RIG", "  d=%d '%s' pos=(%.3f,%.3f,%.3f)", depth, nm, wp.x, wp.y, wp.z);
        (*budget)--;
        cb_log_bmx_children_rec(ch, depth + 1, budget);
    }
}

static void* cb_obj_to_go(void* obj) {
    if (!is_unity_obj_alive(obj)) return NULL;
    if (g_k_gameobject && is_obj_instance_of(obj, g_k_gameobject)) return obj;
    if (g_k_component && g_m_comp_get_go && is_obj_instance_of(obj, g_k_component)) {
        void* e = NULL;
        void* go = s_runtime_invoke(g_m_comp_get_go, obj, NULL, &e);
        return (!e && is_unity_obj_alive(go)) ? go : NULL;
    }
    return NULL;
}

static int cb_go_get_bool(void* method, void* go) {
    if (!is_unity_obj_alive(go) || !method) return -1;
    void* e = NULL;
    void* b = s_runtime_invoke(method, go, NULL, &e);
    if (e || !b) return -1;
    return *(const uint8_t*)((const uint8_t*)b + 0x10) ? 1 : 0;
}

static void cb_tf_parent_name(void* tf, char* out, int cap) {
    if (cap <= 0) return;
    snprintf(out, (size_t)cap, "none");
    if (!is_unity_obj_alive(tf) || !g_m_tf_get_parent) return;
    void* e = NULL;
    void* par = s_runtime_invoke(g_m_tf_get_parent, tf, NULL, &e);
    if (!e && is_unity_obj_alive(par)) get_obj_name_safe(par, out, cap);
}

static int cb_go_count_rends(void* go, int* out_first_en) {
    if (out_first_en) *out_first_en = -1;
    if (!is_unity_obj_alive(go) || !g_t_renderer || !g_m_go_get_comps_children) return -1;
    uint8_t inc = 1;
    void* a[2] = { g_t_renderer, &inc };
    void* e = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, go, a, &e);
    if (e || !arr) return -1;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    if (out_first_en && len > 0) {
        void** items = (void**)((uint8_t*)arr + 0x20);
        if (is_unity_obj_alive(items[0]) && g_m_rend_get_en) {
            void* ee = NULL;
            void* eb = s_runtime_invoke(g_m_rend_get_en, items[0], NULL, &ee);
            if (!ee && eb) *out_first_en = *(const uint8_t*)((const uint8_t*)eb + 0x10) ? 1 : 0;
        }
    }
    return (int)len;
}

static void cb_format_direct_children(void* tf, char* out, int cap) {
    if (cap <= 0) return;
    out[0] = '\0';
    if (!is_unity_obj_alive(tf) || !g_m_tf_child_cnt || !g_m_tf_get_child) {
        snprintf(out, (size_t)cap, "n/a");
        return;
    }
    void* ec = NULL;
    void* cbox = s_runtime_invoke(g_m_tf_child_cnt, tf, NULL, &ec);
    if (ec || !cbox) { snprintf(out, (size_t)cap, "err"); return; }
    int32_t cc = *(const int32_t*)((const uint8_t*)cbox + 0x10);
    if (cc <= 0) { snprintf(out, (size_t)cap, "none(0)"); return; }
    int pos = 0;
    int lim = cc < 8 ? cc : 8;
    for (int32_t i = 0; i < lim && pos + 2 < cap; i++) {
        void* ca[1] = { &i }; void* e2 = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, tf, ca, &e2);
        char nm[48] = "?";
        if (!e2 && is_unity_obj_alive(ch)) get_obj_name_safe(ch, nm, sizeof(nm));
        pos += snprintf(out + pos, (size_t)(cap - pos), "%s%s", i ? "," : "", nm);
    }
    if (cc > lim && pos + 8 < cap) snprintf(out + pos, (size_t)(cap - pos), ",+(%d)", (int)(cc - lim));
}

static void cb_log_tf_ref(const char* tag, const char* label, void* obj) {
    void* tf = cb_get_go_tf(obj);
    if (!is_unity_obj_alive(tf)) {
        diag_log(tag, "%s=NULL", label);
        return;
    }
    char nm[64] = "?", pnm[64] = "none";
    get_obj_name_safe(tf, nm, sizeof(nm));
    cb_tf_parent_name(tf, pnm, sizeof(pnm));
    Vec3 wp = {0.0f, 0.0f, 0.0f}, wf = {0.0f, 0.0f, 0.0f};
    tf_get_vec3(g_m_tf_get_pos, tf, &wp);
    tf_get_vec3(g_m_tf_get_fwd, tf, &wf);
    diag_log(tag, "%s='%s' par='%s' wpos=(%.3f,%.3f,%.3f) wfwd=(%.2f,%.2f,%.2f)",
             label, nm, pnm, wp.x, wp.y, wp.z, wf.x, wf.y, wf.z);
}

static void log_cb_bmx_rig_once(void) {
    if (g_cb_bmx_rig_logged || !g_cb_swapped_active || !is_unity_obj_alive(g_cb_new_cv) || !is_unity_obj_alive(g_cb_swap_pl)) return;
    if (!g_f_pl_move_style || !s_field_get) return;
    int32_t ms = -1;
    s_field_get(g_cb_swap_pl, g_f_pl_move_style, &ms);
    if (ms != 1 /* MoveStyle.BMX */) return;
    g_cb_bmx_rig_logged = 1;
    Vec3 hl = {0.0f, 0.0f, 0.0f}, hr = {0.0f, 0.0f, 0.0f};
    if (is_unity_obj_alive(g_custom_hand_l_tf)) tf_get_vec3(g_m_tf_get_pos, g_custom_hand_l_tf, &hl);
    if (is_unity_obj_alive(g_custom_hand_r_tf)) tf_get_vec3(g_m_tf_get_pos, g_custom_hand_r_tf, &hr);
    diag_log("BMX_RIG", "hands L=(%.3f,%.3f,%.3f) R=(%.3f,%.3f,%.3f)", hl.x, hl.y, hl.z, hr.x, hr.y, hr.z);
    void* cv_tf = cb_get_go_tf(g_cb_new_cv);
    cb_log_tf_ref("BMX_RIG", "cv.handL", cb_get_ref_field(g_cb_new_cv, g_f_cv_handl));
    cb_log_tf_ref("BMX_RIG", "cv.handR", cb_get_ref_field(g_cb_new_cv, g_f_cv_handr));
    cb_log_tf_ref("BMX_RIG", "cv.footL", cb_get_ref_field(g_cb_new_cv, g_f_cv_footl));
    cb_log_tf_ref("BMX_RIG", "cv.footR", cb_get_ref_field(g_cb_new_cv, g_f_cv_footr));
    if (is_unity_obj_alive(cv_tf)) {
        cb_log_tf_ref("BMX_RIG", "propL", find_tf_by_name_ci(cv_tf, NULL, "propL", 0));
        cb_log_tf_ref("BMX_RIG", "propR", find_tf_by_name_ci(cv_tf, NULL, "propR", 0));
    }
    if (s_object_get_class && s_class_get_fields && s_field_get_name && s_field_get_type && s_type_get_name) {
        void* cvk = s_object_get_class(g_cb_new_cv);
        void* citer = NULL;
        void* cf = NULL;
        while ((cf = s_class_get_fields(cvk, &citer)) != NULL) {
            const char* cfn = s_field_get_name(cf);
            if (!cfn || !str_contains_ci(cfn, "ik")) continue;
            void* ft = s_field_get_type(cf);
            char* tn = ft ? s_type_get_name(ft) : NULL;
            if (tn && strcmp(tn, "System.Boolean") == 0) {
                uint8_t bv = 0;
                s_field_get(g_cb_new_cv, cf, &bv);
                diag_log("BMX_RIG", "cv.%s=%d", cfn, bv ? 1 : 0);
            }
        }
    }
    void* msp = cb_get_ref_field(g_cb_new_cv, g_f_cv_move_style_props);
    if (!is_obj_alive(msp) || !s_object_get_class || !s_class_get_fields || !s_field_get_name) return;
    void* mk = s_object_get_class(msp);
    void* iter = NULL;
    void* f = NULL;
    while ((f = s_class_get_fields(mk, &iter)) != NULL) {
        const char* fn = s_field_get_name(f);
        if (!fn || (!str_contains_ci(fn, "bmx") && !str_contains_ci(fn, "handle") && !str_contains_ci(fn, "grip"))) continue;
        void* obj = cb_get_ref_field(msp, f);
        void* tf = cb_get_go_tf(obj);
        void* go = cb_obj_to_go(obj);
        char pnm[64] = "none";
        cb_tf_parent_name(tf, pnm, sizeof(pnm));
        int act_s = cb_go_get_bool(g_m_go_get_active_self, go);
        int act_h = cb_go_get_bool(g_m_go_get_active_hier, go);
        int en = -1;
        int rlen = cb_go_count_rends(go, &en);
        Vec3 wp = {0.0f, 0.0f, 0.0f};
        if (is_unity_obj_alive(tf)) tf_get_vec3(g_m_tf_get_pos, tf, &wp);
        diag_log("BMX_RIG", "field '%s' tf=%p par='%s' act=%d/%d rlen=%d en=%d pos=(%.3f,%.3f,%.3f)",
                 fn, tf, pnm, act_s, act_h, rlen, en, wp.x, wp.y, wp.z);
        int budget = 24;
        if (is_unity_obj_alive(tf)) cb_log_bmx_children_rec(tf, 1, &budget);
    }
    /* [PATCH:bmx-seat-diag] Log bike-local (fwd, up, right) coords relative to wheel midpoint */
    void* tf_fr = NULL, *tf_hb = NULL, *tf_wf = NULL, *tf_wr = NULL, *tf_pl = NULL, *tf_pr = NULL;
    void* ff;
    if ((ff = s_class_get_field(mk, "bmxFrame"))) tf_fr = cb_get_go_tf(cb_get_ref_field(msp, ff));
    if ((ff = s_class_get_field(mk, "bmxHandlebars"))) tf_hb = cb_get_go_tf(cb_get_ref_field(msp, ff));
    if ((ff = s_class_get_field(mk, "bmxWheelF"))) tf_wf = cb_get_go_tf(cb_get_ref_field(msp, ff));
    if ((ff = s_class_get_field(mk, "bmxWheelR"))) tf_wr = cb_get_go_tf(cb_get_ref_field(msp, ff));
    if ((ff = s_class_get_field(mk, "bmxPedalL"))) tf_pl = cb_get_go_tf(cb_get_ref_field(msp, ff));
    if ((ff = s_class_get_field(mk, "bmxPedalR"))) tf_pr = cb_get_go_tf(cb_get_ref_field(msp, ff));
    Vec3 pwf = {0}, pwr = {0};
    if (is_unity_obj_alive(tf_wf) && is_unity_obj_alive(tf_wr) &&
        tf_get_vec3(g_m_tf_get_pos, tf_wf, &pwf) && tf_get_vec3(g_m_tf_get_pos, tf_wr, &pwr)) {
        Vec3 mid = vec3_scale(vec3_add(pwf, pwr), 0.5f);
        Vec3 diff = vec3_sub(pwf, pwr);
        float wb = vec3_len(diff);
        Vec3 b_fwd = (wb > 0.05f) ? vec3_scale(diff, 1.0f / wb) : (Vec3){ 0.0f, 0.0f, 1.0f };
        Vec3 b_up = { 0.0f, 1.0f, 0.0f };
        Vec3 b_right = (Vec3){ b_up.y * b_fwd.z - b_up.z * b_fwd.y,
                               b_up.z * b_fwd.x - b_up.x * b_fwd.z,
                               b_up.x * b_fwd.y - b_up.y * b_fwd.x };
        float rlen = vec3_len(b_right);
        if (rlen > 0.01f) b_right = vec3_scale(b_right, 1.0f / rlen);
        void* n_anim = cb_get_ref_field(g_cb_new_cv, g_f_cv_anim);
        void* tf_hips = get_anim_bone_safe(n_anim, 0 /* Hips */);
        void* tf_fl = cb_get_ref_field(g_cb_new_cv, g_f_cv_footl);
        void* tf_ft_r = cb_get_ref_field(g_cb_new_cv, g_f_cv_footr);
        const char* pnames[9] = { "hips", "frame", "bars", "pedL", "pedR", "footL", "footR", "handL", "handR" };
        void* ptfs[9] = { tf_hips, tf_fr, tf_hb, tf_pl, tf_pr, tf_fl, tf_ft_r, g_custom_hand_l_tf, g_custom_hand_r_tf };
        for (int pi = 0; pi < 9; pi++) {
            Vec3 wp = {0};
            if (!is_unity_obj_alive(ptfs[pi]) || !tf_get_vec3(g_m_tf_get_pos, ptfs[pi], &wp)) continue;
            Vec3 d = vec3_sub(wp, mid);
            float pf = vec3_dot(d, b_fwd), pu = vec3_dot(d, b_up), pr = vec3_dot(d, b_right);
            if (pi == 1) {
                Vec3 flp = {0}; Quat flr = {0,0,0,1};
                tf_get_vec3(g_m_tf_get_lpos, ptfs[pi], &flp);
                tf_get_quat(g_m_tf_get_lrot, ptfs[pi], &flr);
                diag_log("BMX_SEAT", "%s wb=%.3f fur=(%.3f,%.3f,%.3f) lpos=(%.3f,%.3f,%.3f) lrot=(%.3f,%.3f,%.3f,%.3f)",
                         pnames[pi], wb, pf, pu, pr, flp.x, flp.y, flp.z, flr.x, flr.y, flr.z, flr.w);
            } else {
                diag_log("BMX_SEAT", "%s wb=%.3f fur=(%.3f,%.3f,%.3f)", pnames[pi], wb, pf, pu, pr);
            }
        }
    }
}

static void log_cb_skate_diag_once(void* sl_tf, void* sr_tf) {
    if (g_cb_skate_diag_logged || !is_unity_obj_alive(g_cb_new_cv)) return;
    g_cb_skate_diag_logged = 1;
    void* cv_tf = cb_get_go_tf(g_cb_new_cv);
    if (is_unity_obj_alive(cv_tf)) {
        Vec3 cf = {0.0f, 0.0f, 0.0f};
        tf_get_vec3(g_m_tf_get_fwd, cv_tf, &cf);
        diag_log("SKATE_DIAG", "cv.wfwd=(%.2f,%.2f,%.2f)", cf.x, cf.y, cf.z);
    }
    void* offs[2] = { g_cb_skate_off_l_tf, g_cb_skate_off_r_tf };
    const char* onm[2] = { "offL", "offR" };
    for (int i = 0; i < 2; i++) {
        if (!is_unity_obj_alive(offs[i])) {
            diag_log("SKATE_DIAG", "%s=NULL (missing)", onm[i]);
            continue;
        }
        char pnm[64] = "none";
        cb_tf_parent_name(offs[i], pnm, sizeof(pnm));
        Vec3 lp = {0.0f, 0.0f, 0.0f}, ls = {1.0f, 1.0f, 1.0f};
        Quat lr = {0.0f, 0.0f, 0.0f, 1.0f};
        tf_get_vec3(g_m_tf_get_lpos, offs[i], &lp);
        tf_get_quat(g_m_tf_get_lrot, offs[i], &lr);
        tf_get_vec3(g_m_tf_get_lscale, offs[i], &ls);
        diag_log("SKATE_DIAG", "%s=%p par='%s' lpos=(%.3f,%.3f,%.3f) lrot=(%.3f,%.3f,%.3f,%.3f) lsc=(%.2f,%.2f,%.2f)",
                 onm[i], offs[i], pnm, lp.x, lp.y, lp.z, lr.x, lr.y, lr.z, lr.w, ls.x, ls.y, ls.z);
    }
    void* fl = cb_get_ref_field(g_cb_new_cv, g_f_cv_footl);
    void* fr = cb_get_ref_field(g_cb_new_cv, g_f_cv_footr);
    void* feet[2] = { cb_get_go_tf(fl), cb_get_go_tf(fr) };
    const char* fnm[2] = { "cv.footL", "cv.footR" };
    for (int i = 0; i < 2; i++) {
        char chs[256];
        cb_format_direct_children(feet[i], chs, sizeof(chs));
        diag_log("SKATE_DIAG", "%s children=[%s]", fnm[i], chs);
        cb_log_tf_ref("SKATE_DIAG", fnm[i], feet[i]);
    }
    void* sgos[2] = { g_cb_skate_l_go, g_cb_skate_r_go };
    void* stfs[2] = { sl_tf, sr_tf };
    const char* snm[2] = { "skateL", "skateR" };
    for (int i = 0; i < 2; i++) {
        void* stf = stfs[i];
        void* sgo = cb_obj_to_go(sgos[i]);
        if (!is_unity_obj_alive(stf)) {
            diag_log("SKATE_DIAG", "%s=NULL go=%p", snm[i], sgo);
            continue;
        }
        char nm[64] = "?", pnm[64] = "none";
        get_obj_name_safe(stf, nm, sizeof(nm));
        cb_tf_parent_name(stf, pnm, sizeof(pnm));
        int act_s = cb_go_get_bool(g_m_go_get_active_self, sgo);
        int act_h = cb_go_get_bool(g_m_go_get_active_hier, sgo);
        int en = -1;
        int rlen = cb_go_count_rends(sgo, &en);
        Vec3 lp = {0.0f, 0.0f, 0.0f}, ls = {1.0f, 1.0f, 1.0f}, wp = {0.0f, 0.0f, 0.0f}, wf = {0.0f, 0.0f, 0.0f};
        Quat lr = {0.0f, 0.0f, 0.0f, 1.0f};
        tf_get_vec3(g_m_tf_get_lpos, stf, &lp);
        tf_get_quat(g_m_tf_get_lrot, stf, &lr);
        tf_get_vec3(g_m_tf_get_lscale, stf, &ls);
        tf_get_vec3(g_m_tf_get_pos, stf, &wp);
        tf_get_vec3(g_m_tf_get_fwd, stf, &wf);
        diag_log("SKATE_DIAG", "%s='%s' par='%s' act=%d/%d rlen=%d en=%d lpos=(%.3f,%.3f,%.3f) lrot=(%.3f,%.3f,%.3f,%.3f) lsc=(%.2f,%.2f,%.2f) wpos=(%.3f,%.3f,%.3f) wfwd=(%.2f,%.2f,%.2f)",
                 snm[i], nm, pnm, act_s, act_h, rlen, en,
                 lp.x, lp.y, lp.z, lr.x, lr.y, lr.z, lr.w, ls.x, ls.y, ls.z,
                 wp.x, wp.y, wp.z, wf.x, wf.y, wf.z);
    }
    static const int32_t hb_ids[4] = { 5, 6, 19, 20 };
    static const char* hb_nm[4] = { "hb.LeftFoot", "hb.RightFoot", "hb.LeftToes", "hb.RightToes" };
    for (int i = 0; i < 4; i++) {
        void* bt = get_anim_bone_safe(g_custom_anim, hb_ids[i]);
        cb_log_tf_ref("SKATE_DIAG", hb_nm[i], bt);
    }
}

static void log_cb_spec_skate_diag_once(void* pl, const char* set_ms_res) {
    if (g_cb_spec_skate_diag_logged || !is_unity_obj_alive(pl)) return;
    g_cb_spec_skate_diag_logged = 1;
    int32_t ms = -1, ms_eq = -1;
    uint8_t using_eq = 0;
    if (g_f_pl_move_style && s_field_get) s_field_get(pl, g_f_pl_move_style, &ms);
    if (g_f_pl_move_style_eq && s_field_get) s_field_get(pl, g_f_pl_move_style_eq, &ms_eq);
    if (g_f_pl_using_eq_ms && s_field_get) s_field_get(pl, g_f_pl_using_eq_ms, &using_eq);
    diag_log("SPEC_SKATE_DIAG", "pl ms=%d eq=%d using_eq=%d set_ms=%s",
             (int)ms, (int)ms_eq, (int)using_eq, set_ms_res ? set_ms_res : "?");
    void* cv = g_cb_swapped_active ? g_cb_new_cv : cb_get_ref_field(pl, g_f_pl_char_visual);
    if (!is_unity_obj_alive(cv)) return;
    void* msp = cb_get_ref_field(cv, g_f_cv_move_style_props);
    if (is_obj_alive(msp) && s_object_get_class && s_class_get_fields && s_field_get_name) {
        void* mk = s_object_get_class(msp);
        void* iter = NULL;
        void* f = NULL;
        while ((f = s_class_get_fields(mk, &iter)) != NULL) {
            const char* fn = s_field_get_name(f);
            if (!fn) continue;
            if (!str_contains_ci(fn, "skate") && !str_contains_ci(fn, "board") &&
                !str_contains_ci(fn, "special") && !str_contains_ci(fn, "hover")) continue;
            void* obj = cb_get_ref_field(msp, f);
            void* go = cb_obj_to_go(obj);
            void* tf = cb_get_go_tf(obj);
            if (!is_unity_obj_alive(tf)) {
                diag_log("SPEC_SKATE_DIAG", "msp.%s=NULL", fn);
                continue;
            }
            char nm[64] = "?", pnm[64] = "none";
            get_obj_name_safe(tf, nm, sizeof(nm));
            cb_tf_parent_name(tf, pnm, sizeof(pnm));
            int act_s = cb_go_get_bool(g_m_go_get_active_self, go);
            int act_h = cb_go_get_bool(g_m_go_get_active_hier, go);
            int en = -1;
            int rlen = cb_go_count_rends(go, &en);
            Vec3 lp = {0.0f, 0.0f, 0.0f}, ls = {1.0f, 1.0f, 1.0f}, wp = {0.0f, 0.0f, 0.0f};
            tf_get_vec3(g_m_tf_get_lpos, tf, &lp);
            tf_get_vec3(g_m_tf_get_lscale, tf, &ls);
            tf_get_vec3(g_m_tf_get_pos, tf, &wp);
            diag_log("SPEC_SKATE_DIAG", "msp.%s='%s' act=%d/%d par='%s' rlen=%d en=%d lpos=(%.3f,%.3f,%.3f) lsc=(%.2f,%.2f,%.2f) wpos=(%.3f,%.3f,%.3f)",
                     fn, nm, act_s, act_h, pnm, rlen, en,
                     lp.x, lp.y, lp.z, ls.x, ls.y, ls.z, wp.x, wp.y, wp.z);
        }
    }
    if (s_object_get_class && s_class_get_fields && s_field_get_name) {
        void* cvk = s_object_get_class(cv);
        void* iter = NULL;
        void* f = NULL;
        while ((f = s_class_get_fields(cvk, &iter)) != NULL) {
            const char* fn = s_field_get_name(f);
            if (!fn) continue;
            if (!str_contains_ci(fn, "special") && !str_contains_ci(fn, "skate") &&
                !str_contains_ci(fn, "board") && !str_contains_ci(fn, "hover")) continue;
            if (cb_field_is_valuetype(f)) continue;
            void* obj = cb_get_ref_field(cv, f);
            void* go = cb_obj_to_go(obj);
            void* tf = cb_get_go_tf(obj);
            if (!is_unity_obj_alive(tf)) {
                diag_log("SPEC_SKATE_DIAG", "cv.%s=%p", fn, obj);
                continue;
            }
            char nm[64] = "?", pnm[64] = "none";
            get_obj_name_safe(tf, nm, sizeof(nm));
            cb_tf_parent_name(tf, pnm, sizeof(pnm));
            int act_s = cb_go_get_bool(g_m_go_get_active_self, go);
            int act_h = cb_go_get_bool(g_m_go_get_active_hier, go);
            int en = -1;
            int rlen = cb_go_count_rends(go, &en);
            diag_log("SPEC_SKATE_DIAG", "cv.%s='%s' act=%d/%d par='%s' rlen=%d en=%d",
                     fn, nm, act_s, act_h, pnm, rlen, en);
        }
    }
    if (g_f_pl_msp_prefabs && s_field_get_type && s_class_from_type && s_class_is_valuetype &&
        s_class_get_fields && s_field_get_name && s_field_get_offset && s_field_get) {
        void* pft = s_field_get_type(g_f_pl_msp_prefabs);
        void* pfc = pft ? s_class_from_type(pft) : NULL;
        if (pfc) {
            int is_vt = s_class_is_valuetype(pfc) ? 1 : 0;
            uint8_t vbuf[512];
            memset(vbuf, 0, sizeof(vbuf));
            void* pref_obj = NULL;
            int can_read = 0;
            if (!is_vt) {
                s_field_get(pl, g_f_pl_msp_prefabs, &pref_obj);
                if (pref_obj) can_read = 1;
            } else {
                int32_t sz = s_class_instance_size ? s_class_instance_size(pfc) : 0;
                int32_t hdr = (int32_t)(2 * sizeof(void*));
                if (sz >= hdr && (sz - hdr) <= (int32_t)sizeof(vbuf)) {
                    s_field_get(pl, g_f_pl_msp_prefabs, vbuf);
                    can_read = 1;
                }
            }
            if (can_read) {
                void* iter = NULL;
                void* sf = NULL;
                while ((sf = s_class_get_fields(pfc, &iter)) != NULL) {
                    const char* fn = s_field_get_name(sf);
                    if (!fn) continue;
                    if (!str_contains_ci(fn, "special") && !str_contains_ci(fn, "board") &&
                        !str_contains_ci(fn, "hover") && !str_contains_ci(fn, "skate")) continue;
                    if (!is_field_unity_obj_ref(sf)) continue;
                    void* fobj = NULL;
                    if (!is_vt) {
                        s_field_get(pref_obj, sf, &fobj);
                    } else {
                        size_t raw_off = s_field_get_offset(sf);
                        size_t hdr = 2 * sizeof(void*);
                        if (raw_off >= hdr && (raw_off - hdr) + sizeof(void*) <= sizeof(vbuf)) {
                            memcpy(&fobj, vbuf + (raw_off - hdr), sizeof(void*));
                        }
                    }
                    char nm[64] = "NULL";
                    if (is_unity_obj_alive(fobj)) get_obj_name_safe(fobj, nm, sizeof(nm));
                    diag_log("SPEC_SKATE_DIAG", "prefabs.%s='%s'(%p) vt=%d", fn, nm, fobj, is_vt);
                }
            }
        }
    }
    if (s_object_get_class && s_class_get_methods && s_method_get_name) {
        void* p_classes[2] = { s_object_get_class(pl), s_object_get_class(cv) };
        static const char* p_lbl[2] = { "Player", "CV" };
        for (int ci = 0; ci < 2; ci++) {
            if (!p_classes[ci]) continue;
            void* iter = NULL;
            void* m = NULL;
            while ((m = s_class_get_methods(p_classes[ci], &iter)) != NULL) {
                const char* mn = s_method_get_name(m);
                if (!mn) continue;
                if (str_contains_ci(mn, "special") || str_contains_ci(mn, "movestyle")) {
                    int pc = s_method_get_param_count ? (int)s_method_get_param_count(m) : -1;
                    diag_log("SPEC_SKATE_DIAG", "m %s.%s/%d", p_lbl[ci], mn, pc);
                }
            }
        }
    }
}

static void cb_enable_non_vfx_rends(void* go) {
    if (!is_unity_obj_alive(go) || !g_t_renderer || !g_m_go_get_comps_children || !g_m_rend_set_en) return;
    uint8_t inc = 1;
    void* a[2] = { g_t_renderer, &inc };
    void* e = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, go, a, &e);
    if (e || !arr) return;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    void** items = (void**)((uint8_t*)arr + 0x20);
    for (int32_t i = 0; i < len; i++) {
        void* r = items[i];
        if (!is_unity_obj_alive(r) || is_vfx_renderer(r)) continue;
        int is_en = 1;
        if (g_m_rend_get_en) {
            void* ee = NULL;
            void* eb = s_runtime_invoke(g_m_rend_get_en, r, NULL, &ee);
            if (!ee && eb) is_en = *(const uint8_t*)((const uint8_t*)eb + 0x10) ? 1 : 0;
        }
        if (!is_en) {
            uint8_t on = 1;
            void* sa[1] = { &on };
            void* es = NULL;
            s_runtime_invoke(g_m_rend_set_en, r, sa, &es);
        }
    }
}

static void* cb_find_special_board_prefab(void* pl) {
    if (!is_unity_obj_alive(pl) || !g_f_pl_msp_prefabs || !s_field_get_type ||
        !s_class_from_type || !s_class_is_valuetype || !s_class_get_fields ||
        !s_field_get_name || !s_field_get_offset || !s_field_get) return NULL;
    void* pft = s_field_get_type(g_f_pl_msp_prefabs);
    void* pfc = pft ? s_class_from_type(pft) : NULL;
    if (!pfc) return NULL;
    int is_vt = s_class_is_valuetype(pfc) ? 1 : 0;
    uint8_t vbuf[512];
    memset(vbuf, 0, sizeof(vbuf));
    void* pref_obj = NULL;
    if (!is_vt) {
        s_field_get(pl, g_f_pl_msp_prefabs, &pref_obj);
        if (!pref_obj) return NULL;
    } else {
        int32_t sz = s_class_instance_size ? s_class_instance_size(pfc) : 0;
        int32_t hdr = (int32_t)(2 * sizeof(void*));
        if (sz < hdr || (sz - hdr) > (int32_t)sizeof(vbuf)) return NULL;
        s_field_get(pl, g_f_pl_msp_prefabs, vbuf);
    }
    void* iter = NULL;
    void* sf = NULL;
    while ((sf = s_class_get_fields(pfc, &iter)) != NULL) {
        const char* fn = s_field_get_name(sf);
        if (!fn || !str_contains_ci(fn, "special") ||
            (!str_contains_ci(fn, "board") && !str_contains_ci(fn, "skate"))) continue;
        if (!is_field_unity_obj_ref(sf)) continue;
        void* fobj = NULL;
        if (!is_vt) {
            s_field_get(pref_obj, sf, &fobj);
        } else {
            size_t raw_off = s_field_get_offset(sf);
            size_t hdr = 2 * sizeof(void*);
            if (raw_off >= hdr && (raw_off - hdr) + sizeof(void*) <= sizeof(vbuf)) {
                memcpy(&fobj, vbuf + (raw_off - hdr), sizeof(void*));
            }
        }
        if (is_unity_obj_alive(fobj)) return cb_obj_to_go(fobj);
    }
    return NULL;
}

/* Ensures MoveStyle.SPECIAL_SKATEBOARD (4) has a visible board. */
static void cb_ensure_special_skateboard(void* pl, void* cv) {
    if (!is_unity_obj_alive(pl) || !is_unity_obj_alive(cv) || !g_f_pl_move_style || !s_field_get) return;
    int32_t ms = -1;
    s_field_get(pl, g_f_pl_move_style, &ms);
    if (ms != 4 /* MoveStyle.SPECIAL_SKATEBOARD */) return;
    if (!g_f_cv_move_style_props || !s_object_get_class || !s_class_get_field) return;
    void* msp = cb_get_ref_field(cv, g_f_cv_move_style_props);
    if (!is_obj_alive(msp)) return;
    void* mk = s_object_get_class(msp);
    void* f_spec = s_class_get_field(mk, "specialSkateBoard");
    if (!f_spec) f_spec = s_class_get_field(mk, "specialSkateboard");
    void* f_sk = s_class_get_field(mk, "skateboard");
    void* spec_go = f_spec ? cb_obj_to_go(cb_get_ref_field(msp, f_spec)) : NULL;
    void* sk_go = f_sk ? cb_obj_to_go(cb_get_ref_field(msp, f_sk)) : NULL;

    void* sk_bone_tf = NULL;
    if (s_class_get_fields && s_field_get_name) {
        void* cvk = s_object_get_class(cv);
        void* iter = NULL;
        void* f = NULL;
        while ((f = s_class_get_fields(cvk, &iter)) != NULL) {
            const char* fn = s_field_get_name(f);
            if (fn && str_contains_ci(fn, "skateboard") && !cb_field_is_valuetype(f)) {
                sk_bone_tf = cb_get_go_tf(cb_get_ref_field(cv, f));
                if (is_unity_obj_alive(sk_bone_tf)) break;
            }
        }
    }
    if (!is_unity_obj_alive(sk_bone_tf) && is_unity_obj_alive(sk_go) && g_m_tf_get_parent) {
        void* sk_tf = cb_get_go_tf(sk_go);
        if (is_unity_obj_alive(sk_tf)) {
            void* ep = NULL;
            void* par = s_runtime_invoke(g_m_tf_get_parent, sk_tf, NULL, &ep);
            if (!ep && is_unity_obj_alive(par)) sk_bone_tf = par;
        }
    }

    const char* mode = NULL;
    if (is_unity_obj_alive(spec_go)) {
        if (cb_go_get_bool(g_m_go_get_active_self, spec_go) == 0 && g_m_go_set_active) {
            uint8_t on = 1; void* sa[1] = { &on }; void* e = NULL;
            s_runtime_invoke(g_m_go_set_active, spec_go, sa, &e);
        }
        cb_enable_non_vfx_rends(spec_go);
        mode = "native";
    } else if (!g_cb_spec_skate_tried && f_spec && g_m_uobj_inst1 && is_unity_obj_alive(sk_bone_tf) && s_field_set) {
        g_cb_spec_skate_tried = 1;
        void* src_prefab = NULL;
        const char* src_kind = NULL;
        if (is_unity_obj_alive(g_cb_orig_cv) && g_cb_orig_cv != cv) {
            void* o_msp = cb_get_ref_field(g_cb_orig_cv, g_f_cv_move_style_props);
            if (is_obj_alive(o_msp)) {
                void* o_go = cb_obj_to_go(cb_get_ref_field(o_msp, f_spec));
                if (is_unity_obj_alive(o_go)) { src_prefab = o_go; src_kind = "inst_orig"; }
            }
        }
        if (!src_prefab) {
            void* pf_go = cb_find_special_board_prefab(pl);
            if (is_unity_obj_alive(pf_go)) { src_prefab = pf_go; src_kind = "inst_prefab"; }
        }
        if (is_unity_obj_alive(src_prefab)) {
            void* ia[1] = { src_prefab }; void* ie = NULL;
            void* inst = s_runtime_invoke(g_m_uobj_inst1, NULL, ia, &ie);
            if (!ie && is_unity_obj_alive(inst)) {
                void* itf = cb_get_go_tf(inst);
                if (is_unity_obj_alive(itf)) {
                    if (g_m_tf_set_parent) {
                        uint8_t ws = 0; void* pa[2] = { sk_bone_tf, &ws }; void* pe = NULL;
                        s_runtime_invoke(g_m_tf_set_parent, itf, pa, &pe);
                    }
                    Vec3 p0 = {0.0f, 0.0f, 0.0f}, s1 = {1.0f, 1.0f, 1.0f};
                    Quat q0 = {0.0f, 0.0f, 0.0f, 1.0f};
                    void* ptf = cb_get_go_tf(src_prefab);
                    if (is_unity_obj_alive(ptf)) {
                        Vec3 tp; Quat tq; Vec3 ts;
                        if (tf_get_vec3(g_m_tf_get_lpos, ptf, &tp)) p0 = tp;
                        if (tf_get_quat(g_m_tf_get_lrot, ptf, &tq)) q0 = tq;
                        if (tf_get_vec3(g_m_tf_get_lscale, ptf, &ts) &&
                            ts.x > 0.05f && ts.y > 0.05f && ts.z > 0.05f) s1 = ts;
                    }
                    if (g_m_tf_set_lpos) { void* a1[1] = { &p0 }; void* e1 = NULL; s_runtime_invoke(g_m_tf_set_lpos, itf, a1, &e1); }
                    if (g_m_tf_set_lrot) { void* a1[1] = { &q0 }; void* e1 = NULL; s_runtime_invoke(g_m_tf_set_lrot, itf, a1, &e1); }
                    if (g_m_tf_set_lscale) { void* a1[1] = { &s1 }; void* e1 = NULL; s_runtime_invoke(g_m_tf_set_lscale, itf, a1, &e1); }
                    void* cv_go = cb_obj_to_go(cv);
                    if (is_unity_obj_alive(cv_go) && g_m_go_get_layer) {
                        void* le = NULL;
                        void* lb = s_runtime_invoke(g_m_go_get_layer, cv_go, NULL, &le);
                        if (!le && lb) set_layer_recursive(itf, *(const int32_t*)((const uint8_t*)lb + 0x10), 0);
                    }
                }
                s_field_set(msp, f_spec, inst);
                if (g_m_go_set_active) {
                    uint8_t on = 1; void* sa[1] = { &on }; void* se = NULL;
                    s_runtime_invoke(g_m_go_set_active, inst, sa, &se);
                }
                cb_enable_non_vfx_rends(inst);
                spec_go = inst;
                mode = src_kind;
            }
        }
    }

    if (!is_unity_obj_alive(spec_go) && is_unity_obj_alive(sk_go)) {
        if (is_unity_obj_alive(sk_bone_tf)) {
            void* bgo = cb_obj_to_go(sk_bone_tf);
            if (is_unity_obj_alive(bgo) && cb_go_get_bool(g_m_go_get_active_self, bgo) == 0 && g_m_go_set_active) {
                uint8_t on = 1; void* sa[1] = { &on }; void* e = NULL;
                s_runtime_invoke(g_m_go_set_active, bgo, sa, &e);
            }
        }
        if (cb_go_get_bool(g_m_go_get_active_self, sk_go) == 0 && g_m_go_set_active) {
            uint8_t on = 1; void* sa[1] = { &on }; void* e = NULL;
            s_runtime_invoke(g_m_go_set_active, sk_go, sa, &e);
        }
        cb_enable_non_vfx_rends(sk_go);
        mode = "fb_skateboard";
    }

    if (mode && !g_cb_spec_skate_fix_logged) {
        g_cb_spec_skate_fix_logged = 1;
        void* show_go = is_unity_obj_alive(spec_go) ? spec_go : sk_go;
        char snm[64] = "?";
        if (is_unity_obj_alive(show_go)) get_obj_name_safe(show_go, snm, sizeof(snm));
        diag_log("SPEC_SKATE_FIX", "mode=%s go='%s' act=%d/%d",
                 mode, snm,
                 cb_go_get_bool(g_m_go_get_active_self, show_go),
                 cb_go_get_bool(g_m_go_get_active_hier, show_go));
    }
}

static void log_cb_skateboard_pos_once(void* pl, void* cv, int32_t ms) {
    if ((ms != 2 && ms != 4) || g_cb_board_pos_cnt >= 6) return;
    if (!is_unity_obj_alive(pl) || !is_unity_obj_alive(cv) || !g_f_cv_move_style_props) return;
    int32_t cur_anim = 0;
    if (g_f_pl_cur_anim) s_field_get(pl, g_f_pl_cur_anim, &cur_anim);
    for (int i = 0; i < g_cb_board_pos_cnt; i++) {
        if (g_cb_board_pos_ms[i] == ms && g_cb_board_pos_anims[i] == cur_anim) return;
    }
    uint64_t now = cb_mono_ms();
    if (g_cb_board_pos_last_ms != 0 && (now - g_cb_board_pos_last_ms) < 600ull) return;
    void* msp = cb_get_ref_field(cv, g_f_cv_move_style_props);
    if (!is_obj_alive(msp) || !s_object_get_class || !s_class_get_field) return;
    void* mk = s_object_get_class(msp);
    void* f_spec = s_class_get_field(mk, "specialSkateBoard");
    if (!f_spec) f_spec = s_class_get_field(mk, "specialSkateboard");
    void* f_sk = s_class_get_field(mk, "skateboard");
    void* spec_go = f_spec ? cb_obj_to_go(cb_get_ref_field(msp, f_spec)) : NULL;
    void* sk_go = f_sk ? cb_obj_to_go(cb_get_ref_field(msp, f_sk)) : NULL;
    void* bgo = (ms == 4 && is_unity_obj_alive(spec_go)) ? spec_go : sk_go;
    g_cb_board_pos_ms[g_cb_board_pos_cnt] = ms;
    g_cb_board_pos_anims[g_cb_board_pos_cnt] = cur_anim;
    g_cb_board_pos_cnt++;
    g_cb_board_pos_last_ms = now;
    if (!is_unity_obj_alive(bgo)) {
        diag_log("SKATEBOARD_POS", "ms=%d anim=%d board=NULL spec=%p sk=%p", (int)ms, (int)cur_anim, spec_go, sk_go);
        return;
    }
    char bn[64] = "?", pn[48] = "?";
    get_obj_name_safe(bgo, bn, sizeof(bn));
    void* btf = cb_get_go_tf(bgo);
    void* par = NULL;
    if (is_unity_obj_alive(btf) && g_m_tf_get_parent) {
        void* ep = NULL;
        par = s_runtime_invoke(g_m_tf_get_parent, btf, NULL, &ep);
        if (!ep && is_unity_obj_alive(par)) get_obj_name_safe(par, pn, sizeof(pn));
    }
    Vec3 lp = {0}, ls = {1,1,1}, wp = {0}, ws = {1,1,1}, pwp = {0}, pws = {1,1,1};
    Quat lr = {0,0,0,1}, wr = {0,0,0,1};
    if (is_unity_obj_alive(btf)) {
        tf_get_vec3(g_m_tf_get_lpos, btf, &lp);
        tf_get_quat(g_m_tf_get_lrot, btf, &lr);
        tf_get_vec3(g_m_tf_get_lscale, btf, &ls);
        tf_get_vec3(g_m_tf_get_pos, btf, &wp);
        tf_get_quat(g_m_tf_get_rot, btf, &wr);
        if (g_m_tf_get_lossy_scale) tf_get_vec3(g_m_tf_get_lossy_scale, btf, &ws);
    }
    if (is_unity_obj_alive(par)) {
        tf_get_vec3(g_m_tf_get_pos, par, &pwp);
        if (g_m_tf_get_lossy_scale) tf_get_vec3(g_m_tf_get_lossy_scale, par, &pws);
    }
    Vec3 b_up = quat_rotate_vec3(wr, (Vec3){ 0.0f, 1.0f, 0.0f });
    void* cv_tf = cb_get_go_tf(cv);
    Vec3 cv_p = {0};
    if (is_unity_obj_alive(cv_tf)) tf_get_vec3(g_m_tf_get_pos, cv_tf, &cv_p);
    float dFL = -1.0f, dFR = -1.0f, dyL = 0.0f, dyR = 0.0f, dHL = -1.0f, dHR = -1.0f, hips_y = 0.0f;
    void* fl = cb_get_ref_field(cv, g_f_cv_footl);
    void* fr = cb_get_ref_field(cv, g_f_cv_footr);
    void* n_anim = cb_get_ref_field(cv, g_f_cv_anim);
    void* hips_tf = get_anim_bone_safe(n_anim, 0 /* Hips */);
    Vec3 fpL = {0}, fpR = {0}, hpL = {0}, hpR = {0}, hpp = {0};
    if (is_unity_obj_alive(fl) && tf_get_vec3(g_m_tf_get_pos, fl, &fpL)) { dFL = vec3_len(vec3_sub(fpL, wp)); dyL = fpL.y - wp.y; }
    if (is_unity_obj_alive(fr) && tf_get_vec3(g_m_tf_get_pos, fr, &fpR)) { dFR = vec3_len(vec3_sub(fpR, wp)); dyR = fpR.y - wp.y; }
    if (is_unity_obj_alive(g_custom_hand_l_tf) && tf_get_vec3(g_m_tf_get_pos, g_custom_hand_l_tf, &hpL)) dHL = vec3_len(vec3_sub(hpL, wp));
    if (is_unity_obj_alive(g_custom_hand_r_tf) && tf_get_vec3(g_m_tf_get_pos, g_custom_hand_r_tf, &hpR)) dHR = vec3_len(vec3_sub(hpR, wp));
    if (is_unity_obj_alive(hips_tf) && tf_get_vec3(g_m_tf_get_pos, hips_tf, &hpp)) hips_y = hpp.y - cv_p.y;
    diag_log("SKATEBOARD_POS", "ms=%d anim=%d go='%s' act=%d/%d par='%s' lpos=(%.3f,%.3f,%.3f) lrot=(%.3f,%.3f,%.3f,%.3f) lsc=(%.2f,%.2f,%.2f) wsc=(%.2f,%.2f,%.2f) pws=(%.2f,%.2f,%.2f) by_cv=%.3f hips_y=%.3f b_up=%.2f dFL=%.3f(dy=%.3f) dFR=%.3f(dy=%.3f) dHL=%.3f dHR=%.3f",
             (int)ms, (int)cur_anim, bn,
             cb_go_get_bool(g_m_go_get_active_self, bgo),
             cb_go_get_bool(g_m_go_get_active_hier, bgo),
             pn, lp.x, lp.y, lp.z, lr.x, lr.y, lr.z, lr.w, ls.x, ls.y, ls.z, ws.x, ws.y, ws.z,
             pws.x, pws.y, pws.z, wp.y - cv_p.y, hips_y, b_up.y, dFL, dyL, dFR, dyR, dHL, dHR);
}

static void cb_normalize_board_scale(void* cv, int32_t ms) {
    if (!is_unity_obj_alive(cv) || !g_f_cv_move_style_props || !g_m_tf_get_parent ||
        !g_m_tf_get_lossy_scale || !g_m_tf_get_lscale || !g_m_tf_set_lscale) return;
    void* msp = cb_get_ref_field(cv, g_f_cv_move_style_props);
    if (!is_obj_alive(msp) || !s_object_get_class || !s_class_get_field) return;
    void* mk = s_object_get_class(msp);
    void* f_spec = s_class_get_field(mk, "specialSkateBoard");
    if (!f_spec) f_spec = s_class_get_field(mk, "specialSkateboard");
    void* f_sk = s_class_get_field(mk, "skateboard");
    void* spec_go = f_spec ? cb_obj_to_go(cb_get_ref_field(msp, f_spec)) : NULL;
    void* sk_go = f_sk ? cb_obj_to_go(cb_get_ref_field(msp, f_sk)) : NULL;
    void* bgo = (ms == 4 && is_unity_obj_alive(spec_go)) ? spec_go : sk_go;
    if (!is_unity_obj_alive(bgo)) return;
    void* btf = cb_get_go_tf(bgo);
    if (!is_unity_obj_alive(btf)) return;
    void* ep = NULL;
    void* par = s_runtime_invoke(g_m_tf_get_parent, btf, NULL, &ep);
    if (ep || !is_unity_obj_alive(par)) return;
    Vec3 pws = { 1.0f, 1.0f, 1.0f };
    if (!tf_get_vec3(g_m_tf_get_lossy_scale, par, &pws)) return;
    float pavg = (fabsf(pws.x) + fabsf(pws.y) + fabsf(pws.z)) * (1.0f / 3.0f);
    if (!isfinite(pavg) || pavg < 1e-4f || fabsf(pavg - 1.0f) < 0.02f) return;
    int uni = (fabsf(pws.x - pws.y) < 0.02f && fabsf(pws.x - pws.z) < 0.02f);
    float px = uni ? pavg : (fabsf(pws.x) > 1e-4f ? fabsf(pws.x) : 1.0f);
    float py = uni ? pavg : (fabsf(pws.y) > 1e-4f ? fabsf(pws.y) : 1.0f);
    float pz = uni ? pavg : (fabsf(pws.z) > 1e-4f ? fabsf(pws.z) : 1.0f);
    Vec3 ts = {
        clamp_scale_axis(1.0f / px),
        clamp_scale_axis(1.0f / py),
        clamp_scale_axis(1.0f / pz)
    };
    Vec3 cur_ls = { 1.0f, 1.0f, 1.0f };
    if (tf_get_vec3(g_m_tf_get_lscale, btf, &cur_ls)) {
        if (fabsf(cur_ls.x - ts.x) > 0.005f ||
            fabsf(cur_ls.y - ts.y) > 0.005f ||
            fabsf(cur_ls.z - ts.z) > 0.005f) {
            void* sa[1] = { &ts }; void* se = NULL;
            s_runtime_invoke(g_m_tf_set_lscale, btf, sa, &se);
        }
    }
}

static void apply_cb_special_skateboard_fallback(void) {
    if (!g_cb_swapped_active || !is_unity_obj_alive(g_cb_swap_pl) || !is_unity_obj_alive(g_cb_new_cv)) return;
    if (g_f_pl_move_style && s_field_get) {
        int32_t ms = -1;
        s_field_get(g_cb_swap_pl, g_f_pl_move_style, &ms);
        if (ms == 4) cb_ensure_special_skateboard(g_cb_swap_pl, g_cb_new_cv);
        if (ms == 2 || ms == 4) {
            cb_normalize_board_scale(g_cb_new_cv, ms);
            log_cb_skateboard_pos_once(g_cb_swap_pl, g_cb_new_cv, ms);
        }
    } else {
        cb_ensure_special_skateboard(g_cb_swap_pl, g_cb_new_cv);
    }
}

/* Replicates CrewBoom CharacterPatches.InlineSkatesTransformPatch */
static void apply_cb_inline_skate_offsets(void) {
    if (!g_cb_swapped_active || !is_unity_obj_alive(g_cb_new_cv) || !is_unity_obj_alive(g_cb_swap_pl)) return;
    if (!g_f_pl_move_style || !s_field_get) return;
    int32_t ms = -1;
    s_field_get(g_cb_swap_pl, g_f_pl_move_style, &ms);
    if (ms != 3 /* MoveStyle.INLINE */) {
        if (g_cb_model_skate_lift_applied && is_unity_obj_alive(g_custom_prefab_go) && g_m_tf_set_lpos) {
            void* mtf = cb_get_go_tf(g_custom_prefab_go);
            if (is_unity_obj_alive(mtf)) {
                Vec3 mlp = {0.0f, 0.0f, 0.0f};
                tf_get_vec3(g_m_tf_get_lpos, mtf, &mlp);
                if (fabsf(mlp.y) > 0.0005f) {
                    mlp.y = 0.0f;
                    void* pa[1] = { &mlp }; void* pe = NULL;
                    s_runtime_invoke(g_m_tf_set_lpos, mtf, pa, &pe);
                }
            }
            g_cb_model_skate_lift_applied = 0;
        }
        return;
    }
    if (!is_unity_obj_alive(g_cb_skate_l_go) || !is_unity_obj_alive(g_cb_skate_r_go)) {
        cb_cache_inline_skate_offsets(g_cb_new_cv);
    }
    void* sl_tf = cb_get_go_tf(g_cb_skate_l_go);
    void* sr_tf = cb_get_go_tf(g_cb_skate_r_go);
    if (is_unity_obj_alive(g_cb_skate_off_l_tf) && is_unity_obj_alive(g_cb_skate_off_r_tf) &&
        is_unity_obj_alive(sl_tf) && is_unity_obj_alive(sr_tf)) {
        void* offs[2] = { g_cb_skate_off_l_tf, g_cb_skate_off_r_tf };
        void* dsts[2] = { sl_tf, sr_tf };
        for (int i = 0; i < 2; i++) {
            Vec3 lp, ls; Quat lr;
            if (tf_get_vec3(g_m_tf_get_lpos, offs[i], &lp) && g_m_tf_set_lpos) {
                void* a[1] = { &lp }; void* e = NULL; s_runtime_invoke(g_m_tf_set_lpos, dsts[i], a, &e);
            }
            if (tf_get_quat(g_m_tf_get_lrot, offs[i], &lr) && g_m_tf_set_lrot) {
                void* a[1] = { &lr }; void* e = NULL; s_runtime_invoke(g_m_tf_set_lrot, dsts[i], a, &e);
            }
            if (tf_get_vec3(g_m_tf_get_lscale, offs[i], &ls) && g_m_tf_set_lscale) {
                void* a[1] = { &ls }; void* e = NULL; s_runtime_invoke(g_m_tf_set_lscale, dsts[i], a, &e);
            }
        }
        if (!g_cb_skate_off_logged) {
            g_cb_skate_off_logged = 1;
            diag_log("CB_SWAP", "inline skateOffset L/R applied");
        }
    } else if (is_unity_obj_alive(sl_tf) && is_unity_obj_alive(sr_tf) && g_m_tf_set_lrot && g_m_tf_get_parent) {
        /* Universal fallback for rigs without skateOffsetL/R (e.g. Mixamo):
           1) align skate mesh to vanilla (foot->toes, up) basis (wheels down, toes forward),
           2) compensate parent lossyScale so skates stay vanilla 1.0x size (not character scale),
           3) apply vanilla local offset (if any) + one-shot standing ground clearance so wheels sit on the floor. */
        void* n_cv_tf = cb_get_go_tf(g_cb_new_cv);
        Quat n_cv_q = { 0.0f, 0.0f, 0.0f, 1.0f };
        Vec3 n_cv_p = { 0.0f, 0.0f, 0.0f };
        if (is_unity_obj_alive(n_cv_tf) && tf_get_quat(g_m_tf_get_rot, n_cv_tf, &n_cv_q)) {
            tf_get_vec3(g_m_tf_get_pos, n_cv_tf, &n_cv_p);
            Vec3 cv_up = quat_rotate_vec3(n_cv_q, (Vec3){ 0.0f, 1.0f, 0.0f });
            Quat inv_n_cv = cb_quat_conj(n_cv_q);
            void* dsts[2] = { sl_tf, sr_tf };
            void* sgos[2] = { g_cb_skate_l_go, g_cb_skate_r_go };
            void* n_anim = cb_get_ref_field(g_cb_new_cv, g_f_cv_anim);
            static const int32_t toe_ids[2] = { 19 /* LeftToes */, 20 /* RightToes */ };
            static const char* side_nm[2] = { "L", "R" };
            for (int i = 0; i < 2; i++) {
                if (!g_cb_orig_skate_ok[i]) continue;
                void* ep = NULL;
                void* n_foot = s_runtime_invoke(g_m_tf_get_parent, dsts[i], NULL, &ep);
                if (ep || !is_unity_obj_alive(n_foot)) continue;
                Vec3 pws = { 1.0f, 1.0f, 1.0f };
                float px = 1.0f, py = 1.0f, pz = 1.0f;
                if (g_m_tf_get_lossy_scale && tf_get_vec3(g_m_tf_get_lossy_scale, n_foot, &pws)) {
                    float pavg = (fabsf(pws.x) + fabsf(pws.y) + fabsf(pws.z)) * (1.0f / 3.0f);
                    if (!isfinite(pavg) || pavg < 1e-4f) pavg = 1.0f;
                    int uni = (fabsf(pws.x - pws.y) < 0.02f && fabsf(pws.x - pws.z) < 0.02f);
                    px = uni ? pavg : (fabsf(pws.x) > 1e-4f ? fabsf(pws.x) : 1.0f);
                    py = uni ? pavg : (fabsf(pws.y) > 1e-4f ? fabsf(pws.y) : 1.0f);
                    pz = uni ? pavg : (fabsf(pws.z) > 1e-4f ? fabsf(pws.z) : 1.0f);
                }
                if (!g_cb_skate_fb_applied[i] || g_cb_skate_fb_tf[i] != dsts[i]) {
                    void* n_toe = get_anim_bone_safe(n_anim, toe_ids[i]);
                    if (!is_unity_obj_alive(n_toe)) n_toe = cb_find_tf_substr_ci(n_foot, "toe", NULL, 0);
                    if (!is_unity_obj_alive(n_toe)) continue;
                    Vec3 n_fw, n_tw;
                    Quat n_fq;
                    if (!tf_get_vec3(g_m_tf_get_pos, n_foot, &n_fw) ||
                        !tf_get_vec3(g_m_tf_get_pos, n_toe, &n_tw) ||
                        !tf_get_quat(g_m_tf_get_rot, n_foot, &n_fq)) continue;
                    Vec3 n_d_cv = quat_rotate_vec3(inv_n_cv, vec3_sub(n_tw, n_fw));
                    Quat n_basis = { 0.0f, 0.0f, 0.0f, 1.0f };
                    if (!cb_make_foot_basis(n_d_cv, 0.70f, &n_basis)) continue;
                    Quat n_sk_cv = quat_mul(n_basis, g_cb_orig_skate_rel_q[i]);
                    Quat n_ft_cv = quat_mul(inv_n_cv, n_fq);
                    Quat target_lq = quat_mul(cb_quat_conj(n_ft_cv), n_sk_cv);
                    g_cb_skate_fb_q[i] = target_lq;
                    g_cb_skate_fb_tf[i] = dsts[i];
                    g_cb_skate_fb_applied[i] = 1;
                    g_cb_skate_fb_lpos_init[i] = 0;
                    g_cb_skate_fb_lpos_ok[i] = 0;
                    g_cb_skate_fb_frames[i] = 0;
                    Vec3 ows = g_cb_orig_skate_ws[i];
                    Vec3 ts = {
                        clamp_scale_axis(ows.x / px),
                        clamp_scale_axis(ows.y / py),
                        clamp_scale_axis(ows.z / pz)
                    };
                    g_cb_skate_fb_lsc[i] = ts;
                    g_cb_skate_fb_lsc_ok[i] = 1;
                    void* sa[1] = { &target_lq }; void* se = NULL;
                    s_runtime_invoke(g_m_tf_set_lrot, dsts[i], sa, &se);
                    if (g_m_tf_set_lscale) {
                        void* lsa[1] = { &ts }; void* lse = NULL;
                        s_runtime_invoke(g_m_tf_set_lscale, dsts[i], lsa, &lse);
                    }
                    if (g_cb_orig_skate_has_lpos[i] && g_m_tf_set_lpos) {
                        Quat q_rel_b = quat_mul(n_basis, cb_quat_conj(g_cb_orig_skate_basis_q[i]));
                        Vec3 d_sk_cv = quat_rotate_vec3(q_rel_b, g_cb_orig_skate_d_cv[i]);
                        Vec3 init_lp = quat_rotate_vec3(cb_quat_conj(n_ft_cv), d_sk_cv);
                        init_lp.x /= px; init_lp.y /= py; init_lp.z /= pz;
                        if (isfinite(init_lp.x) && isfinite(init_lp.y) && isfinite(init_lp.z) && vec3_len(init_lp) < 0.40f) {
                            void* pa[1] = { &init_lp }; void* pe = NULL;
                            s_runtime_invoke(g_m_tf_set_lpos, dsts[i], pa, &pe);
                            g_cb_skate_fb_lpos[i] = init_lp;
                            g_cb_skate_fb_lpos_init[i] = 1;
                        }
                    }
                    if (!g_cb_skate_fb_logged[i]) {
                        g_cb_skate_fb_logged[i] = 1;
                        Quat rwr = {0.0f,0.0f,0.0f,1.0f};
                        tf_get_quat(g_m_tf_get_rot, dsts[i], &rwr);
                        Vec3 rf = quat_rotate_vec3(rwr, (Vec3){0.0f,0.0f,1.0f});
                        Vec3 ru = quat_rotate_vec3(rwr, (Vec3){0.0f,1.0f,0.0f});
                        diag_log("SKATE_FB", "%s applied lrot=(%.3f,%.3f,%.3f,%.3f) lsc=(%.3f,%.3f,%.3f) pws=(%.2f,%.2f,%.2f) o_ws=(%.2f,%.2f,%.2f) d_cv=(%.3f,%.3f,%.3f) wfwd=(%.2f,%.2f,%.2f) wup=(%.2f,%.2f,%.2f)",
                                 side_nm[i], target_lq.x, target_lq.y, target_lq.z, target_lq.w,
                                 ts.x, ts.y, ts.z, pws.x, pws.y, pws.z, ows.x, ows.y, ows.z,
                                 n_d_cv.x, n_d_cv.y, n_d_cv.z,
                                 rf.x, rf.y, rf.z, ru.x, ru.y, ru.z);
                    }
                } else {
                    Quat cur_lq = {0.0f,0.0f,0.0f,1.0f};
                    if (tf_get_quat(g_m_tf_get_lrot, dsts[i], &cur_lq)) {
                        float dd = fabsf(cur_lq.x * g_cb_skate_fb_q[i].x + cur_lq.y * g_cb_skate_fb_q[i].y +
                                         cur_lq.z * g_cb_skate_fb_q[i].z + cur_lq.w * g_cb_skate_fb_q[i].w);
                        if (dd < 0.999f) {
                            void* sa[1] = { &g_cb_skate_fb_q[i] }; void* se = NULL;
                            s_runtime_invoke(g_m_tf_set_lrot, dsts[i], sa, &se);
                        }
                    }
                    if (g_cb_skate_fb_lsc_ok[i] && g_m_tf_set_lscale) {
                        Vec3 cur_ls = {1.0f, 1.0f, 1.0f};
                        if (tf_get_vec3(g_m_tf_get_lscale, dsts[i], &cur_ls)) {
                            if (fabsf(cur_ls.x - g_cb_skate_fb_lsc[i].x) > 0.005f ||
                                fabsf(cur_ls.y - g_cb_skate_fb_lsc[i].y) > 0.005f ||
                                fabsf(cur_ls.z - g_cb_skate_fb_lsc[i].z) > 0.005f) {
                                void* lsa[1] = { &g_cb_skate_fb_lsc[i] }; void* lse = NULL;
                                s_runtime_invoke(g_m_tf_set_lscale, dsts[i], lsa, &lse);
                            }
                        }
                    }
                    if (g_cb_skate_fb_lpos_init[i] && g_m_tf_set_lpos) {
                        Vec3 cur_lp = {0.0f, 0.0f, 0.0f};
                        if (tf_get_vec3(g_m_tf_get_lpos, dsts[i], &cur_lp) &&
                            vec3_len(vec3_sub(cur_lp, g_cb_skate_fb_lpos[i])) > 0.002f) {
                            void* pa[1] = { &g_cb_skate_fb_lpos[i] }; void* pe = NULL;
                            s_runtime_invoke(g_m_tf_set_lpos, dsts[i], pa, &pe);
                        }
                    }
                    if (g_cb_skate_fb_frames[i] < 10) g_cb_skate_fb_frames[i]++;
                }
            }
            /* Lift model_tf (character + shoes + skates together) when standing upright & calm
               so green wheels sit on top of the floor without pushing skates through shoes. */
            void* mtf = cb_get_go_tf(g_custom_prefab_go);
            if (is_unity_obj_alive(mtf) && g_m_tf_set_lpos) {
                if (g_cb_model_skate_lift > 0.002f) {
                    Vec3 mlp = {0.0f, 0.0f, 0.0f};
                    if (tf_get_vec3(g_m_tf_get_lpos, mtf, &mlp) &&
                        fabsf(mlp.y - g_cb_model_skate_lift) > 0.001f) {
                        mlp.y = g_cb_model_skate_lift;
                        void* pa[1] = { &mlp }; void* pe = NULL;
                        s_runtime_invoke(g_m_tf_set_lpos, mtf, pa, &pe);
                    }
                    g_cb_model_skate_lift_applied = 1;
                }
                Vec3 mw = n_cv_p;
                tf_get_vec3(g_m_tf_get_pos, mtf, &mw);
                void* epl = NULL; void* epr = NULL;
                void* fl_tf = s_runtime_invoke(g_m_tf_get_parent, sl_tf, NULL, &epl);
                void* fr_tf = s_runtime_invoke(g_m_tf_get_parent, sr_tf, NULL, &epr);
                if (!epl && !epr && is_unity_obj_alive(fl_tf) && is_unity_obj_alive(fr_tf) &&
                    g_cb_skate_fb_frames[0] >= 1 && g_cb_skate_fb_frames[1] >= 1) {
                    void* tl_tf = get_anim_bone_safe(n_anim, toe_ids[0]);
                    void* tr_tf = get_anim_bone_safe(n_anim, toe_ids[1]);
                    if (!is_unity_obj_alive(tl_tf)) tl_tf = cb_find_tf_substr_ci(fl_tf, "toe", NULL, 0);
                    if (!is_unity_obj_alive(tr_tf)) tr_tf = cb_find_tf_substr_ci(fr_tf, "toe", NULL, 0);
                    Vec3 fwL = {0}, fwR = {0}, twL = {0}, twR = {0};
                    if (is_unity_obj_alive(tl_tf) && is_unity_obj_alive(tr_tf) &&
                        tf_get_vec3(g_m_tf_get_pos, fl_tf, &fwL) &&
                        tf_get_vec3(g_m_tf_get_pos, fr_tf, &fwR) &&
                        tf_get_vec3(g_m_tf_get_pos, tl_tf, &twL) &&
                        tf_get_vec3(g_m_tf_get_pos, tr_tf, &twR)) {
                        Vec3 dL = quat_rotate_vec3(inv_n_cv, vec3_sub(twL, fwL));
                        Vec3 dR = quat_rotate_vec3(inv_n_cv, vec3_sub(twR, fwR));
                        float lenL = vec3_len(dL), lenR = vec3_len(dR);
                        float ayL = (lenL > 0.03f) ? fabsf(dL.y / lenL) : 1.0f;
                        float ayR = (lenR > 0.03f) ? fabsf(dR.y / lenR) : 1.0f;
                        float fhL = fwL.y - n_cv_p.y, fhR = fwR.y - n_cv_p.y;
                        float thL = twL.y - n_cv_p.y, thR = twR.y - n_cv_p.y;
                        float lfhL = fwL.y - mw.y, lfhR = fwR.y - mw.y;
                        float min_lfh = (lfhL < lfhR) ? lfhL : lfhR;
                        int upright_level = (cv_up.y > 0.96f &&
                                             lenL > 0.03f && lenR > 0.03f &&
                                             ayL < 0.72f && ayR < 0.72f &&
                                             fhL > -0.05f && fhL < 0.30f &&
                                             fhR > -0.05f && fhR < 0.30f &&
                                             thL > -0.05f && thL < 0.16f &&
                                             thR > -0.05f && thR < 0.16f &&
                                             fabsf(fwL.y - fwR.y) < 0.09f);
                        if (upright_level) {
                            if (fabsf(lfhL - g_cb_skate_lift_prev_lfh[0]) < 0.008f &&
                                fabsf(lfhR - g_cb_skate_lift_prev_lfh[1]) < 0.008f) {
                                g_cb_skate_lift_calm++;
                            } else {
                                g_cb_skate_lift_calm = 1;
                            }
                            g_cb_skate_lift_prev_lfh[0] = lfhL;
                            g_cb_skate_lift_prev_lfh[1] = lfhR;
                            uint8_t feet_ik = 0;
                            if (g_f_cv_feet_ik) s_field_get(g_cb_new_cv, g_f_cv_feet_ik, &feet_ik);
                            int do_rechk = (g_cb_skate_lift_have_bounds && !g_cb_skate_rechk_done &&
                                            g_cb_skate_lift_updates < 4 && g_cb_skate_lift_calm >= 8);
                            if (g_cb_skate_lift_calm >= 5 &&
                                (!g_cb_skate_lift_have_bounds || do_rechk ||
                                 (g_cb_skate_lift_updates < 4 && min_lfh < g_cb_skate_lift_measured_lfh - 0.015f))) {
                                if (do_rechk) g_cb_skate_rechk_done = 1;
                                float minL = 0.0f, maxL = 0.0f, minR = 0.0f, maxR = 0.0f;
                                const char* srcL = "none";
                                const char* srcR = "none";
                                int okL = cb_go_get_min_max_y(sgos[0], &minL, &maxL, 0, &srcL) &&
                                          (maxL - minL) > 0.04f && (maxL - minL) < 0.70f;
                                int okR = cb_go_get_min_max_y(sgos[1], &minR, &maxR, 1, &srcR) &&
                                          (maxR - minR) > 0.04f && (maxR - minR) < 0.70f;
                                if (okL || okR) {
                                    float min_y = (okL && okR) ? ((minL < minR) ? minL : minR) : (okL ? minL : minR);
                                    const char* used_src = okL ? srcL : srcR;
                                    int have_o_sink = (okL && g_cb_orig_skate_bot_ok[0]) || (okR && g_cb_orig_skate_bot_ok[1]);
                                    float o_sink_ref = 0.0f;
                                    if (okL && okR && g_cb_orig_skate_bot_ok[0] && g_cb_orig_skate_bot_ok[1]) {
                                        o_sink_ref = (g_cb_orig_skate_sink[0] > g_cb_orig_skate_sink[1]) ? g_cb_orig_skate_sink[0] : g_cb_orig_skate_sink[1];
                                    } else if (okL && g_cb_orig_skate_bot_ok[0]) {
                                        o_sink_ref = g_cb_orig_skate_sink[0];
                                    } else if (okR && g_cb_orig_skate_bot_ok[1]) {
                                        o_sink_ref = g_cb_orig_skate_sink[1];
                                    }
                                    float o_fh_ref = 0.0f;
                                    if (g_cb_orig_skate_ok[0] && g_cb_orig_skate_ok[1]) {
                                        o_fh_ref = fminf(g_cb_orig_skate_fh[0], g_cb_orig_skate_fh[1]);
                                    } else if (g_cb_orig_skate_ok[0]) {
                                        o_fh_ref = g_cb_orig_skate_fh[0];
                                    } else if (g_cb_orig_skate_ok[1]) {
                                        o_fh_ref = g_cb_orig_skate_fh[1];
                                    }
                                    const char* lift_mode = "raw";
                                    float extra = 0.0f;
                                    if (have_o_sink) {
                                        extra = (n_cv_p.y - o_sink_ref) - min_y;
                                        lift_mode = "orig_sink";
                                    } else if (o_fh_ref > 0.05f && o_fh_ref < 0.25f) {
                                        extra = o_fh_ref - fminf(fhL, fhR);
                                        lift_mode = "orig_fh";
                                    } else {
                                        extra = n_cv_p.y - min_y;
                                        lift_mode = "raw";
                                    }
                                    int first = !g_cb_skate_lift_have_bounds;
                                    if (first || fabsf(extra) > 0.006f) {
                                        float new_lift = g_cb_model_skate_lift + extra;
                                        if (new_lift < 0.0f) new_lift = 0.0f;
                                        if (new_lift > 0.12f) new_lift = 0.12f;
                                        g_cb_model_skate_lift = new_lift;
                                        g_cb_skate_lift_have_bounds = 1;
                                        g_cb_skate_lift_measured_lfh = min_lfh;
                                        g_cb_skate_lift_updates++;
                                        g_cb_skate_lift_chk_frames = 0;
                                        Vec3 mlp = {0.0f, 0.0f, 0.0f};
                                        tf_get_vec3(g_m_tf_get_lpos, mtf, &mlp);
                                        mlp.y = (new_lift > 0.002f) ? new_lift : 0.0f;
                                        void* pa[1] = { &mlp }; void* pe = NULL;
                                        s_runtime_invoke(g_m_tf_set_lpos, mtf, pa, &pe);
                                        g_cb_model_skate_lift_applied = (new_lift > 0.002f) ? 1 : 0;
                                        diag_log("SKATE_LIFT", "src=%s mode=%s upd=%d ok=%d/%d lift=%.3f extra=%.3f o_sink=%.3f o_fh=%.3f minL=%.3f maxL=%.3f minR=%.3f maxR=%.3f cv_y=%.3f fh=(%.3f,%.3f) th=(%.3f,%.3f) lfh=(%.3f,%.3f) ik=%d",
                                                 used_src, lift_mode, g_cb_skate_lift_updates, okL, okR, new_lift, extra, o_sink_ref, o_fh_ref,
                                                 minL, maxL, minR, maxR, n_cv_p.y,
                                                 fhL, fhR, thL, thR, lfhL, lfhR, (int)feet_ik);
                                    }
                                } else if (!g_cb_skate_fb_lift_logged[0]) {
                                    g_cb_skate_fb_lift_logged[0] = 1;
                                    diag_log("SKATE_LIFT", "src=fail minL=%.3f maxL=%.3f minR=%.3f maxR=%.3f cv_y=%.3f fh=(%.3f,%.3f) th=(%.3f,%.3f) ik=%d",
                                             minL, maxL, minR, maxR, n_cv_p.y, fhL, fhR, thL, thR, (int)feet_ik);
                                }
                            } else if (g_cb_skate_lift_have_bounds && g_cb_model_skate_lift > 0.002f &&
                                       !g_cb_skate_lift_chk_logged && g_cb_skate_lift_calm >= 3) {
                                g_cb_skate_lift_chk_frames++;
                                if (g_cb_skate_lift_chk_frames >= 12) {
                                    g_cb_skate_lift_chk_logged = 1;
                                    float cminL = 0.0f, cmaxL = 0.0f, cminR = 0.0f, cmaxR = 0.0f;
                                    const char* csrcL = "none";
                                    const char* csrcR = "none";
                                    int cokL = cb_go_get_min_max_y(sgos[0], &cminL, &cmaxL, -1, &csrcL);
                                    int cokR = cb_go_get_min_max_y(sgos[1], &cminR, &cmaxR, -1, &csrcR);
                                    float cmin = (cokL && cokR) ? ((cminL < cminR) ? cminL : cminR) : (cokL ? cminL : cminR);
                                    const char* csrc = cokL ? csrcL : csrcR;
                                    Vec3 mlp = {0.0f, 0.0f, 0.0f};
                                    tf_get_vec3(g_m_tf_get_lpos, mtf, &mlp);
                                    diag_log("SKATE_LIFT_CHK", "src=%s model_ly=%.3f lift=%.3f min_y=%.3f cv_y=%.3f sink_now=%.3f lfh=(%.3f,%.3f) ik=%d",
                                             csrc, mlp.y, g_cb_model_skate_lift, cmin, n_cv_p.y, n_cv_p.y - cmin, lfhL, lfhR, (int)feet_ik);
                                }
                            }
                        } else {
                            g_cb_skate_lift_calm = 0;
                        }
                    }
                }
            }
        }
    }
    log_cb_skate_diag_once(sl_tf, sr_tf);
}

static void cb_cache_bmx_bars_tf(void) {
    if (is_unity_obj_alive(g_cb_bmx_bars_tf) || !is_unity_obj_alive(g_cb_new_cv)) return;
    void* msp = cb_get_ref_field(g_cb_new_cv, g_f_cv_move_style_props);
    if (!is_obj_alive(msp) || !s_object_get_class || !s_class_get_field) return;
    void* mk = s_object_get_class(msp);
    void* f_hb = s_class_get_field(mk, "bmxHandlebars");
    if (!f_hb) return;
    void* obj = cb_get_ref_field(msp, f_hb);
    void* tf = cb_get_go_tf(obj);
    if (is_unity_obj_alive(tf)) g_cb_bmx_bars_tf = tf;
}

/* [PATCH:bmx-restore-native-ik] */
/* Restore pure native CharacterVisual BMX IK (matching pre-2e91bce / PC CrewBoom).
   Elbow swivel overrides added in 2e91bce/b4ddfcd/3492259 caused inward pinning
   and 0<->60 deg snaps during pedaling. Keep read-only diagnostics only. */
static int cb_apply_one_bmx_elbow_tuck(int side, void* upper_tf, void* lower_tf, void* hand_tf,
                                       Vec3 cv_fwd, Vec3 cv_up, Vec3 cv_right,
                                       int ik_active, int have_bars, Vec3 bars_pos,
                                       float* out_du_before, float* out_du_after,
                                       float* out_swiv_deg, float* out_drift, float* out_bar_d,
                                       float* out_weight) {
    (void)cv_fwd;
    (void)cv_right;
    (void)ik_active;
    if (out_du_before) *out_du_before = 9.0f;
    if (out_du_after) *out_du_after = 9.0f;
    if (out_swiv_deg) *out_swiv_deg = 0.0f;
    if (out_drift) *out_drift = 0.0f;
    if (out_bar_d) *out_bar_d = -1.0f;
    if (out_weight) *out_weight = 0.0f;
    if (!is_unity_obj_alive(upper_tf) || !is_unity_obj_alive(lower_tf) || !is_unity_obj_alive(hand_tf)) return 0;
    if (!g_m_tf_get_pos) return 0;
    Vec3 S, E, W;
    if (!tf_get_vec3(g_m_tf_get_pos, upper_tf, &S) ||
        !tf_get_vec3(g_m_tf_get_pos, lower_tf, &E) ||
        !tf_get_vec3(g_m_tf_get_pos, hand_tf, &W)) return 0;
    float bar_d = have_bars ? vec3_len(vec3_sub(W, bars_pos)) : -1.0f;
    if (out_bar_d) *out_bar_d = bar_d;
    Vec3 sw = vec3_sub(W, S);
    float d_sw = vec3_len(sw);
    float l1 = vec3_len(vec3_sub(E, S));
    float l2 = vec3_len(vec3_sub(W, E));
    if (!isfinite(d_sw) || !isfinite(l1) || !isfinite(l2) || l1 < 0.05f || l2 < 0.05f || d_sw < 0.08f) return 0;
    Vec3 chord = vec3_scale(sw, 1.0f / d_sw);
    Vec3 se = vec3_sub(E, S);
    Vec3 p = vec3_sub(se, vec3_scale(chord, vec3_dot(se, chord)));
    float plen = vec3_len(p);
    if (!isfinite(plen) || plen < 0.01f) return 0;
    float dot_up = vec3_dot(vec3_scale(p, 1.0f / plen), cv_up);
    if (out_du_before) *out_du_before = dot_up;
    if (out_du_after) *out_du_after = dot_up;
    if (!g_cb_bmx_elbow_logged[side]) {
        g_cb_bmx_elbow_logged[side] = 1;
        diag_log("BMX_ELBOW", "%s native_ik_only dot_up=%.2f l1=%.3f l2=%.3f d_sw=%.3f bar_d=%.3f",
                 side == 0 ? "L" : "R", dot_up, l1, l2, d_sw, bar_d);
    }
    return 0;
}

static void apply_cb_bmx_elbow_tuck(void) {
    if (!g_cb_swapped_active || !is_unity_obj_alive(g_cb_new_cv) || !is_unity_obj_alive(g_cb_swap_pl)) return;
    if (!g_f_pl_move_style || !s_field_get) return;
    int32_t ms = -1;
    s_field_get(g_cb_swap_pl, g_f_pl_move_style, &ms);
    if (ms != 1 /* MoveStyle.BMX */) return;
    void* cv_tf = cb_get_go_tf(g_cb_new_cv);
    Quat cv_q = { 0.0f, 0.0f, 0.0f, 1.0f };
    if (!is_unity_obj_alive(cv_tf) || !tf_get_quat(g_m_tf_get_rot, cv_tf, &cv_q)) return;
    Vec3 cv_fwd   = quat_rotate_vec3(cv_q, (Vec3){ 0.0f, 0.0f, 1.0f });
    Vec3 cv_up    = quat_rotate_vec3(cv_q, (Vec3){ 0.0f, 1.0f, 0.0f });
    Vec3 cv_right = quat_rotate_vec3(cv_q, (Vec3){ 1.0f, 0.0f, 0.0f });
    uint8_t ik_l = 1, ik_r = 1, ik_f = 1;
    if (g_f_cv_hand_ik_l) s_field_get(g_cb_new_cv, g_f_cv_hand_ik_l, &ik_l);
    if (g_f_cv_hand_ik_r) s_field_get(g_cb_new_cv, g_f_cv_hand_ik_r, &ik_r);
    if (g_f_cv_feet_ik)   s_field_get(g_cb_new_cv, g_f_cv_feet_ik,   &ik_f);
    cb_cache_bmx_bars_tf();
    int have_bars = 0;
    Vec3 bars_pos = { 0.0f, 0.0f, 0.0f };
    if (is_unity_obj_alive(g_cb_bmx_bars_tf) && tf_get_vec3(g_m_tf_get_pos, g_cb_bmx_bars_tf, &bars_pos)) {
        have_bars = 1;
    }
    float duL_b = 9.0f, duL_a = 9.0f, swL = 0.0f, wdL = 0.0f, bdL = -1.0f, wtL = 0.0f;
    float duR_b = 9.0f, duR_a = 9.0f, swR = 0.0f, wdR = 0.0f, bdR = -1.0f, wtR = 0.0f;
    cb_apply_one_bmx_elbow_tuck(0, g_custom_l_upper_tf, g_custom_l_lower_tf, g_custom_hand_l_tf,
                                cv_fwd, cv_up, cv_right, ik_l ? 1 : 0, have_bars, bars_pos,
                                &duL_b, &duL_a, &swL, &wdL, &bdL, &wtL);
    cb_apply_one_bmx_elbow_tuck(1, g_custom_r_upper_tf, g_custom_r_lower_tf, g_custom_hand_r_tf,
                                cv_fwd, cv_up, cv_right, ik_r ? 1 : 0, have_bars, bars_pos,
                                &duR_b, &duR_a, &swR, &wdR, &bdR, &wtR);
    if (g_cb_bmx_state_logs < 12) {
        uint64_t now = cb_mono_ms();
        int asym = (ik_l != ik_r) || (have_bars && bdL >= 0.0f && bdR >= 0.0f && fabsf(bdL - bdR) > 0.15f);
        uint64_t gap = asym ? 800ull : 1500ull;
        if (g_cb_bmx_last_log_ms == 0 || (now - g_cb_bmx_last_log_ms) >= gap) {
            g_cb_bmx_last_log_ms = now;
            g_cb_bmx_state_logs++;
            int32_t cur_anim = 0;
            if (g_f_pl_cur_anim) s_field_get(g_cb_swap_pl, g_f_pl_cur_anim, &cur_anim);
            float hyL = 0.0f, hyR = 0.0f;
            Vec3 hp = {0}, hl = {0}, hr = {0};
            void* head_tf = g_f_pl_head_tf ? cb_get_ref_field(g_cb_swap_pl, g_f_pl_head_tf) : NULL;
            if (is_unity_obj_alive(head_tf) && tf_get_vec3(g_m_tf_get_pos, head_tf, &hp)) {
                if (is_unity_obj_alive(g_custom_hand_l_tf) && tf_get_vec3(g_m_tf_get_pos, g_custom_hand_l_tf, &hl)) hyL = hl.y - hp.y;
                if (is_unity_obj_alive(g_custom_hand_r_tf) && tf_get_vec3(g_m_tf_get_pos, g_custom_hand_r_tf, &hr)) hyR = hr.y - hp.y;
            }
            diag_log("BMX_STATE", "anim=%d ik=%d/%d/%d bar_d=(%.2f,%.2f) h_vs_head=(%.2f,%.2f) duL=(%.2f->%.2f) duR=(%.2f->%.2f) w=(%.2f,%.2f) sw=(%.1f,%.1f) wd=(%.4f,%.4f)",
                     (int)cur_anim, ik_l ? 1 : 0, ik_r ? 1 : 0, ik_f ? 1 : 0,
                     bdL, bdR, hyL, hyR, duL_b, duL_a, duR_b, duR_a, wtL, wtR, swL, swR, wdL, wdR);
        }
    }
}

static void cb_restore_bmx_bone_scale(void) {
    if (!g_cb_bmx_scale_applied) return;
    for (int i = 0; i < 7; i++) {
        void* bt = g_cb_bmx_bone_tfs[i];
        if (g_cb_bmx_is_root[i] && is_unity_obj_alive(bt)) {
            if (g_m_tf_set_lscale) {
                Vec3 s1 = { 1.0f, 1.0f, 1.0f };
                void* sa[1] = { &s1 }; void* se = NULL;
                s_runtime_invoke(g_m_tf_set_lscale, bt, sa, &se);
            }
            if (g_cb_bmx_prev_lp_ok[i] && g_m_tf_get_lpos && g_m_tf_set_lpos) {
                Vec3 cur_lp = { 0.0f, 0.0f, 0.0f };
                if (tf_get_vec3(g_m_tf_get_lpos, bt, &cur_lp) &&
                    vec3_len(vec3_sub(cur_lp, g_cb_bmx_prev_lp[i])) < 0.001f) {
                    void* pa[1] = { &g_cb_bmx_last_raw_lp[i] }; void* pe = NULL;
                    s_runtime_invoke(g_m_tf_set_lpos, bt, pa, &pe);
                }
            }
        }
        g_cb_bmx_prev_lp_ok[i] = 0;
    }
    g_cb_bmx_scale_applied = 0;
}

static void cb_cache_bmx_bones(void) {
    static const char* const k_bmx_fields[7] = {
        "bmxFrame", "bmxHandlebars", "bmxWheelF", "bmxWheelR",
        "bmxGear", "bmxPedalL", "bmxPedalR"
    };
    g_cb_bmx_cache_ok = 0;
    for (int i = 0; i < 7; i++) {
        g_cb_bmx_bone_tfs[i] = NULL;
        g_cb_bmx_clone_tfs[i] = NULL;
        g_cb_bmx_is_root[i] = 0;
        g_cb_bmx_prev_lp_ok[i] = 0;
    }
    if (!is_unity_obj_alive(g_cb_new_cv) || !g_f_cv_move_style_props || !g_m_tf_get_parent) return;
    void* msp = cb_get_ref_field(g_cb_new_cv, g_f_cv_move_style_props);
    if (!is_obj_alive(msp) || !s_object_get_class || !s_class_get_field) return;
    void* mk = s_object_get_class(msp);
    int found = 0;
    for (int i = 0; i < 7; i++) {
        void* f = s_class_get_field(mk, k_bmx_fields[i]);
        if (!f) continue;
        void* ctf = cb_get_go_tf(cb_get_ref_field(msp, f));
        if (!is_unity_obj_alive(ctf)) continue;
        void* ep = NULL;
        void* bone = s_runtime_invoke(g_m_tf_get_parent, ctf, NULL, &ep);
        if (ep || !is_unity_obj_alive(bone)) continue;
        g_cb_bmx_clone_tfs[i] = ctf;
        g_cb_bmx_bone_tfs[i] = bone;
        found++;
    }
    if (found == 0) return;
    for (int i = 0; i < 7; i++) {
        if (!is_unity_obj_alive(g_cb_bmx_bone_tfs[i])) continue;
        int has_anc = 0;
        for (int j = 0; j < 7; j++) {
            if (j == i || !is_unity_obj_alive(g_cb_bmx_bone_tfs[j])) continue;
            if (is_tf_descendant_of(g_cb_bmx_bone_tfs[i], g_cb_bmx_bone_tfs[j])) {
                has_anc = 1;
                break;
            }
        }
        g_cb_bmx_is_root[i] = has_anc ? 0 : 1;
    }
    g_cb_bmx_cache_ok = 1;
}

static void apply_cb_bmx_vanilla_scale(void) {
    if (!g_cb_swapped_active || !is_unity_obj_alive(g_cb_new_cv) || !is_unity_obj_alive(g_cb_swap_pl)) return;
    if (!g_f_pl_move_style || !s_field_get) return;
    int32_t ms = -1;
    s_field_get(g_cb_swap_pl, g_f_pl_move_style, &ms);
    if (ms != 1 /* MoveStyle.BMX */) {
        cb_restore_bmx_bone_scale();
        return;
    }
    if (!g_m_tf_get_parent || !g_m_tf_get_lossy_scale || !g_m_tf_get_lscale ||
        !g_m_tf_set_lscale || !g_m_tf_get_lpos || !g_m_tf_set_lpos) return;
    if (!g_cb_bmx_cache_ok || !is_unity_obj_alive(g_cb_bmx_bone_tfs[0])) {
        cb_cache_bmx_bones();
        if (!g_cb_bmx_cache_ok) return;
    }
    int did_any = 0;
    Vec3 log_pws = { 1.0f, 1.0f, 1.0f };
    Vec3 log_ls = { 1.0f, 1.0f, 1.0f };
    Vec3 log_raw_lp = { 0.0f, 0.0f, 0.0f };
    Vec3 log_new_lp = { 0.0f, 0.0f, 0.0f };
    int log_lp_changed = 0;
    unsigned roots_mask = 0u, desc_mask = 0u;
    for (int i = 0; i < 7; i++) {
        void* bt = g_cb_bmx_bone_tfs[i];
        if (!is_unity_obj_alive(bt)) continue;
        if (!g_cb_bmx_is_root[i]) { desc_mask |= (1u << i); continue; }
        roots_mask |= (1u << i);
        void* ep = NULL;
        void* par = s_runtime_invoke(g_m_tf_get_parent, bt, NULL, &ep);
        if (ep || !is_unity_obj_alive(par)) continue;
        Vec3 pws = { 1.0f, 1.0f, 1.0f };
        if (!tf_get_vec3(g_m_tf_get_lossy_scale, par, &pws)) continue;
        float pavg = (fabsf(pws.x) + fabsf(pws.y) + fabsf(pws.z)) * (1.0f / 3.0f);
        if (!isfinite(pavg) || pavg < 1e-4f || fabsf(pavg - 1.0f) < 0.02f) continue;
        int uni = (fabsf(pws.x - pws.y) < 0.02f && fabsf(pws.x - pws.z) < 0.02f);
        float px = uni ? pavg : (fabsf(pws.x) > 1e-4f ? fabsf(pws.x) : 1.0f);
        float py = uni ? pavg : (fabsf(pws.y) > 1e-4f ? fabsf(pws.y) : 1.0f);
        float pz = uni ? pavg : (fabsf(pws.z) > 1e-4f ? fabsf(pws.z) : 1.0f);
        Vec3 ts = {
            clamp_scale_axis(1.0f / px),
            clamp_scale_axis(1.0f / py),
            clamp_scale_axis(1.0f / pz)
        };
        Vec3 cur_ls = { 1.0f, 1.0f, 1.0f };
        if (tf_get_vec3(g_m_tf_get_lscale, bt, &cur_ls)) {
            if (fabsf(cur_ls.x - ts.x) > 0.005f ||
                fabsf(cur_ls.y - ts.y) > 0.005f ||
                fabsf(cur_ls.z - ts.z) > 0.005f) {
                void* sa[1] = { &ts }; void* se = NULL;
                s_runtime_invoke(g_m_tf_set_lscale, bt, sa, &se);
            }
        }
        Vec3 cur_lp = { 0.0f, 0.0f, 0.0f };
        if (tf_get_vec3(g_m_tf_get_lpos, bt, &cur_lp) && vec3_len(cur_lp) < 5.0f) {
            int need_div = !g_cb_bmx_prev_lp_ok[i] ||
                           vec3_len(vec3_sub(cur_lp, g_cb_bmx_prev_lp[i])) > 0.0005f;
            if (need_div) {
                Vec3 new_lp = { cur_lp.x / px, cur_lp.y / py, cur_lp.z / pz };
                if (isfinite(new_lp.x) && isfinite(new_lp.y) && isfinite(new_lp.z)) {
                    void* pa[1] = { &new_lp }; void* pe = NULL;
                    s_runtime_invoke(g_m_tf_set_lpos, bt, pa, &pe);
                    if (!pe) {
                        g_cb_bmx_last_raw_lp[i] = cur_lp;
                        g_cb_bmx_prev_lp[i] = new_lp;
                        g_cb_bmx_prev_lp_ok[i] = 1;
                        if (i == 0) {
                            log_raw_lp = cur_lp;
                            log_new_lp = new_lp;
                            log_lp_changed = 1;
                        }
                    }
                }
            }
        }
        if (i == 0) {
            log_pws = pws;
            log_ls = ts;
        }
        did_any = 1;
    }
    if (did_any) {
        g_cb_bmx_scale_applied = 1;
        if (!g_cb_bmx_scale_logged && log_lp_changed) {
            g_cb_bmx_scale_logged = 1;
            char fpar[48] = "none";
            if (is_unity_obj_alive(g_cb_bmx_bone_tfs[0])) {
                cb_tf_parent_name(g_cb_bmx_bone_tfs[0], fpar, sizeof(fpar));
            }
            Vec3 ws0 = { 1.0f, 1.0f, 1.0f }, cv_p = { 0.0f, 0.0f, 0.0f };
            void* cv_tf = cb_get_go_tf(g_cb_new_cv);
            if (is_unity_obj_alive(cv_tf)) tf_get_vec3(g_m_tf_get_pos, cv_tf, &cv_p);
            if (is_unity_obj_alive(g_cb_bmx_bone_tfs[0])) tf_get_vec3(g_m_tf_get_lossy_scale, g_cb_bmx_bone_tfs[0], &ws0);
            Vec3 pf = {0}, ph = {0}, pwf = {0}, pwr = {0}, ppL = {0}, hl = {0}, hr = {0}, fl = {0}, hips = {0};
            if (is_unity_obj_alive(g_cb_bmx_clone_tfs[0])) tf_get_vec3(g_m_tf_get_pos, g_cb_bmx_clone_tfs[0], &pf);
            if (is_unity_obj_alive(g_cb_bmx_clone_tfs[1])) tf_get_vec3(g_m_tf_get_pos, g_cb_bmx_clone_tfs[1], &ph);
            if (is_unity_obj_alive(g_cb_bmx_clone_tfs[2])) tf_get_vec3(g_m_tf_get_pos, g_cb_bmx_clone_tfs[2], &pwf);
            if (is_unity_obj_alive(g_cb_bmx_clone_tfs[3])) tf_get_vec3(g_m_tf_get_pos, g_cb_bmx_clone_tfs[3], &pwr);
            if (is_unity_obj_alive(g_cb_bmx_clone_tfs[5])) tf_get_vec3(g_m_tf_get_pos, g_cb_bmx_clone_tfs[5], &ppL);
            if (is_unity_obj_alive(g_custom_hand_l_tf)) tf_get_vec3(g_m_tf_get_pos, g_custom_hand_l_tf, &hl);
            if (is_unity_obj_alive(g_custom_hand_r_tf)) tf_get_vec3(g_m_tf_get_pos, g_custom_hand_r_tf, &hr);
            void* cv_fl = cb_get_ref_field(g_cb_new_cv, g_f_cv_footl);
            if (is_unity_obj_alive(cv_fl)) tf_get_vec3(g_m_tf_get_pos, cv_fl, &fl);
            void* n_anim = cb_get_ref_field(g_cb_new_cv, g_f_cv_anim);
            void* hips_tf = get_anim_bone_safe(n_anim, 0 /* Hips */);
            if (is_unity_obj_alive(hips_tf)) tf_get_vec3(g_m_tf_get_pos, hips_tf, &hips);
            float wb = vec3_len(vec3_sub(pwf, pwr));
            Quat cv_q0 = { 0.0f, 0.0f, 0.0f, 1.0f };
            if (is_unity_obj_alive(cv_tf)) tf_get_quat(g_m_tf_get_rot, cv_tf, &cv_q0);
            Vec3 hdf = quat_rotate_vec3(cb_quat_conj(cv_q0), vec3_sub(hips, pf));
            diag_log("BMX_SCALE", "par='%s' roots=0x%x desc=0x%x pws=(%.3f,%.3f,%.3f) lsc=(%.3f,%.3f,%.3f) wsc=(%.3f,%.3f,%.3f) lp=(%.3f,%.3f,%.3f)->(%.3f,%.3f,%.3f) wb=%.3f cv_y=%.3f hips=%.3f frame=%.3f hips_d_frame=(%.3f,%.3f,%.3f) wf=%.3f wr=%.3f bars=%.3f hL=%.3f hR=%.3f fL=%.3f pL=%.3f",
                     fpar, roots_mask, desc_mask,
                     log_pws.x, log_pws.y, log_pws.z,
                     log_ls.x, log_ls.y, log_ls.z,
                     ws0.x, ws0.y, ws0.z,
                     log_raw_lp.x, log_raw_lp.y, log_raw_lp.z,
                     log_new_lp.x, log_new_lp.y, log_new_lp.z,
                     wb, cv_p.y,
                     hips.y - cv_p.y, pf.y - cv_p.y, hdf.x, hdf.y, hdf.z, pwf.y - cv_p.y, pwr.y - cv_p.y,
                     ph.y - cv_p.y, hl.y - cv_p.y, hr.y - cv_p.y, fl.y - cv_p.y, ppL.y - cv_p.y);
        }
    }
}

static void cb_clear_swap_handles(void) {
    if (s_gchandle_free && g_cb_orig_cv_gc) { s_gchandle_free(g_cb_orig_cv_gc); g_cb_orig_cv_gc = 0; }
    if (s_gchandle_free && g_cb_orig_cv_go_gc) { s_gchandle_free(g_cb_orig_cv_go_gc); g_cb_orig_cv_go_gc = 0; }
    if (s_gchandle_free && g_cb_new_cv_gc) { s_gchandle_free(g_cb_new_cv_gc); g_cb_new_cv_gc = 0; }
    if (s_gchandle_free && g_cb_new_cv_go_gc) { s_gchandle_free(g_cb_new_cv_go_gc); g_cb_new_cv_go_gc = 0; }
    g_cb_swapped_active = 0;
    g_cb_swap_pl = NULL;
    g_cb_orig_cv = NULL;
    g_cb_orig_cv_go = NULL;
    g_cb_new_cv = NULL;
    g_cb_new_cv_go = NULL;
    g_cb_orig_visual_tf = NULL;
    g_cb_orig_anim = NULL;
    g_cb_orig_head_tf = NULL;
    g_cb_orig_phone_dir = NULL;
    g_cb_orig_char_mesh = NULL;
    g_cb_orig_is_girl = 0;
    g_cb_orig_hth = 0.0f;
    g_cb_orig_bp_trail = NULL;
    g_cb_orig_bp_w = 0.0f;
    g_cb_orig_bp_t = 0.0f;
    g_cb_orig_spray_ps = NULL;
    g_cb_orig_ring_ps = NULL;
    g_cb_skate_off_l_tf = NULL;
    g_cb_skate_off_r_tf = NULL;
    g_cb_skate_l_go = NULL;
    g_cb_skate_r_go = NULL;
    g_cb_skate_off_logged = 0;
    g_cb_bmx_rig_logged = 0;
    g_cb_skate_diag_logged = 0;
    g_cb_spec_skate_diag_logged = 0;
    g_cb_spec_skate_tried = 0;
    g_cb_spec_skate_fix_logged = 0;
    g_cb_model_skate_lift = 0.0f;
    g_cb_model_skate_lift_applied = 0;
    g_cb_skate_lift_have_bounds = 0;
    g_cb_skate_lift_measured_lfh = 99.0f;
    g_cb_skate_lift_calm = 0;
    g_cb_skate_lift_updates = 0;
    g_cb_skate_lift_chk_frames = 0;
    g_cb_skate_lift_chk_logged = 0;
    g_cb_jp_move_tf = NULL;
    g_cb_jp_back_tf = NULL;
    g_cb_jp_is_fallback = 0;
    g_cb_jp_base_up = 0.0f;
    g_cb_jp_base_back = 0.0f;
    g_cb_jp_logged = 0;
    g_cb_orig_jp_valid = 0;
    g_cb_jp_use_orig_off = 0;
    g_cb_orig_jp_rel_off = (Vec3){ 0.0f, 0.0f, 0.0f };
    g_cb_orig_jp_rel_rot = (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
    for (int ci = 0; ci < 3; ci++) {
        g_cb_orig_jp_child_ok[ci] = 0;
        g_cb_orig_jp_child_lr[ci] = (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
        g_cb_new_jp_child_tf[ci] = NULL;
    }
    g_cb_bmx_bars_tf = NULL;
    g_cb_bmx_state_logs = 0;
    g_cb_bmx_last_log_ms = 0;
    g_cb_bmx_scale_applied = 0;
    g_cb_bmx_scale_logged = 0;
    g_cb_bmx_cache_ok = 0;
    for (int bi = 0; bi < 7; bi++) {
        g_cb_bmx_bone_tfs[bi] = NULL;
        g_cb_bmx_clone_tfs[bi] = NULL;
        g_cb_bmx_is_root[bi] = 0;
        g_cb_bmx_prev_lp_ok[bi] = 0;
        g_cb_bmx_prev_lp[bi] = (Vec3){ 0.0f, 0.0f, 0.0f };
        g_cb_bmx_last_raw_lp[bi] = (Vec3){ 0.0f, 0.0f, 0.0f };
    }
    for (int si = 0; si < 2; si++) {
        g_cb_orig_skate_ok[si] = 0;
        g_cb_orig_skate_rel_q[si] = (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
        g_cb_orig_skate_basis_q[si] = (Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
        g_cb_orig_skate_ws[si] = (Vec3){ 1.0f, 1.0f, 1.0f };
        g_cb_orig_skate_fh[si] = 0.0f;
        g_cb_orig_skate_has_lpos[si] = 0;
        g_cb_orig_skate_d_cv[si] = (Vec3){ 0.0f, 0.0f, 0.0f };
        g_cb_orig_skate_bot_ok[si] = 0;
        g_cb_orig_skate_sink[si] = 0.0f;
        g_cb_orig_skate_drop[si] = 0.0f;
        g_cb_skate_fb_applied[si] = 0;
        g_cb_skate_fb_tf[si] = NULL;
        g_cb_skate_fb_lsc_ok[si] = 0;
        g_cb_skate_fb_lpos_init[si] = 0;
        g_cb_skate_fb_lpos_ok[si] = 0;
        g_cb_skate_fb_frames[si] = 0;
        g_cb_skate_fb_logged[si] = 0;
        g_cb_skate_fb_lift_logged[si] = 0;
        g_cb_skate_bounds_logged[si] = 0;
        g_cb_skate_mesh_logged[si] = 0;
        g_cb_skate_lift_prev_lfh[si] = -99.0f;
        g_cb_bmx_elbow_logged[si] = 0;
    }
    g_cb_orig_skate_sampled = 0;
    g_cb_board_pos_cnt = 0;
    g_cb_board_pos_last_ms = 0;
    for (int bi = 0; bi < 6; bi++) {
        g_cb_board_pos_ms[bi] = -1;
        g_cb_board_pos_anims[bi] = 0;
    }
    g_cb_skate_rechk_done = 0;
    for (int i = 0; i < g_cb_own_rend_count; i++) {
        if (s_gchandle_free && g_cb_own_rend_gcs[i]) {
            s_gchandle_free(g_cb_own_rend_gcs[i]);
        }
        g_cb_own_rend_gcs[i] = 0;
        g_cb_own_rends[i] = NULL;
    }
    g_cb_own_rend_count = 0;
}

static void cb_restore_orig_visual(void) {
    if (!g_cb_swapped_active) return;
    void* pl = g_cb_swap_pl;
    void* orig_cv = g_cb_orig_cv;
    void* orig_cv_go = g_cb_orig_cv_go;
    void* new_cv_go = g_cb_new_cv_go;
    int can_restore = (is_unity_obj_alive(pl) && is_unity_obj_alive(orig_cv) && is_unity_obj_alive(orig_cv_go));
    if (can_restore) {
        if (g_m_go_set_active) {
            uint8_t on = 1; void* a[1] = { &on }; void* e = NULL;
            s_runtime_invoke(g_m_go_set_active, orig_cv_go, a, &e);
        }
        if (g_f_pl_char_visual && s_field_set) s_field_set(pl, g_f_pl_char_visual, orig_cv);
        if (g_f_pl_visual_tf && s_field_set && is_unity_obj_alive(g_cb_orig_visual_tf)) s_field_set(pl, g_f_pl_visual_tf, g_cb_orig_visual_tf);
        if (g_f_pl_anim && s_field_set && is_unity_obj_alive(g_cb_orig_anim)) s_field_set(pl, g_f_pl_anim, g_cb_orig_anim);
        if (g_f_pl_head_tf && s_field_set && is_unity_obj_alive(g_cb_orig_head_tf)) s_field_set(pl, g_f_pl_head_tf, g_cb_orig_head_tf);
        if (g_f_pl_phone_dir && s_field_set && is_unity_obj_alive(g_cb_orig_phone_dir)) s_field_set(pl, g_f_pl_phone_dir, g_cb_orig_phone_dir);
        if (g_f_pl_char_mesh && s_field_set && is_unity_obj_alive(g_cb_orig_char_mesh)) s_field_set(pl, g_f_pl_char_mesh, g_cb_orig_char_mesh);
        if (g_f_pl_is_girl && s_field_set) { uint8_t ig = g_cb_orig_is_girl; s_field_set(pl, g_f_pl_is_girl, &ig); }
        if (g_f_pl_height_to_head && s_field_set && g_cb_orig_hth > 0.2f) { float h = g_cb_orig_hth; s_field_set(pl, g_f_pl_height_to_head, &h); }
        if (g_f_pl_boost_trail && s_field_set && is_unity_obj_alive(g_cb_orig_bp_trail)) s_field_set(pl, g_f_pl_boost_trail, g_cb_orig_bp_trail);
        if (g_f_pl_bp_trail_w && s_field_set) { float w = g_cb_orig_bp_w; s_field_set(pl, g_f_pl_bp_trail_w, &w); }
        if (g_f_pl_bp_trail_t && s_field_set) { float t = g_cb_orig_bp_t; s_field_set(pl, g_f_pl_bp_trail_t, &t); }
        if (g_f_pl_spray_ps && s_field_set && is_unity_obj_alive(g_cb_orig_spray_ps)) s_field_set(pl, g_f_pl_spray_ps, g_cb_orig_spray_ps);
        if (g_f_pl_ring_ps && s_field_set && is_unity_obj_alive(g_cb_orig_ring_ps)) s_field_set(pl, g_f_pl_ring_ps, g_cb_orig_ring_ps);
        if (g_m_pl_init_visual) {
            void* e = NULL;
            s_runtime_invoke(g_m_pl_init_visual, pl, NULL, &e);
        }
        diag_log("CB_SWAP", "restored original CharacterVisual %p", orig_cv);
    }
    void* dfn = g_m_uobj_destroy_imm1 ? g_m_uobj_destroy_imm1 : g_m_uobj_destroy1;
    if (dfn && is_unity_obj_alive(new_cv_go)) {
        void* a[1] = { new_cv_go }; void* e = NULL;
        s_runtime_invoke(dfn, NULL, a, &e);
    }
    cb_clear_swap_handles();
    /* g_custom_prefab_go lived inside new_cv_go — already destroyed above */
    if (s_gchandle_free && g_custom_prefab_gc) { s_gchandle_free(g_custom_prefab_gc); g_custom_prefab_gc = 0; }
    g_custom_prefab_go = NULL;
}

static void cb_invoke_prefab_init(void* method, void* cv, void* pl, void* field, int* out_ok) {
    *out_ok = 0;
    if (!method || !is_unity_obj_alive(cv) || !is_unity_obj_alive(pl) || !field || !s_field_get) return;
    uint8_t vbuf[256];
    memset(vbuf, 0, sizeof(vbuf));
    void* exc = NULL;
    if (cb_field_is_valuetype(field)) {
        s_field_get(pl, field, vbuf);
        void* a[1] = { vbuf };
        s_runtime_invoke(method, cv, a, &exc);
    } else {
        void* obj = NULL;
        s_field_get(pl, field, &obj);
        if (!is_obj_alive(obj)) return;
        void* a[1] = { obj };
        s_runtime_invoke(method, cv, a, &exc);
    }
    if (!exc) {
        *out_ok = 1;
    } else {
        char eb[128];
        format_il2cpp_exc(exc, eb, sizeof(eb));
        diag_log("CB_SWAP", "prefab_init exc: %s", eb);
    }
}

static void cb_set_receive_shadows_off(void* root_go) {
    if (!is_unity_obj_alive(root_go) || !g_t_skinned_rend || !g_m_go_get_comps_children || !g_m_rend_set_recv_sh) return;
    uint8_t inc = 1;
    void* a[2] = { g_t_skinned_rend, &inc };
    void* exc = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, root_go, a, &exc);
    if (exc || !arr) return;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    void** items = (void**)((uint8_t*)arr + 0x20);
    uint8_t off = 0;
    void* sa[1] = { &off };
    for (int32_t i = 0; i < len; i++) {
        if (is_unity_obj_alive(items[i])) {
            void* e2 = NULL;
            s_runtime_invoke(g_m_rend_set_recv_sh, items[i], sa, &e2);
        }
    }
}

static void cb_rollback_mats_from(int start_idx) {
    if (start_idx < 0) start_idx = 0;
    void* dfn = g_m_uobj_destroy_imm1 ? g_m_uobj_destroy_imm1 : g_m_uobj_destroy1;
    while (g_custom_mat_count > start_idx) {
        int i = --g_custom_mat_count;
        if (dfn && is_unity_obj_alive(g_custom_mats[i])) {
            void* a[1] = { g_custom_mats[i] };
            void* e = NULL;
            s_runtime_invoke(dfn, NULL, a, &e);
        }
        if (s_gchandle_free && g_custom_mat_gcs[i]) s_gchandle_free(g_custom_mat_gcs[i]);
        g_custom_mat_gcs[i] = 0;
        g_custom_mats[i] = NULL;
    }
}

static void cb_set_smr_offscreen(void* root_go) {
    if (!is_unity_obj_alive(root_go) || !g_t_skinned_rend || !g_m_go_get_comps_children || !g_m_smr_set_offscr) return;
    uint8_t inc = 1;
    void* a[2] = { g_t_skinned_rend, &inc };
    void* exc = NULL;
    void* arr = s_runtime_invoke(g_m_go_get_comps_children, root_go, a, &exc);
    if (exc || !arr) return;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    void** items = (void**)((uint8_t*)arr + 0x20);
    uint8_t on = 1;
    void* sa[1] = { &on };
    for (int32_t i = 0; i < len; i++) {
        if (is_unity_obj_alive(items[i])) {
            void* e2 = NULL;
            s_runtime_invoke(g_m_smr_set_offscr, items[i], sa, &e2);
        }
    }
}

/* Faithful port of LazyDuchess/LD-CrewBoom-Plugin:
   CustomCharacter.CreateVisual() + ConstructorCreateVisualPatch + PlayerStreamingComponent.UpdateCharacterModel().
   Returns 1 if full single-Animator CharacterVisual swap succeeded, 0 to fall back cleanly to legacy dual-Animator. */
static int try_crewboom_replace_player_visual(void* pl, void* orig_cv, void* orig_cv_go, void* orig_cv_tf,
                                              int32_t cv_layer, void* ab, void* prefab_asset,
                                              const SkinManifest* man, int outfit_idx,
                                              void* sh_ambient, void* sh_cutoff, const char* active_rends) {
    if (!s_object_new || !g_k_gameobject || !g_m_go_ctor1 || !g_m_go_add_comp || !g_t_cv ||
        !g_m_cv_init || !g_m_uobj_inst1 || !g_m_go_get_tf || !g_m_go_set_active ||
        !g_m_tf_set_parent || !g_f_pl_char_visual || !g_f_pl_anim || !g_f_pl_visual_tf ||
        !g_f_cv_anim || !s_field_set || !s_field_get) {
        diag_log("CB_SWAP", "fallback: missing core syms");
        return 0;
    }

    int32_t cur_char = 0;
    if (g_f_pl_char) s_field_get(pl, g_f_pl_char, &cur_char);

    void* anim_ctrl = cb_get_ref_field(pl, g_f_pl_anim_ctrl);
    if (!is_unity_obj_alive(anim_ctrl)) {
        void* orig_anim = cb_get_ref_field(orig_cv, g_f_cv_anim);
        if (is_unity_obj_alive(orig_anim) && g_m_anim_get_ctrl) {
            void* ec = NULL;
            void* ac = s_runtime_invoke(g_m_anim_get_ctrl, orig_anim, NULL, &ec);
            if (!ec && is_unity_obj_alive(ac)) anim_ctrl = ac;
        }
    }
    if (!is_unity_obj_alive(anim_ctrl)) {
        diag_log("CB_SWAP", "fallback: animatorController=NULL");
        return 0;
    }

    void* vis_parent = NULL;
    if (g_m_tf_get_parent) {
        void* ep = NULL;
        void* pt = s_runtime_invoke(g_m_tf_get_parent, orig_cv_tf, NULL, &ep);
        if (!ep && is_unity_obj_alive(pt)) vis_parent = pt;
    }
    void* pl_tf = cb_get_ref_field(pl, g_f_pl_tf);
    if (!is_unity_obj_alive(pl_tf)) pl_tf = cb_get_go_tf(pl);
    if (!is_unity_obj_alive(vis_parent) && is_unity_obj_alive(pl_tf) && g_m_tf_get_child) {
        int32_t z = 0; void* za[1] = { &z }; void* ec = NULL;
        void* ch = s_runtime_invoke(g_m_tf_get_child, pl_tf, za, &ec);
        if (!ec && is_unity_obj_alive(ch)) vis_parent = ch;
    }
    if (!is_unity_obj_alive(vis_parent)) {
        diag_log("CB_SWAP", "fallback: vis_parent=NULL");
        return 0;
    }

    uint8_t is_ai = 0;
    if (g_f_pl_is_ai) s_field_get(pl, g_f_pl_is_ai, &is_ai);
    uint8_t ik_on = is_ai ? 0 : 1;

    float ground_limit = 45.0f;
    void* motor = cb_get_ref_field(pl, g_f_pl_motor);
    if (is_obj_alive(motor) && s_object_get_class && s_class_get_field) {
        void* mk = s_object_get_class(motor);
        void* f_gd = s_class_get_field(mk, "groundDetection");
        if (f_gd) {
            void* gd = cb_get_ref_field(motor, f_gd);
            if (is_obj_alive(gd)) {
                void* gk = s_object_get_class(gd);
                void* f_gl = s_class_get_field(gk, "groundLimit");
                if (f_gl) {
                    float gl_tmp = 45.0f;
                    s_field_get(gd, f_gl, &gl_tmp);
                    if (isfinite(gl_tmp) && gl_tmp > 0.0f) ground_limit = gl_tmp;
                }
            }
        }
    }

    /* 1. CustomCharacter.CreateVisual(): empty wrapper GameObject (inactive) + instantiated CrewBoom prefab */
    set_crash_step("cb_swap_create_wrapper");
    void* wrapper = s_object_new(g_k_gameobject);
    if (!wrapper) {
        diag_log("CB_SWAP", "fallback: object_new(GameObject)=NULL");
        return 0;
    }
    void* wname = s_string_new ? s_string_new("CrewBoom Custom Visuals") : NULL;
    void* exc = NULL;
    if (wname) {
        void* ca[1] = { wname };
        s_runtime_invoke(g_m_go_ctor1, wrapper, ca, &exc);
    }
    if (exc || !is_unity_obj_alive(wrapper)) {
        diag_log("CB_SWAP", "fallback: wrapper ctor failed");
        return 0;
    }
    {
        uint8_t off = 0; void* sa[1] = { &off }; void* e2 = NULL;
        s_runtime_invoke(g_m_go_set_active, wrapper, sa, &e2);
    }
    void* wrap_tf = cb_get_go_tf(wrapper);
    void* dfn = g_m_uobj_destroy_imm1 ? g_m_uobj_destroy_imm1 : g_m_uobj_destroy1;
    if (!is_unity_obj_alive(wrap_tf)) {
        if (dfn) { void* da[1] = { wrapper }; void* ed = NULL; s_runtime_invoke(dfn, NULL, da, &ed); }
        diag_log("CB_SWAP", "fallback: wrap_tf=NULL");
        return 0;
    }

    set_crash_step("cb_swap_inst_model");
    void* ia[1] = { prefab_asset };
    exc = NULL;
    void* model = s_runtime_invoke(g_m_uobj_inst1, NULL, ia, &exc);
    if (exc || !is_unity_obj_alive(model)) {
        if (dfn) { void* da[1] = { wrapper }; void* ed = NULL; s_runtime_invoke(dfn, NULL, da, &ed); }
        diag_log("CB_SWAP", "fallback: instantiate model failed");
        return 0;
    }
    void* model_tf = cb_get_go_tf(model);
    if (is_unity_obj_alive(model_tf)) {
        uint8_t st = 0; void* pa[2] = { wrap_tf, &st }; void* e2 = NULL;
        s_runtime_invoke(g_m_tf_set_parent, model_tf, pa, &e2);
        Vec3 p0 = {0.0f, 0.0f, 0.0f};
        Quat q0 = {0.0f, 0.0f, 0.0f, 1.0f};
        Vec3 s1 = {1.0f, 1.0f, 1.0f};
        if (g_m_tf_set_lpos) { void* a1[1] = { &p0 }; void* e3 = NULL; s_runtime_invoke(g_m_tf_set_lpos, model_tf, a1, &e3); }
        if (g_m_tf_set_lrot) { void* a1[1] = { &q0 }; void* e3 = NULL; s_runtime_invoke(g_m_tf_set_lrot, model_tf, a1, &e3); }
        if (g_m_tf_set_lscale) { void* a1[1] = { &s1 }; void* e3 = NULL; s_runtime_invoke(g_m_tf_set_lscale, model_tf, a1, &e3); }
    }
    {
        uint8_t on = 1; void* sa[1] = { &on }; void* e2 = NULL;
        s_runtime_invoke(g_m_go_set_active, model, sa, &e2);
    }
    if (is_unity_obj_alive(model_tf)) set_layer_recursive(model_tf, cv_layer, 0);

    /* Ensure Humanoid Animator (PC CrewBoom requires Humanoid Animator!) */
    void* model_anim = NULL;
    if (g_t_animator && g_m_go_get_comp) {
        void* aa[1] = { g_t_animator }; void* ea = NULL;
        model_anim = s_runtime_invoke(g_m_go_get_comp, model, aa, &ea);
        if (ea || !is_unity_obj_alive(model_anim)) model_anim = NULL;
    }
    if (!model_anim && g_t_animator && g_m_go_get_comps_children) {
        uint8_t inc = 1; void* aa[2] = { g_t_animator, &inc }; void* ea = NULL;
        void* aarr = s_runtime_invoke(g_m_go_get_comps_children, model, aa, &ea);
        if (!ea && aarr && *(const int32_t*)((const uint8_t*)aarr + 0x18) > 0) {
            model_anim = ((void**)((uint8_t*)aarr + 0x20))[0];
        }
    }
    int is_human = 0;
    if (is_unity_obj_alive(model_anim) && g_m_anim_get_is_human) {
        void* eh = NULL;
        void* hbox = s_runtime_invoke(g_m_anim_get_is_human, model_anim, NULL, &eh);
        if (!eh && hbox && *(const uint8_t*)((const uint8_t*)hbox + 0x10) != 0) is_human = 1;
    }
    if (!is_human) {
        if (dfn) { void* da[1] = { wrapper }; void* ed = NULL; s_runtime_invoke(dfn, NULL, da, &ed); }
        diag_log("CB_SWAP", "fallback: non-humanoid animator=%p", model_anim);
        return 0;
    }
    if (g_m_anim_set_root_mot) {
        uint8_t off = 0; void* a1[1] = { &off }; void* e2 = NULL;
        s_runtime_invoke(g_m_anim_set_root_mot, model_anim, a1, &e2);
    }
    cb_set_receive_shadows_off(model);
    cb_set_smr_offscreen(model);
    /* Snapshot authored skin renderers BEFORE InitMoveStyleProps/InitVFX parent game props/VFX under model */
    void* own_rends[MAX_CB_OWN_RENDS];
    int own_rend_cnt = 0;
    if (g_t_renderer && g_m_go_get_comps_children) {
        uint8_t inc_own = 1;
        void* oa[2] = { g_t_renderer, &inc_own };
        void* eo = NULL;
        void* oarr = s_runtime_invoke(g_m_go_get_comps_children, model, oa, &eo);
        if (!eo && oarr) {
            int32_t olen = *(const int32_t*)((const uint8_t*)oarr + 0x18);
            void** oitems = (void**)((uint8_t*)oarr + 0x20);
            for (int32_t oi = 0; oi < olen && own_rend_cnt < MAX_CB_OWN_RENDS; oi++) {
                if (is_unity_obj_alive(oitems[oi])) {
                    own_rends[own_rend_cnt++] = oitems[oi];
                }
            }
        }
    }
    /* Pre-check head bone before cloning materials or replacing CharacterVisual */
    void* new_head = is_unity_obj_alive(model_tf) ? find_tf_by_name_ci(model_tf, NULL, "head", 0) : NULL;
    if (!is_unity_obj_alive(new_head)) new_head = get_anim_bone_safe(model_anim, 10 /* Head */);
    if (!is_unity_obj_alive(new_head)) {
        if (dfn) { void* da[1] = { wrapper }; void* ed = NULL; s_runtime_invoke(dfn, NULL, da, &ed); }
        diag_log("CB_SWAP", "fallback: missing head bone on custom rig");
        return 0;
    }
    void* new_phone_dir = is_unity_obj_alive(model_tf) ? find_tf_by_name_ci(model_tf, NULL, "phoneDirection", 0) : NULL;
    if (!is_unity_obj_alive(new_phone_dir)) new_phone_dir = new_head;

    int pre_mat_cnt = g_custom_mat_count;
    apply_outfit_and_mats_to_inst(model, ab, man, outfit_idx, sh_ambient, sh_cutoff, active_rends);

    /* Keep original height matching to vanilla character (e.g. Red) */
    {
        void* prev_ca = g_custom_anim;
        int prev_ih = g_anim_is_human;
        g_custom_anim = model_anim;
        g_anim_is_human = 1;
        auto_match_custom_scale_to_cv(pl, orig_cv, model_tf, orig_cv_tf);
        g_custom_anim = prev_ca;
        g_anim_is_human = prev_ih;
    }

    /* 2. ConstructorCreateVisualPatch: AddComponent<CharacterVisual>() + Init(...) + SetActive(true) */
    set_crash_step("cb_swap_add_cv");
    exc = NULL;
    void* aca[1] = { g_t_cv };
    void* new_cv = s_runtime_invoke(g_m_go_add_comp, wrapper, aca, &exc);
    if (exc || !is_unity_obj_alive(new_cv)) {
        char eb[128]; format_il2cpp_exc(exc, eb, sizeof(eb));
        cb_rollback_mats_from(pre_mat_cnt);
        if (dfn) { void* da[1] = { wrapper }; void* ed = NULL; s_runtime_invoke(dfn, NULL, da, &ed); }
        diag_log("CB_SWAP", "fallback: AddComponent<CharacterVisual> failed %s", eb);
        return 0;
    }

    set_crash_step("cb_swap_cv_init");
    exc = NULL;
    void* init_a[4] = { &cur_char, anim_ctrl, &ik_on, &ground_limit };
    s_runtime_invoke(g_m_cv_init, new_cv, init_a, &exc);
    if (exc) {
        char eb[128]; format_il2cpp_exc(exc, eb, sizeof(eb));
        cb_rollback_mats_from(pre_mat_cnt);
        if (dfn) { void* da[1] = { wrapper }; void* ed = NULL; s_runtime_invoke(dfn, NULL, da, &ed); }
        diag_log("CB_SWAP", "fallback: CharacterVisual.Init threw %s", eb);
        return 0;
    }

    {
        uint8_t on = 1; void* sa[1] = { &on }; void* e2 = NULL;
        s_runtime_invoke(g_m_go_set_active, wrapper, sa, &e2);
    }

    /* Ensure CharacterVisual.anim & mainRenderer are populated */
    void* new_anim = cb_get_ref_field(new_cv, g_f_cv_anim);
    if (!is_unity_obj_alive(new_anim)) {
        new_anim = model_anim;
        s_field_set(new_cv, g_f_cv_anim, new_anim);
    }
    if (g_m_behav_set_en) {
        uint8_t on = 1; void* ea[1] = { &on }; void* e2 = NULL;
        s_runtime_invoke(g_m_behav_set_en, new_anim, ea, &e2);
    }
    if (g_m_anim_set_root_mot) {
        uint8_t off = 0; void* a1[1] = { &off }; void* e2 = NULL;
        s_runtime_invoke(g_m_anim_set_root_mot, new_anim, a1, &e2);
    }
    if (g_m_anim_set_cull) {
        int32_t cm = 0; void* a1[1] = { &cm }; void* e2 = NULL;
        s_runtime_invoke(g_m_anim_set_cull, new_anim, a1, &e2);
    }
    if (g_m_anim_get_hscale && s_runtime_invoke) {
        float hs_new = -1.0f, hs_orig = -1.0f;
        int e_n = -1, e_o = -1;
        if (is_unity_obj_alive(new_anim)) {
            void* en = NULL;
            void* bn = s_runtime_invoke(g_m_anim_get_hscale, new_anim, NULL, &en);
            e_n = en ? 1 : (bn ? 0 : 2);
            if (!en && bn) hs_new = *(const float*)((const uint8_t*)bn + 0x10);
        }
        void* o_anim0 = cb_get_ref_field(orig_cv, g_f_cv_anim);
        if (is_unity_obj_alive(o_anim0)) {
            void* eo = NULL;
            void* bo = s_runtime_invoke(g_m_anim_get_hscale, o_anim0, NULL, &eo);
            e_o = eo ? 1 : (bo ? 0 : 2);
            if (!eo && bo) hs_orig = *(const float*)((const uint8_t*)bo + 0x10);
        }
        diag_log("CB_SWAP_HS", "hs_new=%.3f hs_orig=%.3f e_n=%d e_o=%d fn=%p",
                 hs_new, hs_orig, e_n, e_o, g_m_anim_get_hscale);
    }

    void* first_smr = cb_find_first_active_smr(model);
    void* cur_mr = cb_get_ref_field(new_cv, g_f_cv_main_rend);
    if (!is_unity_obj_alive(cur_mr) && is_unity_obj_alive(first_smr) && g_f_cv_main_rend) {
        s_field_set(new_cv, g_f_cv_main_rend, first_smr);
        cur_mr = first_smr;
    }

    /* Apply CrewBoom manifest flags: canBlink, freestyleAnim, bounceAnim */
    if (man && man->valid) {
        if (man->has_can_blink && g_f_cv_can_blink) {
            uint8_t nb = man->can_blink ? 1 : 0;
            s_field_set(new_cv, g_f_cv_can_blink, &nb);
        }
        if (man->has_freestyle_anim && man->freestyle_anim >= 0 && man->freestyle_anim < 32 &&
            g_m_cv_get_freestyle && g_f_cv_fs_hash) {
            int32_t fh = invoke_cv_anim_getter(g_m_cv_get_freestyle, new_cv, (int32_t)man->freestyle_anim);
            if (fh != 0) s_field_set(new_cv, g_f_cv_fs_hash, &fh);
        }
        if (man->has_bounce_anim && man->bounce_anim >= 0 && man->bounce_anim < 32 &&
            g_m_cv_get_bounce && g_f_cv_bn_hash) {
            int32_t bh = invoke_cv_anim_getter(g_m_cv_get_bounce, new_cv, (int32_t)man->bounce_anim);
            if (bh != 0) s_field_set(new_cv, g_f_cv_bn_hash, &bh);
        }
    }

    /* 3. PlayerStreamingComponent.UpdateCharacterModel(): save originals, deactivate old CV, reparent & bind new CV */
    set_crash_step("cb_swap_reparent");
    cb_clear_swap_handles();
    g_cb_swap_pl = pl;
    g_cb_orig_cv = orig_cv;
    g_cb_orig_cv_gc = s_gchandle_new ? s_gchandle_new(orig_cv, 0) : 0;
    g_cb_orig_cv_go = orig_cv_go;
    g_cb_orig_cv_go_gc = s_gchandle_new ? s_gchandle_new(orig_cv_go, 0) : 0;
    g_cb_new_cv = new_cv;
    g_cb_new_cv_gc = s_gchandle_new ? s_gchandle_new(new_cv, 0) : 0;
    g_cb_new_cv_go = wrapper;
    g_cb_new_cv_go_gc = s_gchandle_new ? s_gchandle_new(wrapper, 0) : 0;
    g_cb_orig_visual_tf = cb_get_ref_field(pl, g_f_pl_visual_tf);
    g_cb_orig_anim = cb_get_ref_field(pl, g_f_pl_anim);
    g_cb_orig_head_tf = cb_get_ref_field(pl, g_f_pl_head_tf);
    g_cb_orig_phone_dir = cb_get_ref_field(pl, g_f_pl_phone_dir);
    g_cb_orig_char_mesh = cb_get_ref_field(pl, g_f_pl_char_mesh);
    if (g_f_pl_is_girl) s_field_get(pl, g_f_pl_is_girl, &g_cb_orig_is_girl);
    if (g_f_pl_height_to_head) s_field_get(pl, g_f_pl_height_to_head, &g_cb_orig_hth);
    g_cb_orig_bp_trail = cb_get_ref_field(pl, g_f_pl_boost_trail);
    if (g_f_pl_bp_trail_w) s_field_get(pl, g_f_pl_bp_trail_w, &g_cb_orig_bp_w);
    if (g_f_pl_bp_trail_t) s_field_get(pl, g_f_pl_bp_trail_t, &g_cb_orig_bp_t);
    g_cb_orig_spray_ps = cb_get_ref_field(pl, g_f_pl_spray_ps);
    g_cb_orig_ring_ps = cb_get_ref_field(pl, g_f_pl_ring_ps);

    int32_t saved_cur_anim = 0;
    if (g_f_pl_cur_anim) s_field_get(pl, g_f_pl_cur_anim, &saved_cur_anim);
    uint8_t was_eq = 0;
    if (g_f_pl_using_eq_ms) s_field_get(pl, g_f_pl_using_eq_ms, &was_eq);
    int32_t eq_ms = 0;
    if (g_f_pl_move_style_eq) s_field_get(pl, g_f_pl_move_style_eq, &eq_ms);

    /* Sample vanilla CharacterVisual skate/BMX/board baselines while orig_cv_go is still active */
    cb_sample_orig_inline_skate_basis();
    cb_sample_orig_props_diag(orig_cv);

    /* Deactivate old vanilla CharacterVisual (kept intact for clean instant restore on skin disable) */
    {
        uint8_t off = 0; void* sa[1] = { &off }; void* e2 = NULL;
        s_runtime_invoke(g_m_go_set_active, orig_cv_go, sa, &e2);
    }

    /* Parent newCV under player.transform.GetChild(0), zero localPosition, LookRotation(player.forward) */
    {
        uint8_t st = 0; void* pa[2] = { vis_parent, &st }; void* e2 = NULL;
        s_runtime_invoke(g_m_tf_set_parent, wrap_tf, pa, &e2);
        Vec3 p0 = {0.0f, 0.0f, 0.0f};
        if (g_m_tf_set_lpos) { void* a1[1] = { &p0 }; void* e3 = NULL; s_runtime_invoke(g_m_tf_set_lpos, wrap_tf, a1, &e3); }
        Quat rot_set = {0.0f, 0.0f, 0.0f, 1.0f};
        int have_rot = 0;
        if (is_unity_obj_alive(pl_tf) && g_m_tf_get_fwd && g_m_quat_look_rot) {
            Vec3 fwd;
            if (tf_get_vec3(g_m_tf_get_fwd, pl_tf, &fwd) && vec3_len(fwd) > 0.001f) {
                void* la[1] = { &fwd }; void* er = NULL;
                void* qb = s_runtime_invoke(g_m_quat_look_rot, NULL, la, &er);
                if (!er && qb) {
                    memcpy(&rot_set, (const uint8_t*)qb + 0x10, sizeof(Quat));
                    have_rot = 1;
                }
            }
        }
        if (!have_rot && is_unity_obj_alive(orig_cv_tf)) {
            have_rot = tf_get_quat(g_m_tf_get_rot, orig_cv_tf, &rot_set);
        }
        if (have_rot && g_m_tf_set_rot) {
            void* a1[1] = { &rot_set }; void* e3 = NULL;
            s_runtime_invoke(g_m_tf_set_rot, wrap_tf, a1, &e3);
        }
    }

    /* Update Player fields to point at newCV */
    set_crash_step("cb_swap_pl_fields");
    s_field_set(pl, g_f_pl_char_visual, new_cv);
    s_field_set(pl, g_f_pl_visual_tf, wrap_tf);
    s_field_set(pl, g_f_pl_anim, new_anim);
    if (g_f_pl_char_mesh && is_unity_obj_alive(cur_mr) && g_m_smr_get_mesh) {
        void* em = NULL;
        void* sm = s_runtime_invoke(g_m_smr_get_mesh, cur_mr, NULL, &em);
        if (!em && is_unity_obj_alive(sm)) s_field_set(pl, g_f_pl_char_mesh, sm);
    }
    if (g_f_pl_head_tf) s_field_set(pl, g_f_pl_head_tf, new_head);
    if (g_f_pl_phone_dir) s_field_set(pl, g_f_pl_phone_dir, new_phone_dir);
    float new_hth = -1.0f;
    {
        Vec3 hp, vp;
        if (tf_get_vec3(g_m_tf_get_pos, new_head, &hp) && tf_get_vec3(g_m_tf_get_pos, wrap_tf, &vp)) {
            float d = hp.y - vp.y;
            if (isfinite(d) && d > 0.3f && d < 5.0f) {
                new_hth = d;
                if (g_f_pl_height_to_head) s_field_set(pl, g_f_pl_height_to_head, &new_hth);
            }
        }
    }
    if (g_f_cv_is_girl && g_f_pl_is_girl) {
        uint8_t ig = 0;
        s_field_get(new_cv, g_f_cv_is_girl, &ig);
        s_field_set(pl, g_f_pl_is_girl, &ig);
    }

    /* 4. AddComponent<AnimationEventRelay>().Init() on new_cv.anim.gameObject (critical for spray/IK/SFX events!) */
    set_crash_step("cb_swap_aer");
    int aer_ok = 0;
    if (g_t_aer && g_m_aer_init && g_m_comp_get_go && is_unity_obj_alive(new_anim)) {
        void* eg = NULL;
        void* anim_go = s_runtime_invoke(g_m_comp_get_go, new_anim, NULL, &eg);
        if (!eg && is_unity_obj_alive(anim_go)) {
            void* aer = NULL;
            if (g_m_go_get_comp) {
                void* ga[1] = { g_t_aer }; void* ge = NULL;
                aer = s_runtime_invoke(g_m_go_get_comp, anim_go, ga, &ge);
                if (ge || !is_unity_obj_alive(aer)) aer = NULL;
            }
            if (!aer) {
                void* aa[1] = { g_t_aer }; void* ae = NULL;
                aer = s_runtime_invoke(g_m_go_add_comp, anim_go, aa, &ae);
                if (ae || !is_unity_obj_alive(aer)) aer = NULL;
            }
            if (aer) {
                void* ie = NULL;
                s_runtime_invoke(g_m_aer_init, aer, NULL, &ie);
                if (!ie) aer_ok = 1;
                else {
                    char eb[128]; format_il2cpp_exc(ie, eb, sizeof(eb));
                    diag_log("CB_SWAP", "AER.Init exc: %s", eb);
                }
            }
        }
    }

    /* 5. Replay curAnim on new single Animator */
    if (saved_cur_anim != 0 && g_f_pl_cur_anim && g_m_pl_play_anim) {
        int32_t z = 0;
        s_field_set(pl, g_f_pl_cur_anim, &z);
        uint8_t f0 = 0, f1 = 0;
        float t_neg = -1.0f;
        void* pa[4] = { &saved_cur_anim, &f0, &f1, &t_neg };
        void* ep = NULL;
        s_runtime_invoke(g_m_pl_play_anim, pl, pa, &ep);
    }

    /* 6. InitVFX, InitMoveStyleProps, SetMoveStyleSkinsForCharacter */
    set_crash_step("cb_swap_vfx_msp");
    int vfx_ok = 0, msp_ok = 0, skins_ok = 0;
    cb_invoke_prefab_init(g_m_cv_init_vfx, new_cv, pl, g_f_pl_vfx_prefabs, &vfx_ok);
    cb_invoke_prefab_init(g_m_cv_init_msp, new_cv, pl, g_f_pl_msp_prefabs, &msp_ok);
    if (g_m_cc_set_ms_skins && g_f_pl_char_ctor) {
        void* cc_obj = cb_get_ref_field(pl, g_f_pl_char_ctor);
        if (is_unity_obj_alive(cc_obj)) {
            void* sa[2] = { pl, &cur_char }; void* es = NULL;
            s_runtime_invoke(g_m_cc_set_ms_skins, cc_obj, sa, &es);
            if (!es) skins_ok = 1;
        }
    }

    /* 7. Rebind VFX refs (boostpackTrail, spraypaintParticles, ringParticles) */
    set_crash_step("cb_swap_rebind_vfx");
    int rebind_ok = 0;
    void* vfx_obj = cb_get_ref_field(new_cv, g_f_cv_vfx);
    if (is_obj_alive(vfx_obj) && s_object_get_class && s_class_get_field) {
        void* vk = s_object_get_class(vfx_obj);
        void* f_bt = s_class_get_field(vk, "boostpackTrail");
        void* f_sp = s_class_get_field(vk, "spraypaint");
        void* f_rg = s_class_get_field(vk, "ring");
        if (f_bt) {
            void* bt_go = cb_get_ref_field(vfx_obj, f_bt);
            if (is_unity_obj_alive(bt_go) && g_t_trail_rend && g_m_go_get_comp && g_f_pl_boost_trail) {
                void* ta[1] = { g_t_trail_rend }; void* et = NULL;
                void* tr = s_runtime_invoke(g_m_go_get_comp, bt_go, ta, &et);
                if (!et && is_unity_obj_alive(tr)) {
                    s_field_set(pl, g_f_pl_boost_trail, tr);
                    if (g_m_trail_get_sw && g_f_pl_bp_trail_w) {
                        void* ew = NULL; void* wb = s_runtime_invoke(g_m_trail_get_sw, tr, NULL, &ew);
                        if (!ew && wb) { float w = *(const float*)((const uint8_t*)wb + 0x10); s_field_set(pl, g_f_pl_bp_trail_w, &w); }
                    }
                    if (g_m_trail_get_time && g_f_pl_bp_trail_t) {
                        void* et2 = NULL; void* tb = s_runtime_invoke(g_m_trail_get_time, tr, NULL, &et2);
                        if (!et2 && tb) { float t = *(const float*)((const uint8_t*)tb + 0x10); s_field_set(pl, g_f_pl_bp_trail_t, &t); }
                    }
                    rebind_ok |= 1;
                }
            }
        }
        if (f_sp) {
            void* sp_go = cb_get_ref_field(vfx_obj, f_sp);
            if (is_unity_obj_alive(sp_go)) {
                if (g_t_particle_sys && g_m_go_get_comp && g_f_pl_spray_ps) {
                    void* pa[1] = { g_t_particle_sys }; void* ep = NULL;
                    void* ps = s_runtime_invoke(g_m_go_get_comp, sp_go, pa, &ep);
                    if (!ep && is_unity_obj_alive(ps)) {
                        s_field_set(pl, g_f_pl_spray_ps, ps);
                        rebind_ok |= 2;
                    }
                }
                void* sp_tf = cb_get_go_tf(sp_go);
                if (is_unity_obj_alive(sp_tf) && g_m_tf_set_lscale) {
                    Vec3 half = {0.5f, 0.5f, 0.5f}; void* sa[1] = { &half }; void* es = NULL;
                    s_runtime_invoke(g_m_tf_set_lscale, sp_tf, sa, &es);
                }
            }
        }
        if (g_m_pl_set_dust) { int32_t z = 0; void* da[1] = { &z }; void* ed = NULL; s_runtime_invoke(g_m_pl_set_dust, pl, da, &ed); }
        if (f_rg) {
            void* rg_go = cb_get_ref_field(vfx_obj, f_rg);
            if (is_unity_obj_alive(rg_go) && g_t_particle_sys && g_m_go_get_comp && g_f_pl_ring_ps) {
                void* pa[1] = { g_t_particle_sys }; void* ep = NULL;
                void* ps = s_runtime_invoke(g_m_go_get_comp, rg_go, pa, &ep);
                if (!ep && is_unity_obj_alive(ps)) {
                    s_field_set(pl, g_f_pl_ring_ps, ps);
                    rebind_ok |= 4;
                }
            }
        }
        if (g_m_pl_set_ring) { int32_t z = 0; void* ra[1] = { &z }; void* er = NULL; s_runtime_invoke(g_m_pl_set_ring, pl, ra, &er); }
    }

    /* 8. Reset & restore MoveStyle + InitVisual() (exact PlayerStreamingComponent sequence) */
    set_crash_step("cb_swap_movestyle");
    if (g_m_pl_set_move_style) {
        int32_t on_foot = 0; uint8_t b1 = 1, b2 = 1, b3 = 0;
        void* ma[4] = { &on_foot, &b1, &b2, &b3 }; void* em = NULL;
        s_runtime_invoke(g_m_pl_set_move_style, pl, ma, &em);
    }
    if (g_m_pl_set_eq_style && eq_ms > 0) {
        uint8_t b1 = 1, b2 = 1;
        void* ea[3] = { &eq_ms, &b1, &b2 }; void* ee = NULL;
        s_runtime_invoke(g_m_pl_set_eq_style, pl, ea, &ee);
    }
    if (g_m_pl_init_visual) {
        void* ev = NULL;
        s_runtime_invoke(g_m_pl_init_visual, pl, NULL, &ev);
    }
    if (was_eq && eq_ms > 0 && g_m_pl_switch_eq_style) {
        uint8_t set = 1, air = 0, prop = 1, eff = 0;
        void* sa[4] = { &set, &air, &prop, &eff }; void* es = NULL;
        s_runtime_invoke(g_m_pl_switch_eq_style, pl, sa, &es);
        if (was_eq && eq_ms == 4) cb_ensure_special_skateboard(pl, new_cv);
    }

    cb_cache_inline_skate_offsets(new_cv);
    float swap_rs = (isfinite(new_hth) && new_hth > 0.35f) ? (new_hth / 1.55f) : 1.0f;
    cb_setup_jetpack_and_vfx(pl, new_cv, wrap_tf, model_tf, new_anim, swap_rs);
    g_custom_l_upper_tf = get_anim_bone_safe(new_anim, 13 /* LeftUpperArm */);
    g_custom_l_lower_tf = get_anim_bone_safe(new_anim, 15 /* LeftLowerArm */);
    g_custom_hand_l_tf = get_anim_bone_safe(new_anim, 17 /* LeftHand */);
    g_custom_r_upper_tf = get_anim_bone_safe(new_anim, 14 /* RightUpperArm */);
    g_custom_r_lower_tf = get_anim_bone_safe(new_anim, 16 /* RightLowerArm */);
    g_custom_hand_r_tf = get_anim_bone_safe(new_anim, 18 /* RightHand */);
    for (int oi = 0; oi < own_rend_cnt; oi++) {
        if (!is_unity_obj_alive(own_rends[oi])) continue;
        g_cb_own_rends[g_cb_own_rend_count] = own_rends[oi];
        g_cb_own_rend_gcs[g_cb_own_rend_count] = s_gchandle_new ? s_gchandle_new(own_rends[oi], 0) : 0;
        g_cb_own_rend_count++;
    }
    g_cb_swapped_active = 1;
    g_applied_cv = new_cv;
    g_custom_prefab_go = model;
    if (s_gchandle_free && g_custom_prefab_gc) { s_gchandle_free(g_custom_prefab_gc); g_custom_prefab_gc = 0; }
    g_custom_prefab_gc = s_gchandle_new ? s_gchandle_new(model, 0) : 0;
    if (s_gchandle_free && g_custom_anim_gc) { s_gchandle_free(g_custom_anim_gc); g_custom_anim_gc = 0; }
    g_custom_anim = new_anim;
    g_custom_anim_gc = s_gchandle_new ? s_gchandle_new(new_anim, 0) : 0;
    g_anim_is_human = 1;
    __atomic_fetch_or(&g_skin_diag, (1u << 2) | (1u << 6), __ATOMIC_RELAXED);

    Vec3 msc = {1.0f, 1.0f, 1.0f};
    if (is_unity_obj_alive(model_tf)) tf_get_vec3(g_m_tf_get_lscale, model_tf, &msc);
    diag_log("CB_SWAP", "OK ch=%d ik=%d gl=%.1f hth=%.3f sc=%.3f own_r=%d aer=%d vfx=%d msp=%d skins=%d rebind=0x%x eq=%d/%d blink=%d fs=%d bn=%d dms=%d hl=%p hr=%p fl=%p fr=%p bp=%p",
             (int)cur_char, (int)ik_on, ground_limit, new_hth, msc.y, g_cb_own_rend_count, aer_ok, vfx_ok, msp_ok, skins_ok,
             (unsigned)rebind_ok, (int)was_eq, (int)eq_ms,
             (man && man->valid && man->has_can_blink) ? man->can_blink : -1,
             (man && man->valid && man->has_freestyle_anim) ? man->freestyle_anim : -1,
             (man && man->valid && man->has_bounce_anim) ? man->bounce_anim : -1,
             (man && man->valid) ? man->default_movestyle : -1,
             cb_get_ref_field(new_cv, g_f_cv_handl), cb_get_ref_field(new_cv, g_f_cv_handr),
             cb_get_ref_field(new_cv, g_f_cv_footl), cb_get_ref_field(new_cv, g_f_cv_footr),
             cb_get_ref_field(new_cv, g_f_cv_boostbone));
    set_crash_step("cb_swap_done");
    return 1;
}

static void apply_prefab_to_player_visual(void* pl, void* ab, void* prefab_asset, const SkinManifest* man, int outfit_idx, const char* active_rends) {
    if (!is_unity_obj_alive(pl) || !is_unity_obj_alive(prefab_asset)) return;
    if (!g_f_pl_char_visual || !g_m_comp_get_go || !g_m_uobj_inst1) {
        set_skin_err("apv syms cv=%p go=%p inst=%p", g_f_pl_char_visual, g_m_comp_get_go, g_m_uobj_inst1);
        __atomic_fetch_or(&g_skin_diag, 1u << 8, __ATOMIC_RELAXED);
        return;
    }
    void* cv = NULL;
    s_field_get(pl, g_f_pl_char_visual, &cv);
    if (!is_unity_obj_alive(cv)) {
        set_skin_err("cv=NULL");
        __atomic_fetch_or(&g_skin_diag, 1u << 12, __ATOMIC_RELAXED);
        return;
    }
    void* exc = NULL;
    void* cv_go = s_runtime_invoke(g_m_comp_get_go, cv, NULL, &exc);
    if (exc || !is_unity_obj_alive(cv_go)) {
        set_skin_err("cv_go=NULL");
        __atomic_fetch_or(&g_skin_diag, 1u << 12, __ATOMIC_RELAXED);
        return;
    }
    void* cv_tf = NULL;
    if (g_f_cv_tf) s_field_get(cv, g_f_cv_tf, &cv_tf);
    if (!is_unity_obj_alive(cv_tf) && g_m_comp_get_tf) {
        exc = NULL; cv_tf = s_runtime_invoke(g_m_comp_get_tf, cv, NULL, &exc);
        if (exc) cv_tf = NULL;
    }
    if (!is_unity_obj_alive(cv_tf)) {
        set_skin_err("cv_tf=NULL");
        __atomic_fetch_or(&g_skin_diag, 1u << 12, __ATOMIC_RELAXED);
        return;
    }
    build_bone_map(cv, &g_bone_map_buf);
    void* sh_ambient = find_fallback_shader(cv_go);
    void* sh_cutoff = find_cutout_shader(sh_ambient);
    {
        char sh_an[96], sh_cn[96];
        get_shader_name_safe(sh_ambient, sh_an, sizeof(sh_an));
        get_shader_name_safe(sh_cutoff, sh_cn, sizeof(sh_cn));
        diag_log("SKIN", "shaders ambient=%p('%s') cutoff=%p('%s')", sh_ambient, sh_an, sh_cutoff, sh_cn);
    }

    int32_t cv_layer = 15;
    if (g_m_go_get_layer) {
        exc = NULL;
        void* lbox = s_runtime_invoke(g_m_go_get_layer, cv_go, NULL, &exc);
        if (!exc && lbox) cv_layer = *(const int32_t*)((const uint8_t*)lbox + 0x10);
    }
    /* Primary path: faithful PC CrewBoom single-Animator CharacterVisual replacement */
    if (try_crewboom_replace_player_visual(pl, cv, cv_go, cv_tf, cv_layer, ab, prefab_asset, man, outfit_idx, sh_ambient, sh_cutoff, active_rends)) {
        return;
    }

    /* Hide ONLY original character body renderers (NEVER hide moveStyleProps, skateboard/BMX/inline, boostpack, spraycan, phone, or VFX!) */
    set_crash_step("apply_prefab_cv_fields");
    void* char_obj_go = NULL;
    void* main_rend = NULL;
    void* msp_obj = NULL;
    if (g_f_cv_char_obj && (!s_field_get_type || is_field_unity_obj_ref(g_f_cv_char_obj))) {
        s_field_get(cv, g_f_cv_char_obj, &char_obj_go);
    }
    if (g_f_cv_main_rend && is_field_unity_obj_ref(g_f_cv_main_rend)) {
        s_field_get(cv, g_f_cv_main_rend, &main_rend);
    }
    g_msp_tf_count = 0;
    void* msp_tf = NULL;
    if (g_f_cv_move_style_props && is_field_unity_obj_ref(g_f_cv_move_style_props)) {
        s_field_get(cv, g_f_cv_move_style_props, &msp_obj);
    }
    if (is_unity_obj_alive(msp_obj)) {
        set_crash_step("apply_prefab_msp_tf");
        if (g_m_go_get_tf && g_k_gameobject && is_obj_instance_of(msp_obj, g_k_gameobject)) {
            void* et = NULL; msp_tf = s_runtime_invoke(g_m_go_get_tf, msp_obj, NULL, &et);
            if (et) msp_tf = NULL;
        } else if (g_m_comp_get_tf && g_k_component && is_obj_instance_of(msp_obj, g_k_component)) {
            void* et = NULL; msp_tf = s_runtime_invoke(g_m_comp_get_tf, msp_obj, NULL, &et);
            if (et) msp_tf = NULL;
        }
        if (is_unity_obj_alive(msp_tf) && g_msp_tf_count < MAX_MSP_TFS) g_msp_tfs[g_msp_tf_count++] = msp_tf;
    } else if (g_f_cv_move_style_props && s_field_get_type && s_class_from_type && s_class_is_valuetype &&
               s_class_get_fields && s_field_get_name && s_field_get_offset && s_field_get) {
        void* mft = s_field_get_type(g_f_cv_move_style_props);
        void* mfc = mft ? s_class_from_type(mft) : NULL;
        if (mfc) {
            int is_vt = s_class_is_valuetype(mfc) ? 1 : 0;
            uint8_t vbuf[512];
            memset(vbuf, 0, sizeof(vbuf));
            void* msp_ref_obj = NULL;
            int can_read = 0;
            if (!is_vt) {
                s_field_get(cv, g_f_cv_move_style_props, &msp_ref_obj);
                if (msp_ref_obj) can_read = 1;
            } else {
                int32_t sz = s_class_instance_size ? s_class_instance_size(mfc) : 0;
                int32_t hdr = (int32_t)(2 * sizeof(void*));
                if (sz >= hdr && (sz - hdr) <= (int32_t)sizeof(vbuf)) {
                    s_field_get(cv, g_f_cv_move_style_props, vbuf);
                    can_read = 1;
                }
            }
            if (can_read) {
                void* iter = NULL;
                void* sf = NULL;
                int log_msp = !g_msp_dumped_once;
                g_msp_dumped_once = 1;
                while ((sf = s_class_get_fields(mfc, &iter)) != NULL && g_msp_tf_count < MAX_MSP_TFS) {
                    if (!is_field_unity_obj_ref(sf)) continue;
                    void* fobj = NULL;
                    if (!is_vt) {
                        s_field_get(msp_ref_obj, sf, &fobj);
                    } else {
                        size_t raw_off = s_field_get_offset(sf);
                        size_t hdr = 2 * sizeof(void*);
                        if (raw_off >= hdr && (raw_off - hdr) + sizeof(void*) <= sizeof(vbuf)) {
                            memcpy(&fobj, vbuf + (raw_off - hdr), sizeof(void*));
                        }
                    }
                    const char* fname = s_field_get_name(sf);
                    if (!fname) fname = "?";
                    void* ftf = NULL;
                    char fnm[64];
                    fnm[0] = 0;
                    if (is_unity_obj_alive(fobj)) {
                        get_obj_name_safe(fobj, fnm, sizeof(fnm));
                        if (g_m_go_get_tf && g_k_gameobject && is_obj_instance_of(fobj, g_k_gameobject)) {
                            void* et = NULL; ftf = s_runtime_invoke(g_m_go_get_tf, fobj, NULL, &et);
                            if (et) ftf = NULL;
                        } else if (g_m_comp_get_tf && g_k_component && is_obj_instance_of(fobj, g_k_component)) {
                            void* et = NULL; ftf = s_runtime_invoke(g_m_comp_get_tf, fobj, NULL, &et);
                            if (et) ftf = NULL;
                        }
                        if (is_unity_obj_alive(ftf)) {
                            int dup = 0;
                            for (int mi = 0; mi < g_msp_tf_count; mi++) {
                                if (g_msp_tfs[mi] == ftf) { dup = 1; break; }
                            }
                            if (!dup) g_msp_tfs[g_msp_tf_count++] = ftf;
                        }
                    }
                    if (log_msp) {
                        char fpar[128];
                        fpar[0] = 0;
                        if (is_unity_obj_alive(ftf)) get_tf_parent_chain(ftf, fpar, sizeof(fpar));
                        diag_log("MSP", "vt=%d field='%s' obj='%s'(%p) tf=%p par=[%s]",
                                 is_vt, fname, fnm, fobj, ftf, fpar);
                    }
                }
                if (log_msp) diag_log("MSP", "protected_tfs=%d vt=%d", g_msp_tf_count, is_vt);
            }
        }
    }
    int has_char_obj = is_unity_obj_alive(char_obj_go);
    void* hide_root_go = has_char_obj ? char_obj_go : cv_go;
    void* hide_root_tf = NULL;
    if (g_m_go_get_tf && g_k_gameobject && is_obj_instance_of(hide_root_go, g_k_gameobject)) {
        void* et = NULL; hide_root_tf = s_runtime_invoke(g_m_go_get_tf, hide_root_go, NULL, &et);
        if (et) hide_root_tf = NULL;
    }
    set_crash_step("apply_prefab_cv_names");
    char co_nm[64], mr_nm[64];
    get_obj_name_safe(char_obj_go, co_nm, sizeof(co_nm));
    get_obj_name_safe(main_rend, mr_nm, sizeof(mr_nm));
    diag_log("SKIN", "cv char_obj='%s'(%p) main_rend='%s'(%p) msp=%p msp_ref=%d", co_nm, char_obj_go, mr_nm, main_rend, msp_obj, g_f_cv_move_style_props ? is_field_unity_obj_ref(g_f_cv_move_style_props) : 0);
    set_crash_step("apply_prefab_hide_loop");

    g_orig_rend_count = 0;
    g_hide_check_tick = 0;
    g_prop_watch_tick = 0;
    int kept_rend_count = 0;
    if (g_t_renderer && g_m_go_get_comps_children && g_m_rend_set_en) {
        uint8_t inc = 1;
        void* ra[2] = { g_t_renderer, &inc };
        exc = NULL;
        void* rarr = s_runtime_invoke(g_m_go_get_comps_children, hide_root_go, ra, &exc);
        if (!exc && rarr) {
            int32_t len = *(const int32_t*)((const uint8_t*)rarr + 0x18);
            void** items = (void**)((uint8_t*)rarr + 0x20);
            for (int32_t i = 0; i < len && g_orig_rend_count < MAX_ORIG_RENDS; i++) {
                void* r = items[i];
                if (!is_unity_obj_alive(r)) continue;
                char rn[64], rc[32];
                get_obj_name_safe(r, rn, sizeof(rn));
                get_obj_class_name_safe(r, rc, sizeof(rc));
                int is_main = (is_unity_obj_alive(main_rend) && r == main_rend);
                int do_hide = 0;
                if (is_main) {
                    do_hide = 1;
                } else if (is_vfx_renderer(r)) {
                    do_hide = 0;
                } else {
                    void* rtf = NULL;
                    if (g_m_comp_get_tf) {
                        void* et = NULL; rtf = s_runtime_invoke(g_m_comp_get_tf, r, NULL, &et);
                        if (et) rtf = NULL;
                    }
                    int is_prop_vfx = is_tf_under_prop_or_vfx(rtf, hide_root_tf, msp_tf);
                    if (!is_prop_vfx) {
                        if (is_obj_instance_of(r, g_k_smr)) do_hide = 1;
                        else if (has_char_obj && is_obj_instance_of(r, g_k_mesh_rend)) do_hide = 1;
                    }
                }
                if (!do_hide) {
                    kept_rend_count++;
                    if (kept_rend_count <= 48 || str_contains_ci(rn, "board") || str_contains_ci(rn, "deck") || str_contains_ci(rn, "special")) {
                        diag_log("KEEP", "[%d] %s (%s)", (int)i, rn, rc);
                    }
                    continue;
                }
                int already = 0;
                for (int k = 0; k < g_orig_rend_count; k++) {
                    if (g_orig_rends[k] == r) { already = 1; break; }
                }
                uint8_t was_en = 1;
                if (g_m_rend_get_en) {
                    void* ee = NULL;
                    void* eb = s_runtime_invoke(g_m_rend_get_en, r, NULL, &ee);
                    if (!ee && eb) was_en = *(const uint8_t*)((const uint8_t*)eb + 0x10) ? 1 : 0;
                }
                uint8_t off = 0;
                void* ea[1] = { &off }; void* e2 = NULL;
                s_runtime_invoke(g_m_rend_set_en, r, ea, &e2);
                if (!already) {
                    g_orig_rends[g_orig_rend_count] = r;
                    g_orig_rend_en[g_orig_rend_count] = was_en;
                    g_orig_rend_count++;
                }
                if (g_orig_rend_count <= 24 || str_contains_ci(rn, "board") || str_contains_ci(rn, "deck") || str_contains_ci(rn, "special")) {
                    diag_log("HIDE", "[%d] %s (%s) main=%d", (int)i, rn, rc, is_main);
                }
                if (str_contains_ci(rn, "handcuff") && g_orig_rend_count <= 4) {
                    void* htf = NULL;
                    if (g_m_comp_get_tf) { void* et = NULL; htf = s_runtime_invoke(g_m_comp_get_tf, r, NULL, &et); if (et) htf = NULL; }
                    char hpar[128]; hpar[0] = 0;
                    if (is_unity_obj_alive(htf)) get_tf_parent_chain(htf, hpar, sizeof(hpar));
                    diag_log("HIDE_PAR", "[%d] %s par=[%s]", (int)i, rn, hpar);
                }
            }
        }
    }
    diag_log("SKIN", "hide_summary hidden=%d kept=%d", g_orig_rend_count, kept_rend_count);

    set_crash_step("apply_prefab_instantiate");
    void* ia[1] = { prefab_asset };
    exc = NULL;
    void* inst = s_runtime_invoke(g_m_uobj_inst1, NULL, ia, &exc);
    if (exc || !is_unity_obj_alive(inst)) {
        char eb[128];
        format_il2cpp_exc(exc, eb, sizeof(eb));
        set_skin_err("inst=%p %s", inst, eb);
        __atomic_fetch_or(&g_skin_diag, 1u << 11, __ATOMIC_RELAXED);
        if (g_m_rend_set_en) {
            for (int i = 0; i < g_orig_rend_count; i++) {
                if (is_unity_obj_alive(g_orig_rends[i])) {
                    uint8_t en = g_orig_rend_en[i];
                    void* ea[1] = { &en }; void* e2 = NULL;
                    s_runtime_invoke(g_m_rend_set_en, g_orig_rends[i], ea, &e2);
                }
            }
        }
        g_orig_rend_count = 0;
        return;
    }
    g_custom_prefab_go = inst;
    g_custom_prefab_gc = s_gchandle_new ? s_gchandle_new(inst, 0) : 0;
    diag_log("SKIN", "inst=%p layer=%d orig_rends=%d human=%d", inst, (int)cv_layer, g_orig_rend_count, g_anim_is_human);
    setup_prefab_on_cv(pl, cv, inst, cv_tf, cv_layer, ab, man, outfit_idx, sh_ambient, sh_cutoff, active_rends);
    __atomic_fetch_or(&g_skin_diag, 1u << 2, __ATOMIC_RELAXED);
    diag_log("SKIN", "apply ok diag=0x%x human=%d mats=%d props=%d(native)", __atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED), g_anim_is_human, g_custom_mat_count, g_moved_prop_count);
}

static void* load_prefab_asset(void* ab, const char* key) {
    if (!is_unity_obj_alive(ab) || !g_m_ab_load_asset || !g_t_gameobject || !s_string_new || !key || !key[0]) return NULL;
    void* ps = s_string_new(key);
    if (ps) {
        void* la[2] = { ps, g_t_gameobject };
        void* exc = NULL;
        void* go = s_runtime_invoke(g_m_ab_load_asset, ab, la, &exc);
        if (!exc && is_unity_obj_alive(go)) return go;
    }
    const char* base = strrchr(key, '/');
    if (base && base[1]) {
        void* bs = s_string_new(base + 1);
        if (bs) {
            void* la[2] = { bs, g_t_gameobject };
            void* exc = NULL;
            void* go = s_runtime_invoke(g_m_ab_load_asset, ab, la, &exc);
            if (!exc && is_unity_obj_alive(go)) return go;
        }
    }
    return NULL;
}

static int go_key_matches_name(const char* go_name, const char* key) {
    if (!go_name || !go_name[0] || !key || !key[0]) return 0;
    const char* sl = strrchr(key, '/');
    const char* base = (sl && sl[1]) ? (sl + 1) : key;
    size_t bl = strlen(base);
    if (bl > 7u && strcasecmp(base + bl - 7u, ".prefab") == 0) bl -= 7u;
    return (strlen(go_name) == bl && strncasecmp(go_name, base, bl) == 0);
}

static void* scan_go_array_for_prefab(void* arr, const char* prefab_n, const SkinManifest* man, int check_class, int* out_len) {
    if (out_len) *out_len = -1;
    if (!arr) return NULL;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    if (out_len) *out_len = (int)len;
    void** items = (void**)((uint8_t*)arr + 0x20);
    void* best_anim = NULL;
    void* best_smr = NULL;
    void* first_go = NULL;
    for (int32_t i = 0; i < len && i < 256; i++) {
        void* g = items[i];
        if (!is_unity_obj_alive(g)) continue;
        if (check_class && g_k_gameobject && s_object_get_class && s_class_is_subclass_of) {
            void* k = s_object_get_class(g);
            if (!k || (k != g_k_gameobject && !s_class_is_subclass_of(k, g_k_gameobject, 0))) continue;
        }
        if (!first_go) first_go = g;
        if (g_m_uobj_get_name) {
            void* e2 = NULL;
            void* ns = s_runtime_invoke(g_m_uobj_get_name, g, NULL, &e2);
            if (!e2 && ns) {
                char gname[128];
                read_il2cpp_str_utf8(ns, gname, sizeof(gname));
                if (go_key_matches_name(gname, prefab_n) ||
                    (man && man->valid && go_key_matches_name(gname, man->primary_prefab))) {
                    return g;
                }
            }
        }
        if (!best_anim && g_t_skinned_rend && g_m_go_get_comps_children) {
            uint8_t inc = 1;
            void* ra[2] = { g_t_skinned_rend, &inc };
            void* e3 = NULL;
            void* rarr = s_runtime_invoke(g_m_go_get_comps_children, g, ra, &e3);
            int has_smr = (!e3 && rarr && *(const int32_t*)((const uint8_t*)rarr + 0x18) > 0);
            if (has_smr) {
                if (!best_smr) best_smr = g;
                if (g_t_animator && g_m_go_get_comp) {
                    void* ga[1] = { g_t_animator };
                    void* e4 = NULL;
                    void* anim = s_runtime_invoke(g_m_go_get_comp, g, ga, &e4);
                    if (!e4 && is_unity_obj_alive(anim)) best_anim = g;
                }
            }
        }
    }
    if (best_anim) return best_anim;
    if (best_smr) return best_smr;
    return first_go;
}

static int str_has_ci(const char* h, const char* n) {
    if (!h || !n || !n[0]) return 0;
    size_t ln = strlen(n);
    for (const char* p = h; *p; p++) {
        size_t k = 0;
        while (k < ln && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)n[k])) k++;
        if (k == ln) return 1;
    }
    return 0;
}

static int str_ends_with_ci(const char* s, const char* suf) {
    if (!s || !suf) return 0;
    size_t ls = strlen(s), lf = strlen(suf);
    return (ls >= lf && strcasecmp(s + ls - lf, suf) == 0);
}

static void* find_prefab_in_bundle(void* ab, const char* prefab_n, const SkinManifest* man) {
    diag_log("PREFAB", "search prefab_n='%s' man_valid=%d man_ppf='%s'",
             prefab_n ? prefab_n : "", man ? man->valid : 0, (man && man->valid) ? man->primary_prefab : "");
    void* go = load_prefab_asset(ab, prefab_n);
    if (is_unity_obj_alive(go)) {
        diag_log("PREFAB", "hit direct prefab_n -> %p", go);
        return go;
    }
    if (man && man->valid && man->primary_prefab[0] && (!prefab_n || strcmp(man->primary_prefab, prefab_n) != 0)) {
        go = load_prefab_asset(ab, man->primary_prefab);
        if (is_unity_obj_alive(go)) {
            diag_log("PREFAB", "hit man.primary_prefab -> %p", go);
            return go;
        }
    }
    int ic_cnt = -1;
    if (!g_icall_ab_get_names && s_resolve_icall) {
        g_icall_ab_get_names = (fn_ab_get_names)s_resolve_icall("UnityEngine.AssetBundle::GetAllAssetNames");
    }
    if (g_icall_ab_get_names && is_unity_obj_alive(ab)) {
        void* names_arr = g_icall_ab_get_names(ab);
        if (names_arr) {
            int32_t nlen = *(const int32_t*)((const uint8_t*)names_arr + 0x18);
            if (nlen >= 0 && nlen < 4096) {
                ic_cnt = (int)nlen;
                void** nitems = (void**)((uint8_t*)names_arr + 0x20);
                char first_pf[256] = {0}, best_pf[256] = {0}, match_pf[256] = {0};
                for (int32_t i = 0; i < nlen; i++) {
                    if (!nitems[i]) continue;
                    char aname[256];
                    read_il2cpp_str_utf8(nitems[i], aname, sizeof(aname));
                    if (i < 40) diag_log("AB_ASSET", "[%d] %s", (int)i, aname);
                    if (str_ends_with_ci(aname, ".prefab")) {
                        if (!first_pf[0]) snprintf(first_pf, sizeof(first_pf), "%s", aname);
                        if (!best_pf[0] && (str_has_ci(aname, "character") || str_has_ci(aname, "__brc_prefab"))) {
                            snprintf(best_pf, sizeof(best_pf), "%s", aname);
                        }
                        if (!match_pf[0] && ((prefab_n && prefab_n[0] && strcasecmp(aname, prefab_n) == 0) ||
                            (man && man->valid && man->primary_prefab[0] && strcasecmp(aname, man->primary_prefab) == 0))) {
                            snprintf(match_pf, sizeof(match_pf), "%s", aname);
                        }
                    }
                }
                const char* cands[3] = { match_pf, best_pf, first_pf };
                for (int c = 0; c < 3; c++) {
                    if (!cands[c][0]) continue;
                    go = load_prefab_asset(ab, cands[c]);
                    if (is_unity_obj_alive(go)) {
                        diag_log("PREFAB", "hit icall GetAllAssetNames cand[%d]='%s' -> %p", c, cands[c], go);
                        return go;
                    }
                }
            }
        }
    }
    int len_t = -1, len_0 = -1;
    void* exc_t = NULL;
    void* exc_0 = NULL;
    if (g_m_ab_load_all && g_t_gameobject) {
        void* aa[1] = { g_t_gameobject };
        void* arr = s_runtime_invoke(g_m_ab_load_all, ab, aa, &exc_t);
        if (!exc_t && arr) {
            go = scan_go_array_for_prefab(arr, prefab_n, man, 0, &len_t);
            if (is_unity_obj_alive(go)) {
                diag_log("PREFAB", "hit LoadAllAssets(Type) -> %p", go);
                return go;
            }
        }
    }
    if (g_m_ab_load_all0) {
        void* arr0 = s_runtime_invoke(g_m_ab_load_all0, ab, NULL, &exc_0);
        if (!exc_0 && arr0) {
            go = scan_go_array_for_prefab(arr0, prefab_n, man, 1, &len_0);
            if (is_unity_obj_alive(go)) {
                diag_log("PREFAB", "hit LoadAllAssets() -> %p", go);
                return go;
            }
        }
    }
    set_skin_err("no prefab ic=%d all=%d all0=%d", ic_cnt, len_t, len_0);
    return NULL;
}

typedef struct {
    int saved;
    void* art;
    uint32_t art_gc;
    void* mat;
    uint32_t mat_gc;
    void* orig_tex;
    uint32_t orig_tex_gc;
    void* orig_title;
    uint32_t orig_title_gc;
    void* orig_artist;
    uint32_t orig_artist_gc;
} CbOrigGraf;
typedef struct {
    int saved;
    void* containers_arr;
    uint32_t containers_gc;
    int cont_idx[SM_VOICE_SLOTS];
    void* orig_clips[SM_VOICE_SLOTS];
    uint32_t orig_clips_gc[SM_VOICE_SLOTS];
} CbOrigVoice;
static CbOrigGraf g_cb_orig_graf[MAX_BOUND_CHARS];
static int g_cb_graf_applied_char = -1;
static uint32_t g_cb_custom_graf_tex_gc = 0;
static CbOrigVoice g_cb_orig_voice[MAX_BOUND_CHARS];
static int g_cb_voice_applied_char = -1;
static uint32_t g_cb_custom_voice_gcs[SM_VOICE_SLOTS][SM_MAX_VOICE_CLIPS];
static int g_cb_custom_voice_cnt[SM_VOICE_SLOTS];
static uint32_t g_cb_custom_voice_arr_gcs[SM_VOICE_SLOTS];
static int g_cb_media_pending_graf = 0;
static int g_cb_media_pending_voice = 0;
static int g_cb_media_retry_frames = 0;
static int g_cb_media_retry_tries = 0;

static void* find_first_unity_obj_of_type(void* refl_type) {
    if (!g_m_res_find_all || !refl_type || !s_runtime_invoke) return NULL;
    void* a[1] = { refl_type };
    void* exc = NULL;
    void* arr = s_runtime_invoke(g_m_res_find_all, NULL, a, &exc);
    if (exc || !arr) return NULL;
    int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
    void** items = (void**)((uint8_t*)arr + 0x20);
    for (int32_t i = 0; i < len; i++) {
        if (is_unity_obj_alive(items[i])) return items[i];
    }
    return NULL;
}

static void cb_restore_graffiti(void) {
    int ch = g_cb_graf_applied_char;
    if (ch >= 0 && ch < MAX_BOUND_CHARS && g_cb_orig_graf[ch].saved) {
        CbOrigGraf* og = &g_cb_orig_graf[ch];
        if (is_unity_obj_alive(og->mat) && og->orig_tex) {
            if (g_m_mat_set_tex) {
                void* a[1] = { og->orig_tex };
                void* exc = NULL;
                s_runtime_invoke(g_m_mat_set_tex, og->mat, a, &exc);
            }
            if (g_m_mat_set_tex_n && s_string_new) {
                void* ms = s_string_new("_MainTex");
                if (ms) {
                    void* a2[2] = { ms, og->orig_tex };
                    void* e2 = NULL;
                    s_runtime_invoke(g_m_mat_set_tex_n, og->mat, a2, &e2);
                }
            }
        }
        if (is_unity_obj_alive(og->art) && g_f_ga_title && s_field_set) {
            s_field_set(og->art, g_f_ga_title, og->orig_title);
        }
        if (is_unity_obj_alive(og->art) && g_f_ga_artist && s_field_set) {
            s_field_set(og->art, g_f_ga_artist, og->orig_artist);
        }
        if (s_gchandle_free) {
            if (og->art_gc) s_gchandle_free(og->art_gc);
            if (og->mat_gc) s_gchandle_free(og->mat_gc);
            if (og->orig_tex_gc) s_gchandle_free(og->orig_tex_gc);
            if (og->orig_title_gc) s_gchandle_free(og->orig_title_gc);
            if (og->orig_artist_gc) s_gchandle_free(og->orig_artist_gc);
        }
        memset(og, 0, sizeof(*og));
    }
    if (s_gchandle_free && g_cb_custom_graf_tex_gc) {
        s_gchandle_free(g_cb_custom_graf_tex_gc);
        g_cb_custom_graf_tex_gc = 0;
    }
    g_cb_graf_applied_char = -1;
}

static void cb_restore_voices(void) {
    int ch = g_cb_voice_applied_char;
    if (ch >= 0 && ch < MAX_BOUND_CHARS && g_cb_orig_voice[ch].saved) {
        CbOrigVoice* ov = &g_cb_orig_voice[ch];
        if (is_obj_alive(ov->containers_arr) && s_field_set) {
            int32_t clen = *(const int32_t*)((const uint8_t*)ov->containers_arr + 0x18);
            void** items = (void**)((uint8_t*)ov->containers_arr + 0x20);
            for (int s = 0; s < SM_VOICE_SLOTS; s++) {
                int idx = ov->cont_idx[s];
                if (idx >= 0 && idx < clen && items[idx] && (uintptr_t)items[idx] > 0x10000u) {
                    void* k_cont = s_object_get_class ? s_object_get_class(items[idx]) : NULL;
                    void* f_clips = k_cont ? s_class_get_field(k_cont, "clips") : NULL;
                    void* f_last = k_cont ? s_class_get_field(k_cont, "lastRandomClip") : NULL;
                    if (f_clips && ov->orig_clips[s]) s_field_set(items[idx], f_clips, ov->orig_clips[s]);
                    if (f_last) { int32_t z = 0; s_field_set(items[idx], f_last, &z); }
                }
            }
        }
        if (s_gchandle_free) {
            for (int s = 0; s < SM_VOICE_SLOTS; s++) {
                if (ov->orig_clips_gc[s]) s_gchandle_free(ov->orig_clips_gc[s]);
            }
        }
        if (s_gchandle_free && ov->containers_gc) s_gchandle_free(ov->containers_gc);
        memset(ov, 0, sizeof(*ov));
    }
    for (int s = 0; s < SM_VOICE_SLOTS; s++) {
        if (s_gchandle_free) {
            for (int k = 0; k < g_cb_custom_voice_cnt[s]; k++) {
                if (g_cb_custom_voice_gcs[s][k]) s_gchandle_free(g_cb_custom_voice_gcs[s][k]);
                g_cb_custom_voice_gcs[s][k] = 0;
            }
            if (g_cb_custom_voice_arr_gcs[s]) {
                s_gchandle_free(g_cb_custom_voice_arr_gcs[s]);
                g_cb_custom_voice_arr_gcs[s] = 0;
            }
        }
        g_cb_custom_voice_cnt[s] = 0;
    }
    g_cb_voice_applied_char = -1;
}

static void cb_restore_media(void) {
    g_cb_media_pending_graf = 0;
    g_cb_media_pending_voice = 0;
    g_cb_media_retry_frames = 0;
    g_cb_media_retry_tries = 0;
    cb_restore_graffiti();
    cb_restore_voices();
}

static int cb_try_apply_graffiti(void* pl, void* ab, const SkinManifest* man) {
    if (!man || !man->has_graf || !is_unity_obj_alive(ab) || !is_unity_obj_alive(pl)) return 1;
    if (!g_f_pl_char || !s_field_get || !g_m_gai_find_char || !g_f_ga_mat || !g_m_mat_set_tex || !s_string_new) return 1;
    int32_t ch = -1;
    s_field_get(pl, g_f_pl_char, &ch);
    if (ch < 0 || ch >= MAX_BOUND_CHARS) return 1;

    /* [PATCH:cb-graf-enh] */
    void* gai = find_first_unity_obj_of_type(g_t_graf_art_info);
    if (!is_unity_obj_alive(gai) && is_unity_obj_alive(g_t_graf_loader) && g_f_gl_info) {
        void* gl = find_first_unity_obj_of_type(g_t_graf_loader);
        if (is_unity_obj_alive(gl)) gai = cb_get_ref_field(gl, g_f_gl_info);
    }
    if (!is_unity_obj_alive(gai)) return 0;

    void* fa[1] = { &ch };
    void* exc = NULL;
    void* art = s_runtime_invoke(g_m_gai_find_char, gai, fa, &exc);
    if (exc || !art || (uintptr_t)art < 0x10000u) {
        diag_log("CB_GRAF", "char=%d gai=%p art=NULL exc=%p", (int)ch, gai, exc);
        return 1;
    }
    void* mat = cb_get_ref_field(art, g_f_ga_mat);
    if (!is_unity_obj_alive(mat)) {
        diag_log("CB_GRAF", "char=%d art=%p mat=NULL", (int)ch, art);
        return 1;
    }

    void* custom_tex = NULL;
    if (man->graf_tex_asset[0] && g_m_ab_load_asset && g_t_tex2d) {
        void* ks = s_string_new(man->graf_tex_asset);
        if (ks) {
            void* la[2] = { ks, g_t_tex2d };
            void* e2 = NULL;
            void* t = s_runtime_invoke(g_m_ab_load_asset, ab, la, &e2);
            if (!e2 && is_unity_obj_alive(t)) custom_tex = t;
        }
    }
    if (!custom_tex && man->graf_asset[0] && g_m_ab_load_asset && g_t_material && g_m_mat_get_tex) {
        void* ks = s_string_new(man->graf_asset);
        if (ks) {
            void* la[2] = { ks, g_t_material };
            void* e2 = NULL;
            void* cm = s_runtime_invoke(g_m_ab_load_asset, ab, la, &e2);
            if (!e2 && is_unity_obj_alive(cm)) {
                void* e3 = NULL;
                void* t = s_runtime_invoke(g_m_mat_get_tex, cm, NULL, &e3);
                if (e3 || !is_unity_obj_alive(t)) t = get_mat_tex_by_name(cm, "_MainTex");
                if (!is_unity_obj_alive(t)) t = get_mat_tex_by_name(cm, "_BaseMap");
                if (!is_unity_obj_alive(t)) t = get_mat_tex_by_name(cm, "_BaseColorMap");
                if (!is_unity_obj_alive(t)) t = get_mat_tex_by_name(cm, "_Albedo");
                if (!is_unity_obj_alive(t)) t = get_mat_tex_by_name(cm, "_AlbedoMap");
                if (!is_unity_obj_alive(t)) t = get_mat_tex_by_name(cm, "_Diffuse");
                if (!is_unity_obj_alive(t)) t = get_mat_tex_by_name(cm, "_Tex");
                if (is_unity_obj_alive(t)) custom_tex = t;
            }
        }
    }

    if (g_cb_graf_applied_char != ch) cb_restore_graffiti();
    CbOrigGraf* og = &g_cb_orig_graf[ch];
    if (!og->saved) {
        og->saved = 1;
        og->art = art;
        og->mat = mat;
        if (s_gchandle_new) {
            og->art_gc = s_gchandle_new(art, 0);
            og->mat_gc = s_gchandle_new(mat, 0);
        }
        if (g_m_mat_get_tex) {
            void* e4 = NULL;
            void* ot = s_runtime_invoke(g_m_mat_get_tex, mat, NULL, &e4);
            if (!e4 && is_unity_obj_alive(ot)) {
                og->orig_tex = ot;
                if (s_gchandle_new) og->orig_tex_gc = s_gchandle_new(ot, 0);
            }
        }
        if (g_f_ga_title) {
            og->orig_title = cb_get_ref_field(art, g_f_ga_title);
            if (og->orig_title && s_gchandle_new) og->orig_title_gc = s_gchandle_new(og->orig_title, 0);
        }
        if (g_f_ga_artist) {
            og->orig_artist = cb_get_ref_field(art, g_f_ga_artist);
            if (og->orig_artist && s_gchandle_new) og->orig_artist_gc = s_gchandle_new(og->orig_artist, 0);
        }
    }
    g_cb_graf_applied_char = (int)ch;

    int tex_ok = 0;
    if (is_unity_obj_alive(custom_tex)) {
        if (s_gchandle_free && g_cb_custom_graf_tex_gc) { s_gchandle_free(g_cb_custom_graf_tex_gc); g_cb_custom_graf_tex_gc = 0; }
        if (s_gchandle_new) g_cb_custom_graf_tex_gc = s_gchandle_new(custom_tex, 0);
        void* sa[1] = { custom_tex };
        void* e5 = NULL;
        void* e6 = (void*)1;
        s_runtime_invoke(g_m_mat_set_tex, mat, sa, &e5);
        if (g_m_mat_set_tex_n && s_string_new) {
            void* ms = s_string_new("_MainTex");
            if (ms) {
                void* sa2[2] = { ms, custom_tex };
                e6 = NULL;
                s_runtime_invoke(g_m_mat_set_tex_n, mat, sa2, &e6);
            }
        }
        tex_ok = (!e5 || !e6) ? 1 : 0;
    }
    if (man->graf_title[0] && g_f_ga_title && s_field_set) {
        void* ts = s_string_new(man->graf_title);
        if (ts) s_field_set(art, g_f_ga_title, ts);
    }
    if (man->graf_artist[0] && g_f_ga_artist && s_field_set) {
        void* as = s_string_new(man->graf_artist);
        if (as) s_field_set(art, g_f_ga_artist, as);
    }
    diag_log("CB_GRAF", "char=%d tex_ok=%d tex='%s' mat='%s' title='%s' artist='%s'",
             (int)ch, tex_ok, man->graf_tex_asset, man->graf_asset, man->graf_title, man->graf_artist);
    return 1;
}

static int cb_try_apply_voices(void* pl, void* ab, const SkinManifest* man) {
    if (!man || !man->has_voices || !is_unity_obj_alive(ab) || !is_unity_obj_alive(pl)) return 1;
    if (!g_f_pl_char || !s_field_get || !s_field_set || !g_m_am_get_voice_col || !g_m_sl_get_col ||
        !g_f_sc_containers || !g_k_audioclip || !g_t_audioclip || !g_m_ab_load_asset || !s_array_new || !s_string_new) return 1;
    int32_t ch = -1;
    s_field_get(pl, g_f_pl_char, &ch);
    if (ch < 0 || ch >= MAX_BOUND_CHARS) return 1;

    void* am = NULL;
    if (g_f_pl_audio_mgr) am = cb_get_ref_field(pl, g_f_pl_audio_mgr);
    if (!is_unity_obj_alive(am)) {
        void* core = NULL;
        if (g_m_core_get_instance) {
            void* ec = NULL;
            core = s_runtime_invoke(g_m_core_get_instance, NULL, NULL, &ec);
            if (ec) core = NULL;
        } else if (g_f_core_instance && s_field_static_get) {
            s_field_static_get(g_f_core_instance, &core);
        }
        if (core && g_m_core_get_audio) {
            void* ea = NULL;
            am = s_runtime_invoke(g_m_core_get_audio, core, NULL, &ea);
            if (ea) am = NULL;
        }
    }
    if (!is_unity_obj_alive(am)) am = find_first_unity_obj_of_type(g_t_audio_mgr);
    if (!is_unity_obj_alive(am)) return 0;

    void* sl = g_f_am_sfx_lib ? cb_get_ref_field(am, g_f_am_sfx_lib) : NULL;
    if (!is_unity_obj_alive(sl)) sl = find_first_unity_obj_of_type(g_t_sfx_lib);
    if (!is_unity_obj_alive(sl)) return 0;

    void* ga[1] = { &ch };
    void* exc = NULL;
    void* cid_box = s_runtime_invoke(g_m_am_get_voice_col, am, ga, &exc);
    if (exc || !cid_box) {
        diag_log("CB_VOICE", "char=%d get_voice_col fail exc=%p", (int)ch, exc);
        return 1;
    }
    int32_t col_id = *(const int32_t*)((const uint8_t*)cid_box + 0x10);
    void* sa[1] = { &col_id };
    exc = NULL;
    void* sfx_col = s_runtime_invoke(g_m_sl_get_col, sl, sa, &exc);
    if (exc || !is_unity_obj_alive(sfx_col)) {
        diag_log("CB_VOICE", "char=%d col_id=%d sfx_col=NULL exc=%p", (int)ch, (int)col_id, exc);
        return 1;
    }

    void* carr = cb_get_ref_field(sfx_col, g_f_sc_containers);
    if (!carr) {
        diag_log("CB_VOICE", "char=%d col_id=%d containers=NULL", (int)ch, (int)col_id);
        return 1;
    }
    int32_t clen = *(const int32_t*)((const uint8_t*)carr + 0x18);
    void** items = (void**)((uint8_t*)carr + 0x20);
    if (clen <= 0) return 0;

    if (g_cb_voice_applied_char != ch) cb_restore_voices();
    CbOrigVoice* ov = &g_cb_orig_voice[ch];
    if (!ov->saved) {
        ov->saved = 1;
        ov->containers_arr = carr;
        if (s_gchandle_new) ov->containers_gc = s_gchandle_new(carr, 0);
        for (int s = 0; s < SM_VOICE_SLOTS; s++) ov->cont_idx[s] = -1;
    }
    g_cb_voice_applied_char = (int)ch;

    int slots_patched = 0, clips_total = 0, clips_miss = 0;
    for (int s = 0; s < SM_VOICE_SLOTS; s++) {
        int want_n = man->voice_counts[s];
        int32_t want_id = g_cb_voice_clip_ids[s];
        if (want_n <= 0 || want_id == -9999) continue;

        int found_idx = -1;
        void* f_clips = NULL;
        void* f_last = NULL;
        for (int32_t i = 0; i < clen; i++) {
            void* cont = items[i];
            if (!cont || (uintptr_t)cont < 0x10000u) continue;
            void* k_cont = s_object_get_class ? s_object_get_class(cont) : NULL;
            if (!k_cont) continue;
            void* f_id = s_class_get_field(k_cont, "clipID");
            if (!f_id) continue;
            int32_t cid = -9999;
            s_field_get(cont, f_id, &cid);
            if (cid == want_id) {
                found_idx = i;
                f_clips = s_class_get_field(k_cont, "clips");
                f_last = s_class_get_field(k_cont, "lastRandomClip");
                break;
            }
        }
        if (found_idx < 0 || !f_clips) continue;

        void* loaded[SM_MAX_VOICE_CLIPS];
        int lc = 0;
        for (int k = 0; k < want_n && k < SM_MAX_VOICE_CLIPS; k++) {
            const char* key = man->voice_keys[s][k];
            if (!key[0]) continue;
            void* ks = s_string_new(key);
            if (!ks) { clips_miss++; continue; }
            void* la[2] = { ks, g_t_audioclip };
            void* e2 = NULL;
            void* clip = s_runtime_invoke(g_m_ab_load_asset, ab, la, &e2);
            if (!e2 && is_unity_obj_alive(clip)) {
                if (g_m_ac_load_data) {
                    void* e3 = NULL;
                    s_runtime_invoke(g_m_ac_load_data, clip, NULL, &e3);
                }
                loaded[lc++] = clip;
            } else {
                clips_miss++;
            }
        }
        if (lc <= 0) continue;

        void* cont = items[found_idx];
        if (ov->cont_idx[s] < 0) {
            ov->cont_idx[s] = found_idx;
            ov->orig_clips[s] = cb_get_ref_field(cont, f_clips);
            if (ov->orig_clips[s] && s_gchandle_new) {
                ov->orig_clips_gc[s] = s_gchandle_new(ov->orig_clips[s], 0);
            }
        }
        void* new_arr = s_array_new(g_k_audioclip, (uintptr_t)lc);
        if (!new_arr) continue;
        void** dst = (void**)((uint8_t*)new_arr + 0x20);
        for (int k = 0; k < lc; k++) dst[k] = loaded[k];
        if (s_gchandle_free) {
            for (int k = 0; k < g_cb_custom_voice_cnt[s]; k++) {
                if (g_cb_custom_voice_gcs[s][k]) s_gchandle_free(g_cb_custom_voice_gcs[s][k]);
                g_cb_custom_voice_gcs[s][k] = 0;
            }
            if (g_cb_custom_voice_arr_gcs[s]) {
                s_gchandle_free(g_cb_custom_voice_arr_gcs[s]);
                g_cb_custom_voice_arr_gcs[s] = 0;
            }
        }
        g_cb_custom_voice_cnt[s] = 0;
        if (s_gchandle_new) {
            for (int k = 0; k < lc; k++) {
                g_cb_custom_voice_gcs[s][k] = s_gchandle_new(loaded[k], 0);
            }
            g_cb_custom_voice_cnt[s] = lc;
            g_cb_custom_voice_arr_gcs[s] = s_gchandle_new(new_arr, 0);
        }
        s_field_set(cont, f_clips, new_arr);
        if (f_last) { int32_t z = 0; s_field_set(cont, f_last, &z); }
        slots_patched++;
        clips_total += lc;
    }
    if (slots_patched == 0) {
        char ids_buf[192];
        int pos = 0;
        ids_buf[0] = '\0';
        for (int32_t i = 0; i < clen && i < 24 && pos < (int)sizeof(ids_buf) - 16; i++) {
            void* cont = items[i];
            if (!cont || (uintptr_t)cont < 0x10000u) continue;
            void* k_cont = s_object_get_class ? s_object_get_class(cont) : NULL;
            void* f_id = k_cont ? s_class_get_field(k_cont, "clipID") : NULL;
            int32_t cid = -9999;
            if (f_id) s_field_get(cont, f_id, &cid);
            pos += snprintf(ids_buf + pos, sizeof(ids_buf) - (size_t)pos, "%s%d", pos ? "," : "", (int)cid);
        }
        diag_log("CB_VOICE", "char=%d col_id=%d slots=0 clips=0 miss=%d clen=%d ids=[%s]",
                 (int)ch, (int)col_id, clips_miss, (int)clen, ids_buf);
    } else {
        diag_log("CB_VOICE", "char=%d col_id=%d slots=%d clips=%d miss=%d",
                 (int)ch, (int)col_id, slots_patched, clips_total, clips_miss);
    }
    return 1;
}

static void apply_cb_media_for_skin(void* pl, void* ab, const SkinManifest* man) {
    g_cb_media_pending_graf = 0;
    g_cb_media_pending_voice = 0;
    g_cb_media_retry_frames = 0;
    g_cb_media_retry_tries = 0;
    if (!man || !man->valid) return;
    if (man->has_graf) {
        if (!cb_try_apply_graffiti(pl, ab, man)) g_cb_media_pending_graf = 1;
    }
    if (man->has_voices) {
        if (!cb_try_apply_voices(pl, ab, man)) g_cb_media_pending_voice = 1;
    }
}

static void tick_cb_media_retry(void* pl) {
    if (!g_cb_media_pending_graf && !g_cb_media_pending_voice) return;
    if (!is_unity_obj_alive(g_active_bundle) || !g_active_manifest_valid || !is_unity_obj_alive(pl)) {
        g_cb_media_pending_graf = 0;
        g_cb_media_pending_voice = 0;
        return;
    }
    if (++g_cb_media_retry_frames < 60) return;
    g_cb_media_retry_frames = 0;
    if (++g_cb_media_retry_tries > 10) {
        g_cb_media_pending_graf = 0;
        g_cb_media_pending_voice = 0;
        return;
    }
    if (g_cb_media_pending_graf && cb_try_apply_graffiti(pl, g_active_bundle, &g_active_manifest))
        g_cb_media_pending_graf = 0;
    if (g_cb_media_pending_voice && cb_try_apply_voices(pl, g_active_bundle, &g_active_manifest))
        g_cb_media_pending_voice = 0;
}
static void clear_custom_skin_on_player(void) {
    g_applied_skin_path[0] = '\0';
    cb_restore_media();
    g_active_manifest_valid = 0;
    if (g_has_orig_cv_blink && g_f_cv_can_blink && s_field_set && is_unity_obj_alive(g_orig_blink_cv)) {
        uint8_t ob = g_orig_cv_blink;
        s_field_set(g_orig_blink_cv, g_f_cv_can_blink, &ob);
    }
    g_has_orig_cv_blink = 0;
    g_orig_blink_cv = NULL;
    /* If full CrewBoom CharacterVisual swap is active, restore original CV & destroy wrapper first */
    if (g_cb_swapped_active) {
        cb_restore_orig_visual();
    }
    /* IMPORTANT: restore moved props BEFORE destroying g_custom_prefab_go! */
    restore_moved_props();
    g_anim_is_human = 0;
    g_last_anim_ctrl = NULL;
    for (int i = 0; i < 8; i++) g_last_anim_state[i] = 0;
    if (s_gchandle_free && g_custom_anim_gc) { s_gchandle_free(g_custom_anim_gc); g_custom_anim_gc = 0; }
    g_custom_anim = NULL;

    if (g_m_mat_set_tex) {
        for (int i = 0; i < g_orig_mat_tex_count; i++) {
            if (is_unity_obj_alive(g_orig_mat_tex[i].mat) && g_orig_mat_tex[i].orig_tex) {
                void* a[1] = { g_orig_mat_tex[i].orig_tex };
                void* exc = NULL;
                s_runtime_invoke(g_m_mat_set_tex, g_orig_mat_tex[i].mat, a, &exc);
            }
        }
    }
    g_orig_mat_tex_count = 0;
    if (g_m_smr_set_mesh && is_unity_obj_alive(g_orig_smr) && is_unity_obj_alive(g_orig_smr_mesh)) {
        void* a[1] = { g_orig_smr_mesh };
        void* exc = NULL;
        s_runtime_invoke(g_m_smr_set_mesh, g_orig_smr, a, &exc);
    }
    g_orig_smr = NULL;
    g_orig_smr_mesh = NULL;
    if (g_m_rend_set_en) {
        for (int i = 0; i < g_orig_rend_count; i++) {
            if (is_unity_obj_alive(g_orig_rends[i])) {
                uint8_t on = g_orig_rend_en[i];
                void* a[1] = { &on }; void* exc = NULL;
                s_runtime_invoke(g_m_rend_set_en, g_orig_rends[i], a, &exc);
            }
        }
    }
    g_orig_rend_count = 0;
    void* dfn = g_m_uobj_destroy_imm1 ? g_m_uobj_destroy_imm1 : g_m_uobj_destroy1;
    if (dfn && is_unity_obj_alive(g_custom_prefab_go)) {
        void* a[1] = { g_custom_prefab_go }; void* exc = NULL;
        s_runtime_invoke(dfn, NULL, a, &exc);
    }
    if (s_gchandle_free && g_custom_prefab_gc) { s_gchandle_free(g_custom_prefab_gc); g_custom_prefab_gc = 0; }
    g_custom_prefab_go = NULL;
    for (int i = 0; i < g_custom_mat_count; i++) {
        if (dfn && is_unity_obj_alive(g_custom_mats[i])) {
            void* a[1] = { g_custom_mats[i] }; void* exc = NULL;
            s_runtime_invoke(dfn, NULL, a, &exc);
        }
        if (s_gchandle_free && g_custom_mat_gcs[i]) s_gchandle_free(g_custom_mat_gcs[i]);
        g_custom_mat_gcs[i] = 0;
        g_custom_mats[i] = NULL;
    }
    g_custom_mat_count = 0;
    if (s_gchandle_free && g_custom_tex_gc) { s_gchandle_free(g_custom_tex_gc); g_custom_tex_gc = 0; }
    if (s_gchandle_free && g_custom_mesh_gc) { s_gchandle_free(g_custom_mesh_gc); g_custom_mesh_gc = 0; }
    g_custom_tex_obj = NULL;
    g_custom_mesh_obj = NULL;
    if (g_m_ab_unload && is_unity_obj_alive(g_active_bundle)) {
        uint8_t u = 1; void* a[1] = { &u }; void* exc = NULL;
        s_runtime_invoke(g_m_ab_unload, g_active_bundle, a, &exc);
    }
    if (s_gchandle_free && g_active_bundle_gc) { s_gchandle_free(g_active_bundle_gc); g_active_bundle_gc = 0; }
    g_active_bundle = NULL;
}

static void apply_skin_from_args(void* pl, const char* path, const char* prefab_n, const char* mesh_n, const char* tex_n, const char* rends_n, int outfit_idx) {
    if (!pl || !path) return;
    set_skin_err("");
    __atomic_store_n(&g_skin_diag, 1u << 0, __ATOMIC_RELAXED);
    size_t plen = strlen(path);
    int is_png = (plen > 4 && (strcasecmp(path + plen - 4, ".png") == 0 || strcasecmp(path + plen - 4, ".jpg") == 0 || (plen > 5 && strcasecmp(path + plen - 5, ".jpeg") == 0)));
    if (is_png) {
        if (s_array_new && g_k_byte && g_k_tex2d && g_m_tex2d_ctor2 && g_m_img_load && s_object_new) {
            FILE* fp = fopen(path, "rb");
            if (fp) {
                fseek(fp, 0, SEEK_END);
                long fsz = ftell(fp);
                fseek(fp, 0, SEEK_SET);
                if (fsz > 0 && fsz < 16 * 1024 * 1024) {
                    void* barr = s_array_new(g_k_byte, (uintptr_t)fsz);
                    if (barr) {
                        size_t nr = fread((uint8_t*)barr + 0x20, 1, (size_t)fsz, fp);
                        if (nr == (size_t)fsz) {
                            void* tex = s_object_new(g_k_tex2d);
                            if (tex) {
                                int32_t w = 2, h = 2;
                                void* cargs[2] = { &w, &h };
                                void* exc = NULL;
                                s_runtime_invoke(g_m_tex2d_ctor2, tex, cargs, &exc);
                                if (!exc) {
                                    void* largs[2] = { tex, barr };
                                    void* exc2 = NULL;
                                    s_runtime_invoke(g_m_img_load, NULL, largs, &exc2);
                                    if (!exc2 && is_unity_obj_alive(tex)) {
                                        if (s_gchandle_free && g_custom_tex_gc) { s_gchandle_free(g_custom_tex_gc); g_custom_tex_gc = 0; }
                                        g_custom_tex_obj = tex;
                                        if (s_gchandle_new) g_custom_tex_gc = s_gchandle_new(tex, 0);
                                        apply_tex_to_player_visual(pl, tex);
                                        __atomic_fetch_or(&g_skin_diag, 1u << 4, __ATOMIC_RELAXED);
                                    }
                                }
                            }
                        }
                    }
                }
                fclose(fp);
            }
        }
    } else if (g_m_ab_load_file && s_string_new) {
        struct stat st_b;
        if (stat(path, &st_b) != 0 || st_b.st_size <= 0) {
            set_skin_err("stat errno=%d sz=%lld", errno, (long long)(stat(path, &st_b) == 0 ? st_b.st_size : -1));
            __atomic_fetch_or(&g_skin_diag, 1u << 9, __ATOMIC_RELAXED);
            return;
        }
        brc_cbb_set_diag_logger(diag_log_cb);
        char rep_info[224];
        rep_info[0] = '\0';
        int rep_rc = brc_repair_bundle_file(path, rep_info, (int)sizeof(rep_info));
        set_crash_step("apply_skin_load");
        snprintf(g_skin_path_shadow, sizeof(g_skin_path_shadow), "%s", path);
        diag_log("SKIN", "apply path=%s sz=%lld outfit=%d repair_rc=%d (%s)",
                 path, (long long)st_b.st_size, outfit_idx, rep_rc, rep_info);
        if (stat(path, &st_b) != 0) st_b.st_size = -1;
        load_skin_manifest_for_bundle(path, &g_active_manifest);
        g_active_manifest_valid = g_active_manifest.valid;
        { int vc = 0; for (int vi = 0; vi < SM_VOICE_SLOTS; vi++) vc += g_active_manifest.voice_counts[vi];
          diag_log("CB_MEDIA_MAN", "graf=%d('%s'/'%s' '%s'/'%s') voices=%d(%d clips)", g_active_manifest.has_graf, g_active_manifest.graf_asset, g_active_manifest.graf_tex_asset, g_active_manifest.graf_title, g_active_manifest.graf_artist, g_active_manifest.has_voices, vc); }
        diag_log("SKIN", "manifest valid=%d ppf='%s' outfits=%d blink=%d/%d free=%d/%d bounce=%d/%d ms=%d",
                 g_active_manifest.valid, g_active_manifest.primary_prefab, g_active_manifest.outfit_count,
                 g_active_manifest.has_can_blink, g_active_manifest.can_blink,
                 g_active_manifest.has_freestyle_anim, g_active_manifest.freestyle_anim,
                 g_active_manifest.has_bounce_anim, g_active_manifest.bounce_anim,
                 g_active_manifest.default_movestyle);
        snprintf(g_applied_skin_path, sizeof(g_applied_skin_path), "%s", path);
        void* pstr = s_string_new(path);
        if (!pstr) {
            set_skin_err("pstr=NULL");
            __atomic_fetch_or(&g_skin_diag, 1u << 8, __ATOMIC_RELAXED);
            return;
        }
        {
            void* args[1] = { pstr };
            void* exc = NULL;
            set_crash_step("apply_skin_LoadFromFile");
            void* ab = s_runtime_invoke(g_m_ab_load_file, NULL, args, &exc);
            g_skin_diag_shadow = __atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED);
            diag_log("SKIN", "LoadFromFile -> ab=%p exc=%p sz=%lld", ab, exc, (long long)st_b.st_size);
            if (!exc && is_unity_obj_alive(ab)) {
                __atomic_fetch_or(&g_skin_diag, 1u << 1, __ATOMIC_RELAXED);
                if (s_gchandle_free && g_active_bundle_gc) { s_gchandle_free(g_active_bundle_gc); g_active_bundle_gc = 0; }
                g_active_bundle = ab;
                if (s_gchandle_new) g_active_bundle_gc = s_gchandle_new(ab, 0);
                set_crash_step("apply_skin_find_prefab");
                void* loaded_go = find_prefab_in_bundle(ab, prefab_n, &g_active_manifest);
                diag_log("SKIN", "find_prefab -> go=%p prefab_n='%s'", loaded_go, prefab_n ? prefab_n : "");
                if (is_unity_obj_alive(loaded_go)) {
                    set_crash_step("apply_skin_apply_prefab");
                    apply_prefab_to_player_visual(pl, ab, loaded_go, &g_active_manifest, outfit_idx, rends_n);
                    g_skin_diag_shadow = __atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED);
                    set_crash_step("apply_skin_done");
                    diag_log("SKIN", "apply_prefab done diag=0x%x",
                             __atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED));
                    apply_cb_media_for_skin(pl, ab, &g_active_manifest);
                } else {
                    __atomic_fetch_or(&g_skin_diag, 1u << 10, __ATOMIC_RELAXED);
                    if (mesh_n && mesh_n[0] && g_m_ab_load_asset && g_t_mesh) {
                        void* ms = s_string_new(mesh_n);
                        if (ms) {
                            void* la[2] = { ms, g_t_mesh };
                            void* exc2 = NULL;
                            void* loaded_mesh = s_runtime_invoke(g_m_ab_load_asset, ab, la, &exc2);
                            if (!exc2 && is_unity_obj_alive(loaded_mesh)) {
                                if (s_gchandle_free && g_custom_mesh_gc) { s_gchandle_free(g_custom_mesh_gc); g_custom_mesh_gc = 0; }
                                g_custom_mesh_obj = loaded_mesh;
                                if (s_gchandle_new) g_custom_mesh_gc = s_gchandle_new(loaded_mesh, 0);
                                apply_mesh_to_player_visual(pl, loaded_mesh);
                                __atomic_fetch_or(&g_skin_diag, 1u << 3, __ATOMIC_RELAXED);
                            }
                        }
                    }
                    if (tex_n && tex_n[0] && g_m_ab_load_asset && g_t_tex2d) {
                        void* ts = s_string_new(tex_n);
                        if (ts) {
                            void* la[2] = { ts, g_t_tex2d };
                            void* exc2 = NULL;
                            void* loaded_tex = s_runtime_invoke(g_m_ab_load_asset, ab, la, &exc2);
                            if (!exc2 && is_unity_obj_alive(loaded_tex)) {
                                if (s_gchandle_free && g_custom_tex_gc) { s_gchandle_free(g_custom_tex_gc); g_custom_tex_gc = 0; }
                                g_custom_tex_obj = loaded_tex;
                                if (s_gchandle_new) g_custom_tex_gc = s_gchandle_new(loaded_tex, 0);
                                apply_tex_to_player_visual(pl, loaded_tex);
                                __atomic_fetch_or(&g_skin_diag, 1u << 4, __ATOMIC_RELAXED);
                            }
                        }
                    }
                }
            } else {
                char eb[128];
                format_il2cpp_exc(exc, eb, sizeof(eb));
                set_skin_err("ab=%p sz=%lld %s", ab, (long long)st_b.st_size, eb);
                __atomic_fetch_or(&g_skin_diag, 1u << 9, __ATOMIC_RELAXED);
            }
        }
    } else if (!is_png) {
        set_skin_err("syms lf=%p sn=%p", g_m_ab_load_file, s_string_new);
        __atomic_fetch_or(&g_skin_diag, 1u << 8, __ATOMIC_RELAXED);
    }
}

static void apply_player_movestyle(void* pl, int st) {
    if (!is_unity_obj_alive(pl) || st < 0 || st > 4) return;
    int32_t ms = (int32_t)st;
    if (ms == 0) {
        if (g_m_pl_switch_eq_style) {
            uint8_t set = 0, air = 0, prop = 1, eff = 0;
            void* a[4] = { &set, &air, &prop, &eff };
            void* exc = NULL;
            s_runtime_invoke(g_m_pl_switch_eq_style, pl, a, &exc);
            if (!exc) return;
        }
        if (g_m_pl_set_move_style) {
            uint8_t prop = 1, anim = 1, spec = 0;
            void* a[4] = { &ms, &prop, &anim, &spec };
            void* exc = NULL;
            s_runtime_invoke(g_m_pl_set_move_style, pl, a, &exc);
        }
        return;
    }
    if (g_m_pl_set_eq_style) {
        uint8_t prop = 1, anim = 1;
        void* a[3] = { &ms, &prop, &anim };
        void* exc = NULL;
        s_runtime_invoke(g_m_pl_set_eq_style, pl, a, &exc);
        if (!exc) {
            int32_t cur_ms = -1;
            if (g_f_pl_move_style) s_field_get(pl, g_f_pl_move_style, &cur_ms);
            if (cur_ms != ms && g_m_pl_switch_eq_style) {
                uint8_t set = 1, air = 0, sprop = 1, eff = 0;
                void* sa[4] = { &set, &air, &sprop, &eff };
                void* e2 = NULL;
                s_runtime_invoke(g_m_pl_switch_eq_style, pl, sa, &e2);
            }
            if (ms != 4) return;
        }
    }
    if (g_m_pl_set_move_style) {
        uint8_t prop = 1, anim = 1, spec = (ms == 4) ? 1 : 0;
        void* a[4] = { &ms, &prop, &anim, &spec };
        void* exc = NULL;
        s_runtime_invoke(g_m_pl_set_move_style, pl, a, &exc);
        if (ms == 4) {
            char eb[96] = "ok";
            if (exc) format_il2cpp_exc(exc, eb, sizeof(eb));
            log_cb_spec_skate_diag_once(pl, eb);
            void* cur_cv = g_cb_swapped_active ? g_cb_new_cv : cb_get_ref_field(pl, g_f_pl_char_visual);
            cb_ensure_special_skateboard(pl, cur_cv);
        }
    } else if (ms == 4) {
        log_cb_spec_skate_diag_once(pl, "no_set_move_style");
    }
}

static int try_inplace_outfit_switch(void* cv, const char* path, int outfit_idx, const char* active_rends) {
    if (!g_active_manifest_valid || !path || !path[0]) return 0;
    if (strcmp(g_applied_skin_path, path) != 0) return 0;
    if (!is_unity_obj_alive(g_custom_prefab_go) || !is_unity_obj_alive(g_active_bundle)) return 0;
    if (!is_unity_obj_alive(cv) || !g_m_comp_get_go) return 0;
    void* exc = NULL;
    void* cv_go = s_runtime_invoke(g_m_comp_get_go, cv, NULL, &exc);
    if (exc || !is_unity_obj_alive(cv_go)) return 0;
    void* sh_ambient = find_fallback_shader(cv_go);
    void* sh_cutoff = find_cutout_shader(sh_ambient);

    void* prev_mats[MAX_CUSTOM_MATS];
    uint32_t prev_gcs[MAX_CUSTOM_MATS];
    int prev_cnt = g_custom_mat_count;
    for (int i = 0; i < prev_cnt; i++) {
        prev_mats[i] = g_custom_mats[i];
        prev_gcs[i] = g_custom_mat_gcs[i];
        g_custom_mats[i] = NULL;
        g_custom_mat_gcs[i] = 0;
    }
    g_custom_mat_count = 0;

    apply_outfit_and_mats_to_inst(g_custom_prefab_go, g_active_bundle, &g_active_manifest, outfit_idx, sh_ambient, sh_cutoff, active_rends);
    if (g_cb_swapped_active && is_unity_obj_alive(g_cb_new_cv)) {
        void* first_smr = NULL;
        if (g_cb_own_rend_count > 0 && g_k_smr) {
            void* first_alive_smr = NULL;
            for (int oi = 0; oi < g_cb_own_rend_count; oi++) {
                void* r = g_cb_own_rends[oi];
                if (!is_unity_obj_alive(r) || !is_obj_instance_of(r, g_k_smr)) continue;
                if (!first_alive_smr) first_alive_smr = r;
                if (g_m_rend_get_en) {
                    void* ee = NULL;
                    void* eb = s_runtime_invoke(g_m_rend_get_en, r, NULL, &ee);
                    if (!ee && eb && *(const uint8_t*)((const uint8_t*)eb + 0x10) != 0) { first_smr = r; break; }
                } else {
                    first_smr = r;
                    break;
                }
            }
            if (!first_smr) first_smr = first_alive_smr;
        } else {
            first_smr = cb_find_first_active_smr(g_custom_prefab_go);
        }
        if (is_unity_obj_alive(first_smr) && g_f_cv_main_rend && s_field_set) {
            s_field_set(g_cb_new_cv, g_f_cv_main_rend, first_smr);
            if (is_unity_obj_alive(g_cb_swap_pl) && g_f_pl_char_mesh && g_m_smr_get_mesh) {
                void* em = NULL;
                void* sm = s_runtime_invoke(g_m_smr_get_mesh, first_smr, NULL, &em);
                if (!em && is_unity_obj_alive(sm)) s_field_set(g_cb_swap_pl, g_f_pl_char_mesh, sm);
            }
        }
    } else {
        keep_orig_renderers_hidden();
    }

    void* dfn = g_m_uobj_destroy_imm1 ? g_m_uobj_destroy_imm1 : g_m_uobj_destroy1;
    for (int i = 0; i < prev_cnt; i++) {
        int used = 0;
        for (int j = 0; j < g_custom_mat_count; j++) {
            if (g_custom_mats[j] == prev_mats[i]) { used = 1; break; }
        }
        if (!used && dfn && is_unity_obj_alive(prev_mats[i])) {
            void* a[1] = { prev_mats[i] }; void* e2 = NULL;
            s_runtime_invoke(dfn, NULL, a, &e2);
        }
        if (s_gchandle_free && prev_gcs[i]) s_gchandle_free(prev_gcs[i]);
    }
    return 1;
}

static void tick_character_and_skin_on_main_thread(void) {
    if (!g_f_wh_instance || !g_f_wh_cur_player) return;

    void* wh = NULL;
    s_field_static_get(g_f_wh_instance, &wh);
    if (!is_unity_obj_alive(wh)) return;
    void* pl = NULL;
    s_field_get(wh, g_f_wh_cur_player, &pl);
    if (!is_unity_obj_alive(pl)) {
        g_applied_pl = NULL;
        g_applied_cv = NULL;
        g_applied_cc = -999;
        g_skin_apply_failed = 0;
        return;
    }

    void* cv = NULL;
    if (g_f_pl_char_visual) s_field_get(pl, g_f_pl_char_visual, &cv);
    if (!is_unity_obj_alive(cv)) return;

    int do_look = 0, ch = -1, outf = -1, st = -1;
    int do_clear = 0, do_skin = 0;
    int req_outfit = 0;
    uint32_t cur_gen = 0;
    int desired_outfit = 0;
    char* path = NULL;
    char* prefab_n = NULL;
    char* mesh_n = NULL;
    char* tex_n = NULL;
    char* rends_n = NULL;

    pthread_mutex_lock(&g_skin_lock);
    if (g_look_req_pending) {
        do_look = 1;
        ch = g_look_char_id;
        outf = g_look_outfit_id;
        st = g_look_style_id;
        g_look_req_pending = 0;
    }
    if (g_skin_clear_req) {
        do_clear = 1;
        g_skin_clear_req = 0;
    }
    if (g_skin_req_pending) {
        do_skin = 1;
        path = g_skin_req_path; g_skin_req_path = NULL;
        prefab_n = g_skin_req_prefab; g_skin_req_prefab = NULL;
        mesh_n = g_skin_req_mesh; g_skin_req_mesh = NULL;
        tex_n = g_skin_req_tex; g_skin_req_tex = NULL;
        rends_n = g_skin_req_rends; g_skin_req_rends = NULL;
        req_outfit = g_skin_req_outfit;
        g_skin_req_pending = 0;
    }
    desired_outfit = g_desired_outfit_id;
    cur_gen = g_skin_gen;
    pthread_mutex_unlock(&g_skin_lock);

    if (do_look) {
        int32_t pre_cc = -1;
        if (g_f_pl_char) s_field_get(pl, g_f_pl_char, &pre_cc);
        int same_char_alive = (ch >= 0 && (int32_t)ch == pre_cc && is_unity_obj_alive(cv));
        if (ch >= 0 && !same_char_alive && g_m_pl_set_char) {
            diag_log("TICK", "do_look set_char %d->%d outf=%d st=%d", (int)pre_cc, ch, outf, st);
            clear_custom_skin_on_player();
            g_skin_is_bound = 0;
            g_skin_apply_failed = 0;
            if (!do_skin) {
                pthread_mutex_lock(&g_skin_lock);
                g_manual_skin_active = 0;
                pthread_mutex_unlock(&g_skin_lock);
            }
            int32_t c = (int32_t)ch;
            int32_t o = (int32_t)(outf >= 0 ? outf : 0);
            void* a[2] = { &c, &o };
            void* exc = NULL;
            s_runtime_invoke(g_m_pl_set_char, pl, a, &exc);
            if (!exc && g_m_pl_init_visual) {
                void* ev = NULL;
                s_runtime_invoke(g_m_pl_init_visual, pl, NULL, &ev);
            }
            if (!exc && g_m_pl_init_anim) {
                void* ea = NULL;
                s_runtime_invoke(g_m_pl_init_anim, pl, NULL, &ea);
            }
            if (g_f_pl_char_visual) s_field_get(pl, g_f_pl_char_visual, &cv);
            g_applied_cc = -999;
        } else if (outf >= 0) {
            int outf_changed = (outf != desired_outfit || outf != g_applied_outfit);
            if (outf_changed && g_m_pl_set_outfit) {
                int32_t o = (int32_t)outf;
                void* a[1] = { &o };
                void* exc = NULL;
                s_runtime_invoke(g_m_pl_set_outfit, pl, a, &exc);
            }
            pthread_mutex_lock(&g_skin_lock);
            g_desired_outfit_id = outf;
            desired_outfit = outf;
            if (g_manual_skin_active) g_manual_skin_outfit = outf;
            if (pre_cc >= 0 && pre_cc < MAX_BOUND_CHARS && g_bound_skins[pre_cc].enabled) {
                g_bound_skins[pre_cc].outfit = outf;
            }
            if (outf_changed) {
                g_skin_gen++;
            }
            cur_gen = g_skin_gen;
            pthread_mutex_unlock(&g_skin_lock);
        }
        if (st >= 0) {
            diag_log("TICK", "do_look movestyle=%d (cc=%d ch=%d outf=%d)", st, (int)pre_cc, ch, outf);
            apply_player_movestyle(pl, st);
        }
    }

    if (do_clear) {
        clear_custom_skin_on_player();
        set_skin_err("");
        __atomic_store_n(&g_skin_diag, 0u, __ATOMIC_RELAXED);
        g_skin_is_bound = 0;
        g_skin_apply_failed = 0;
        g_skin_retry_count = 0;
        pthread_mutex_lock(&g_skin_lock);
        g_manual_skin_active = 0;
        if (g_manual_skin_path) { free(g_manual_skin_path); g_manual_skin_path = NULL; }
        if (g_manual_skin_prefab) { free(g_manual_skin_prefab); g_manual_skin_prefab = NULL; }
        if (g_manual_skin_mesh) { free(g_manual_skin_mesh); g_manual_skin_mesh = NULL; }
        if (g_manual_skin_tex) { free(g_manual_skin_tex); g_manual_skin_tex = NULL; }
        if (g_manual_skin_rends) { free(g_manual_skin_rends); g_manual_skin_rends = NULL; }
        pthread_mutex_unlock(&g_skin_lock);
        g_applied_pl = pl;
        g_applied_cv = cv;
        g_applied_skin_gen = cur_gen;
    }

    int32_t cc = -1;
    if (g_f_pl_char) s_field_get(pl, g_f_pl_char, &cc);

    if (do_skin && path) {
        diag_log("TICK", "do_skin cc=%d outfit=%d gen=%u path=%s", (int)cc, req_outfit, cur_gen, path);
        if (!do_clear) clear_custom_skin_on_player();
        pthread_mutex_lock(&g_skin_lock);
        if (g_manual_skin_path) free(g_manual_skin_path);
        if (g_manual_skin_prefab) free(g_manual_skin_prefab);
        if (g_manual_skin_mesh) free(g_manual_skin_mesh);
        if (g_manual_skin_tex) free(g_manual_skin_tex);
        if (g_manual_skin_rends) free(g_manual_skin_rends);
        g_manual_skin_path = strdup(path);
        g_manual_skin_prefab = prefab_n ? strdup(prefab_n) : NULL;
        g_manual_skin_mesh = mesh_n ? strdup(mesh_n) : NULL;
        g_manual_skin_tex = tex_n ? strdup(tex_n) : NULL;
        g_manual_skin_rends = rends_n ? strdup(rends_n) : NULL;
        g_manual_skin_outfit = req_outfit;
        g_manual_skin_active = 1;
        pthread_mutex_unlock(&g_skin_lock);

        g_skin_apply_failed = 0;
        g_skin_retry_count = 0;
        apply_skin_from_args(pl, path, prefab_n, mesh_n, tex_n, rends_n, req_outfit);
        if (is_unity_obj_alive(g_custom_prefab_go) || is_unity_obj_alive(g_custom_tex_obj) || is_unity_obj_alive(g_custom_mesh_obj)) {
            g_skin_apply_failed = 0;
        } else if ((__atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED) & (1u << 12)) != 0 && g_skin_retry_count < 8) {
            g_skin_retry_count++; g_skin_apply_failed = 0;
        } else {
            g_skin_apply_failed = 1;
        }
        if (g_f_pl_char_visual) s_field_get(pl, g_f_pl_char_visual, &cv);
        g_skin_is_bound = 0;
        g_applied_pl = pl;
        g_applied_cv = cv;
        g_applied_cc = (int)cc;
        g_applied_outfit = req_outfit;
        g_applied_skin_gen = cur_gen;
    } else {
        if (g_manual_skin_active && !do_look && pl == g_applied_pl && g_applied_cc >= 0 && cc >= 0 && (int)cc != g_applied_cc) {
            /* Player changed character in-game (e.g. at a Cypher); hand back control to bound slots */
            clear_custom_skin_on_player();
            pthread_mutex_lock(&g_skin_lock);
            g_manual_skin_active = 0;
            pthread_mutex_unlock(&g_skin_lock);
        }
        if (g_manual_skin_active) {
        int custom_alive = is_unity_obj_alive(g_custom_prefab_go) || is_unity_obj_alive(g_custom_tex_obj) || is_unity_obj_alive(g_custom_mesh_obj);
        int manual_changed = (pl != g_applied_pl || cv != g_applied_cv || desired_outfit != g_applied_outfit || cur_gen != g_applied_skin_gen);
        if (manual_changed) { g_skin_apply_failed = 0; g_skin_retry_count = 0; }
        if (manual_changed || (!custom_alive && !g_skin_apply_failed)) {
            char* mp = NULL; char* mpr = NULL; char* mm = NULL; char* mt = NULL; char* mr = NULL;
            int mo = 0;
            pthread_mutex_lock(&g_skin_lock);
            if (g_manual_skin_active && g_manual_skin_path) {
                mp = strdup(g_manual_skin_path);
                mpr = g_manual_skin_prefab ? strdup(g_manual_skin_prefab) : NULL;
                mm = g_manual_skin_mesh ? strdup(g_manual_skin_mesh) : NULL;
                mt = g_manual_skin_tex ? strdup(g_manual_skin_tex) : NULL;
                mr = g_manual_skin_rends ? strdup(g_manual_skin_rends) : NULL;
                mo = g_manual_skin_outfit;
            }
            pthread_mutex_unlock(&g_skin_lock);
            if (mp) {
                int switched = (pl == g_applied_pl && cv == g_applied_cv && is_unity_obj_alive(g_custom_prefab_go))
                    ? try_inplace_outfit_switch(cv, mp, mo, mr) : 0;
                if (!switched) {
                    diag_log("TICK", "manual_reapply pl_chg=%d cv_chg=%d outf=%d/%d gen=%u/%u alive=%d",
                             pl != g_applied_pl, cv != g_applied_cv, desired_outfit, g_applied_outfit,
                             cur_gen, g_applied_skin_gen, custom_alive);
                    clear_custom_skin_on_player();
                    apply_skin_from_args(pl, mp, mpr, mm, mt, mr, mo);
                }
                if (is_unity_obj_alive(g_custom_prefab_go) || is_unity_obj_alive(g_custom_tex_obj) || is_unity_obj_alive(g_custom_mesh_obj)) {
                    g_skin_apply_failed = 0; g_skin_retry_count = 0;
                } else if ((__atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED) & (1u << 12)) != 0 && g_skin_retry_count < 8) {
                    g_skin_retry_count++; g_skin_apply_failed = 0;
                } else {
                    g_skin_apply_failed = 1;
                }
                if (g_f_pl_char_visual) s_field_get(pl, g_f_pl_char_visual, &cv);
                g_applied_pl = pl;
                g_applied_cv = cv;
                g_applied_cc = (int)cc;
                g_applied_outfit = mo;
                g_applied_skin_gen = cur_gen;
            }
            if (mp) free(mp);
            if (mpr) free(mpr);
            if (mm) free(mm);
            if (mt) free(mt);
            if (mr) free(mr);
        }
        } else if (cc >= 0 && cc < MAX_BOUND_CHARS) {
        int has_bound = 0;
        int slot_outfit = 0;
        pthread_mutex_lock(&g_skin_lock);
        has_bound = (g_bound_skins[cc].enabled && g_bound_skins[cc].path != NULL) ? 1 : 0;
        slot_outfit = g_bound_skins[cc].outfit;
        pthread_mutex_unlock(&g_skin_lock);

        int custom_alive = is_unity_obj_alive(g_custom_prefab_go) || is_unity_obj_alive(g_custom_tex_obj) || is_unity_obj_alive(g_custom_mesh_obj);
        int bound_changed = (pl != g_applied_pl || cv != g_applied_cv || (int)cc != g_applied_cc ||
                             slot_outfit != g_applied_outfit || cur_gen != g_applied_skin_gen);
        if (bound_changed) { g_skin_apply_failed = 0; g_skin_retry_count = 0; }
        int need_update = bound_changed || (has_bound && !custom_alive && !g_skin_apply_failed);
        if (need_update) {
            char* bp = NULL; char* bpr = NULL; char* bm = NULL; char* bt = NULL; char* br = NULL;
            int has_b = 0;
            int bo = 0;
            pthread_mutex_lock(&g_skin_lock);
            if (g_bound_skins[cc].enabled && g_bound_skins[cc].path) {
                has_b = 1;
                bo = g_bound_skins[cc].outfit;
                bp = strdup(g_bound_skins[cc].path);
                bpr = g_bound_skins[cc].prefab ? strdup(g_bound_skins[cc].prefab) : NULL;
                bm = g_bound_skins[cc].mesh ? strdup(g_bound_skins[cc].mesh) : NULL;
                bt = g_bound_skins[cc].tex ? strdup(g_bound_skins[cc].tex) : NULL;
                br = g_bound_skins[cc].rends ? strdup(g_bound_skins[cc].rends) : NULL;
            }
            pthread_mutex_unlock(&g_skin_lock);

            if (has_b && bp) {
                int switched = (pl == g_applied_pl && cv == g_applied_cv && (int)cc == g_applied_cc && is_unity_obj_alive(g_custom_prefab_go))
                    ? try_inplace_outfit_switch(cv, bp, bo, br) : 0;
                if (!switched) {
                    diag_log("TICK", "bound_reapply pl_chg=%d cv_chg=%d cc=%d/%d outf=%d/%d gen=%u/%u alive=%d",
                             pl != g_applied_pl, cv != g_applied_cv, (int)cc, g_applied_cc,
                             slot_outfit, g_applied_outfit, cur_gen, g_applied_skin_gen, custom_alive);
                    clear_custom_skin_on_player();
                    apply_skin_from_args(pl, bp, bpr, bm, bt, br, bo);
                }
                if (is_unity_obj_alive(g_custom_prefab_go) || is_unity_obj_alive(g_custom_tex_obj) || is_unity_obj_alive(g_custom_mesh_obj)) {
                    g_skin_apply_failed = 0; g_skin_retry_count = 0;
                } else if ((__atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED) & (1u << 12)) != 0 && g_skin_retry_count < 8) {
                    g_skin_retry_count++; g_skin_apply_failed = 0;
                } else {
                    g_skin_apply_failed = 1;
                }
                g_skin_is_bound = 1;
            } else if (g_skin_is_bound) {
                clear_custom_skin_on_player();
                g_skin_is_bound = 0;
                g_skin_apply_failed = 0;
            } else {
                g_skin_apply_failed = 0;
            }
            if (g_f_pl_char_visual) s_field_get(pl, g_f_pl_char_visual, &cv);
            g_applied_pl = pl;
            g_applied_cv = cv;
            g_applied_cc = (int)cc;
            g_applied_outfit = bo;
            g_applied_skin_gen = cur_gen;

            if (bp) free(bp);
            if (bpr) free(bpr);
            if (bm) free(bm);
            if (bt) free(bt);
            if (br) free(br);
        }
        }
    }

    if (is_unity_obj_alive(g_custom_prefab_go) && !g_cb_swapped_active) {
        keep_orig_renderers_hidden();
        sync_custom_animator(pl, cv);
        if (__atomic_load_n(&g_late_hook_hits, __ATOMIC_RELAXED) < 2u) {
            sync_native_props_to_custom_rig();
        }
        watch_orig_props_diag();
    }

    tick_cb_media_retry(pl);
    if (path) free(path);
    if (prefab_n) free(prefab_n);
    if (mesh_n) free(mesh_n);
    if (tex_n) free(tex_n);
    if (rends_n) free(rends_n);
}

static int invoke_bool0(void* method, void* obj) {
    if (!method || !s_runtime_invoke) return 0;
    void* exc = NULL;
    void* res = s_runtime_invoke(method, obj, NULL, &exc);
    if (exc || !res) return 0;
    return (*(const uint8_t*)((const uint8_t*)res + 0x10)) != 0 ? 1 : 0;
}

static int invoke_bool1(void* method, void* obj, void* arg0) {
    if (!method || !s_runtime_invoke) return 0;
    void* args[1] = { arg0 };
    void* exc = NULL;
    void* res = s_runtime_invoke(method, obj, args, &exc);
    if (exc || !res) return 0;
    return (*(const uint8_t*)((const uint8_t*)res + 0x10)) != 0 ? 1 : 0;
}

static int compute_ui_state_on_main_thread(void) {
    if (!g_classes_ok || !g_mod_syms_resolved || !s_runtime_invoke) return UI_STATE_UNKNOWN;
    if (g_m_setup_is_showing && invoke_bool0(g_m_setup_is_showing, NULL)) return UI_STATE_MENU;
    if (g_m_splash_any_key && invoke_bool0(g_m_splash_any_key, NULL)) return UI_STATE_TITLE;

    void* core = NULL;
    if (g_m_core_get_instance) {
        void* exc = NULL;
        core = s_runtime_invoke(g_m_core_get_instance, NULL, NULL, &exc);
        if (exc) core = NULL;
    } else if (g_f_core_instance && s_field_static_get) {
        s_field_static_get(g_f_core_instance, &core);
    }
    if (!is_obj_alive(core)) return UI_STATE_MENU;

    void* ui = NULL;
    if (g_m_core_get_ui) {
        void* exc = NULL;
        ui = s_runtime_invoke(g_m_core_get_ui, core, NULL, &exc);
        if (exc) ui = NULL;
    }
    void* bm = NULL;
    if (g_m_core_get_bm) {
        void* exc = NULL;
        bm = s_runtime_invoke(g_m_core_get_bm, core, NULL, &exc);
        if (exc) bm = NULL;
    } else if (g_f_bm_instance && s_field_static_get) {
        s_field_static_get(g_f_bm_instance, &bm);
    }
    if (!is_obj_alive(ui) || !is_obj_alive(bm)) return UI_STATE_MENU;
    if (g_m_ui_is_init && !invoke_bool0(g_m_ui_is_init, ui)) return UI_STATE_MENU;
    if (g_m_bm_is_loading && invoke_bool0(g_m_bm_is_loading, bm)) return UI_STATE_MENU;
    if (g_m_ui_get_overlay) {
        void* exc = NULL;
        void* ovl = s_runtime_invoke(g_m_ui_get_overlay, ui, NULL, &exc);
        if (!exc && is_obj_alive(ovl)) {
            if (!g_m_ovl_is_loading && s_object_get_class) {
                void* ko = s_object_get_class(ovl);
                if (ko) g_m_ovl_is_loading = s_class_get_method(ko, "get_IsShowingLoadingScreen", 0);
            }
            if (g_m_ovl_is_loading && invoke_bool0(g_m_ovl_is_loading, ovl)) return UI_STATE_MENU;
        }
    }

    int in_stage = g_m_bm_is_playing ? invoke_bool0(g_m_bm_is_playing, bm) : 1;
    void* wh = NULL;
    if (g_f_wh_instance && s_field_static_get) s_field_static_get(g_f_wh_instance, &wh);
    void* seq = NULL;
    if (g_f_seq_instance && s_field_static_get) s_field_static_get(g_f_seq_instance, &seq);
    void* pl = NULL;
    if (in_stage && is_obj_alive(wh)) {
        if (g_m_wh_get_cur_player) {
            void* exc = NULL;
            pl = s_runtime_invoke(g_m_wh_get_cur_player, wh, NULL, &exc);
            if (exc) pl = NULL;
        } else if (g_f_wh_cur_player && s_field_get) {
            s_field_get(wh, g_f_wh_cur_player, &pl);
        }
        if (is_obj_alive(pl)) {
            if ((g_m_pl_is_busy_seq && invoke_bool0(g_m_pl_is_busy_seq, pl)) ||
                (is_obj_alive(seq) && g_m_seq_is_in && invoke_bool0(g_m_seq_is_in, seq))) {
                return UI_STATE_SEQUENCE;
            }
        }
    }

    if (g_m_ui_is_showing_menu && invoke_bool0(g_m_ui_is_showing_menu, ui)) {
        if (is_obj_alive(seq) && g_m_ui_is_top_menu && invoke_bool1(g_m_ui_is_top_menu, ui, seq)) {
            return UI_STATE_SEQUENCE;
        }
        if (g_f_ui_dance_ui && s_field_get && g_m_ui_is_top_menu) {
            void* dui = NULL;
            s_field_get(ui, g_f_ui_dance_ui, &dui);
            if (is_obj_alive(dui) && invoke_bool1(g_m_ui_is_top_menu, ui, dui)) return UI_STATE_GAMEPLAY;
        }
        if (g_f_ui_notif_ui && s_field_get && g_m_ui_is_top_menu) {
            void* nui = NULL;
            s_field_get(ui, g_f_ui_notif_ui, &nui);
            if (is_obj_alive(nui) && invoke_bool1(g_m_ui_is_top_menu, ui, nui)) return UI_STATE_GAMEPLAY;
        }
        return UI_STATE_MENU;
    }

    if (!in_stage || !is_obj_alive(pl)) return UI_STATE_MENU;

    int paused = 0;
    if (g_m_bm_is_paused_m) {
        paused = invoke_bool0(g_m_bm_is_paused_m, bm);
    } else if (g_f_bm_is_paused && s_field_get) {
        uint8_t pv = 0;
        s_field_get(bm, g_f_bm_is_paused, &pv);
        paused = pv ? 1 : 0;
    }
    if (paused) return UI_STATE_MENU;
    return UI_STATE_GAMEPLAY;
}

static void il2cpp_str_to_ascii(void* str_obj, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    if (!str_obj) return;
    const uint8_t* p = (const uint8_t*)str_obj;
    int32_t len = *(const int32_t*)(p + 0x10);
    if (len <= 0 || len > 512) return;
    const uint16_t* ch = (const uint16_t*)(p + 0x14);
    int j = 0;
    for (int32_t i = 0; i < len && j < cap - 1; i++) {
        uint16_t u = ch[i];
        if (u >= 0x20 && u <= 0x7E) out[j++] = (char)u;
    }
    out[j] = '\0';
}

static int invoke_get_i32(void* m, void* obj, int32_t* out) {
    if (!m || !s_runtime_invoke) return 0;
    void* exc = NULL;
    void* box = s_runtime_invoke(m, obj, NULL, &exc);
    if (exc || !box) return 0;
    *out = *(const int32_t*)((const uint8_t*)box + 0x10);
    return 1;
}

static int invoke_get_f32(void* m, void* obj, float* out) {
    if (!m || !s_runtime_invoke) return 0;
    void* exc = NULL;
    void* box = s_runtime_invoke(m, obj, NULL, &exc);
    if (exc || !box) return 0;
    *out = *(const float*)((const uint8_t*)box + 0x10);
    return 1;
}

static void invoke_set_i32(void* m, void* obj, int32_t val) {
    if (!m || !s_runtime_invoke) return;
    void* args[1] = { &val };
    void* exc = NULL;
    s_runtime_invoke(m, obj, args, &exc);
}

static void invoke_set_f32(void* m, void* obj, float val) {
    if (!m || !s_runtime_invoke) return;
    void* args[1] = { &val };
    void* exc = NULL;
    s_runtime_invoke(m, obj, args, &exc);
}

static void apply_i32_override(void* get_m, void* set_m, int active, int32_t desired, int* has_orig, int32_t* orig) {
    if (!set_m) return;
    if (active) {
        int32_t cur = 0;
        int got = invoke_get_i32(get_m, NULL, &cur);
        if (!*has_orig) {
            *orig = got ? cur : desired;
            *has_orig = 1;
        }
        if (!got || cur != desired) invoke_set_i32(set_m, NULL, desired);
    } else if (*has_orig) {
        invoke_set_i32(set_m, NULL, *orig);
        *has_orig = 0;
    }
}

static void apply_f32_override(void* get_m, void* set_m, int active, float desired, int* has_orig, float* orig) {
    if (!set_m) return;
    if (active) {
        float cur = 0.0f;
        int got = invoke_get_f32(get_m, NULL, &cur);
        if (!*has_orig) {
            *orig = got ? cur : desired;
            *has_orig = 1;
        }
        if (!got || cur < desired - 0.01f || cur > desired + 0.01f) invoke_set_f32(set_m, NULL, desired);
    } else if (*has_orig) {
        invoke_set_f32(set_m, NULL, *orig);
        *has_orig = 0;
    }
}

static void tick_gfx_on_main_thread(void) {
    if (!g_gfx_info_ready && g_m_si_gfx_ver && s_runtime_invoke) {
        char ver[64] = "", gpu[80] = "";
        void* e1 = NULL; void* s1 = s_runtime_invoke(g_m_si_gfx_ver, NULL, NULL, &e1);
        if (!e1 && s1) il2cpp_str_to_ascii(s1, ver, sizeof(ver));
        if (g_m_si_gfx_name) {
            void* e2 = NULL; void* s2 = s_runtime_invoke(g_m_si_gfx_name, NULL, NULL, &e2);
            if (!e2 && s2) il2cpp_str_to_ascii(s2, gpu, sizeof(gpu));
        }
        const char* api = ver;
        if (strstr(ver, "Vulkan")) api = "Vulkan";
        else if (strstr(ver, "OpenGL ES 3.2")) api = "OpenGL ES 3.2";
        else if (strstr(ver, "OpenGL ES 3")) api = "OpenGL ES 3";
        else if (strstr(ver, "OpenGL")) api = "OpenGL ES";
        pthread_mutex_lock(&g_mod_lock);
        if (gpu[0] && api[0]) snprintf(g_gfx_info_buf, sizeof(g_gfx_info_buf), "%s | %s", api, gpu);
        else if (api[0]) snprintf(g_gfx_info_buf, sizeof(g_gfx_info_buf), "%s", api);
        g_gfx_info_ready = 1;
        pthread_mutex_unlock(&g_mod_lock);
    }

    GfxCfg cfg;
    int dirty = 0;
    int req_w = 0, req_h = 0;
    pthread_mutex_lock(&g_mod_lock);
    cfg = g_gfx_cfg;
    dirty = g_gfx_dirty;
    g_gfx_dirty = 0;
    req_w = g_req_res_w;
    req_h = g_req_res_h;
    pthread_mutex_unlock(&g_mod_lock);

    g_gfx_tick_ctr++;
    if (g_m_scr_get_w && g_m_scr_get_h && (dirty || g_live_scr_w <= 0 || (g_gfx_tick_ctr % 60 == 0))) {
        int32_t sw = 0, sh = 0;
        if (invoke_get_i32(g_m_scr_get_w, NULL, &sw) && invoke_get_i32(g_m_scr_get_h, NULL, &sh) && sw > 0 && sh > 0) {
            int changed = 0;
            pthread_mutex_lock(&g_mod_lock);
            if (g_orig_scr_w <= 0 || g_orig_scr_h <= 0) {
                g_orig_scr_w = sw;
                g_orig_scr_h = sh;
            }
            if (g_live_scr_w != sw || g_live_scr_h != sh) changed = 1;
            g_live_scr_w = sw;
            g_live_scr_h = sh;
            pthread_mutex_unlock(&g_mod_lock);
            if (changed || dirty) {
                diag_log("DISP", "unity_scr=%dx%d orig=%dx%d req=%dx%d",
                         (int)sw, (int)sh, (int)g_orig_scr_w, (int)g_orig_scr_h, req_w, req_h);
            }
        }
    }

    int any_active = (cfg.target_fps != 0 || cfg.vsync >= 0 || cfg.msaa >= 0 ||
                      cfg.shadows >= 0 || cfg.shadow_res >= 0 || cfg.shadow_cascades > 0 ||
                      cfg.shadow_dist > 0.5f || cfg.lod_bias > 0.05f || cfg.aniso >= 0 ||
                      cfg.max_queued > 0 || cfg.post_process != 0 || cfg.dyn_bones != 0 ||
                      cfg.far_clip > 1.0f);
    int any_orig = (g_has_orig_vsync || g_has_orig_msaa || g_has_orig_sh || g_has_orig_shres ||
                    g_has_orig_shcas || g_has_orig_shdist || g_has_orig_lod || g_has_orig_aniso ||
                    g_has_orig_tfps || g_has_orig_queued || g_has_orig_far || g_has_orig_ppl ||
                    g_dbm_overridden);

    if (!any_active && !any_orig && !dirty) return;

    void* cam = NULL;
    if (g_m_cam_get_main && s_runtime_invoke) {
        void* exc = NULL;
        void* c_obj = s_runtime_invoke(g_m_cam_get_main, NULL, NULL, &exc);
        if (!exc && is_unity_obj_alive(c_obj)) cam = c_obj;
    }

    int cam_changed = (cam != NULL && cam != g_gfx_last_cam);
    if (cam_changed) {
        g_gfx_last_cam = cam;
        g_has_orig_far = 0;
        g_ppl_cached = NULL;
        g_has_orig_ppl = 0;
    }

    int periodic = (any_active && (g_gfx_tick_ctr % 60 == 0));
    if (!dirty && !cam_changed && !periodic) return;
    /* Do not call Screen.SetResolution() on Android: BrcTouchActivity owns SurfaceHolder
       setFixedSize/setSizeFromLayout, and Screen.SetResolution races surfaceChanged and
       can shift MIUI full-screen insets and Unity EventSystem touch coordinates. */

    apply_i32_override(g_m_app_get_tfps, g_m_app_set_tfps, cfg.target_fps != 0, cfg.target_fps, &g_has_orig_tfps, &g_orig_tfps);
    apply_i32_override(g_m_qs_get_vsync, g_m_qs_set_vsync, cfg.vsync >= 0, cfg.vsync, &g_has_orig_vsync, &g_orig_vsync);
    apply_i32_override(g_m_qs_get_aa, g_m_qs_set_aa, cfg.msaa >= 0, cfg.msaa, &g_has_orig_msaa, &g_orig_msaa);
    apply_i32_override(g_m_qs_get_sh, g_m_qs_set_sh, cfg.shadows >= 0, cfg.shadows, &g_has_orig_sh, &g_orig_sh);
    apply_i32_override(g_m_qs_get_shres, g_m_qs_set_shres, cfg.shadow_res >= 0, cfg.shadow_res, &g_has_orig_shres, &g_orig_shres);
    apply_i32_override(g_m_qs_get_shcas, g_m_qs_set_shcas, cfg.shadow_cascades > 0, cfg.shadow_cascades, &g_has_orig_shcas, &g_orig_shcas);
    apply_f32_override(g_m_qs_get_shdist, g_m_qs_set_shdist, cfg.shadow_dist > 0.5f, cfg.shadow_dist, &g_has_orig_shdist, &g_orig_shdist);
    apply_f32_override(g_m_qs_get_lod, g_m_qs_set_lod, cfg.lod_bias > 0.05f, cfg.lod_bias, &g_has_orig_lod, &g_orig_lod);
    apply_i32_override(g_m_qs_get_aniso, g_m_qs_set_aniso, cfg.aniso >= 0, cfg.aniso, &g_has_orig_aniso, &g_orig_aniso);

    if (g_m_qs_set_queued && (cfg.max_queued > 0 || g_has_orig_queued)) {
        if (cfg.max_queued > 0) {
            if (dirty || cam_changed || !g_has_orig_queued) {
                invoke_set_i32(g_m_qs_set_queued, NULL, cfg.max_queued);
                g_has_orig_queued = 1;
            }
        } else if (g_has_orig_queued) {
            invoke_set_i32(g_m_qs_set_queued, NULL, 2);
            g_has_orig_queued = 0;
        }
    }

    int sh_active = (cfg.shadows >= 0 || cfg.shadow_res >= 0 || cfg.shadow_cascades > 0 || cfg.shadow_dist > 0.5f);
    if ((dirty || cam_changed) && g_m_asi_notify && s_runtime_invoke && (sh_active || g_asi_overridden)) {
        void* exc = NULL;
        s_runtime_invoke(g_m_asi_notify, NULL, NULL, &exc);
        g_asi_overridden = sh_active ? 1 : 0;
    }

    if (g_f_dbm_instance && s_field_static_get && g_m_beh_set_en && (cfg.dyn_bones != 0 || g_dbm_overridden)) {
        void* dbm = NULL;
        s_field_static_get(g_f_dbm_instance, &dbm);
        if (is_unity_obj_alive(dbm)) {
            uint8_t en = (cfg.dyn_bones == 0) ? 1 : 0;
            void* args[1] = { &en };
            void* exc = NULL;
            s_runtime_invoke(g_m_beh_set_en, dbm, args, &exc);
            g_dbm_overridden = (cfg.dyn_bones != 0) ? 1 : 0;
        }
    }

    if (cam) {
        if (g_m_cam_set_far && (cfg.far_clip > 1.0f || g_has_orig_far)) {
            if (cfg.far_clip > 1.0f) {
                float cur_far = 500.0f;
                int got = invoke_get_f32(g_m_cam_get_far, cam, &cur_far);
                if (!g_has_orig_far) {
                    g_orig_far = (got && cur_far >= 50.0f) ? cur_far : 500.0f;
                    g_has_orig_far = 1;
                }
                if (!got || cur_far < cfg.far_clip - 0.5f || cur_far > cfg.far_clip + 0.5f) {
                    invoke_set_f32(g_m_cam_set_far, cam, cfg.far_clip);
                }
            } else if (g_has_orig_far) {
                invoke_set_f32(g_m_cam_set_far, cam, g_orig_far);
                g_has_orig_far = 0;
            }
        }

        if (g_t_ppl && g_m_comp_get_go && g_m_go_get_comps_children && g_m_beh_set_en &&
            (cfg.post_process != 0 || g_has_orig_ppl)) {
            if (!is_unity_obj_alive(g_ppl_cached)) {
                g_ppl_cached = NULL;
                void* exc = NULL;
                void* go = s_runtime_invoke(g_m_comp_get_go, cam, NULL, &exc);
                if (!exc && is_unity_obj_alive(go)) {
                    uint8_t inc = 1;
                    void* args[2] = { g_t_ppl, &inc };
                    exc = NULL;
                    void* arr = s_runtime_invoke(g_m_go_get_comps_children, go, args, &exc);
                    if (!exc && arr) {
                        int32_t len = *(const int32_t*)((const uint8_t*)arr + 0x18);
                        if (len > 0) {
                            void* cand = ((void**)((uint8_t*)arr + 0x20))[0];
                            if (is_unity_obj_alive(cand)) g_ppl_cached = cand;
                        }
                    }
                }
            }
            if (is_unity_obj_alive(g_ppl_cached)) {
                if (!g_has_orig_ppl) {
                    uint8_t cur_en = 1;
                    if (g_m_beh_get_en) {
                        void* exc = NULL;
                        void* box = s_runtime_invoke(g_m_beh_get_en, g_ppl_cached, NULL, &exc);
                        if (!exc && box) cur_en = *(const uint8_t*)((const uint8_t*)box + 0x10);
                    }
                    g_orig_ppl_en = cur_en;
                    if (g_f_ppl_aa_mode && s_field_get) {
                        s_field_get(g_ppl_cached, g_f_ppl_aa_mode, &g_orig_ppl_aa);
                    }
                    g_has_orig_ppl = 1;
                }
                if (cfg.post_process == 0) {
                    void* a1[1] = { &g_orig_ppl_en }; void* e1 = NULL;
                    s_runtime_invoke(g_m_beh_set_en, g_ppl_cached, a1, &e1);
                    if (g_f_ppl_aa_mode && s_field_set) s_field_set(g_ppl_cached, g_f_ppl_aa_mode, &g_orig_ppl_aa);
                    g_has_orig_ppl = 0;
                } else if (cfg.post_process == 1) {
                    uint8_t en = 1;
                    void* a1[1] = { &en }; void* e1 = NULL;
                    s_runtime_invoke(g_m_beh_set_en, g_ppl_cached, a1, &e1);
                    if (g_f_ppl_aa_mode && s_field_set) {
                        int32_t zero_aa = 0;
                        s_field_set(g_ppl_cached, g_f_ppl_aa_mode, &zero_aa);
                    }
                } else {
                    uint8_t dis = 0;
                    void* a1[1] = { &dis }; void* e1 = NULL;
                    s_runtime_invoke(g_m_beh_set_en, g_ppl_cached, a1, &e1);
                }
            }
        }
    }
}

static void mod_tick_on_main_thread(void) {
    if (g_m_time_frame_count && s_runtime_invoke) {
        void* exc = NULL;
        void* fbox = s_runtime_invoke(g_m_time_frame_count, NULL, NULL, &exc);
        if (!exc && fbox) {
            int32_t fc = *(const int32_t*)((const uint8_t*)fbox + 0x10);
            if (fc == g_last_tick_frame) return;
            g_last_tick_frame = fc;

            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            uint64_t now_ns = (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
            __atomic_store_n(&g_fps_last_ns_atomic, now_ns, __ATOMIC_RELAXED);

            if (g_fps_last_frame_ns != 0 && g_fps_prev_fc >= 0 && fc > g_fps_prev_fc) {
                uint64_t fdt = now_ns - g_fps_last_frame_ns;
                int32_t df = fc - g_fps_prev_fc;
                if (fdt < 2000000000ULL && df < 120) {
                    uint64_t per_frame_dt = (df == 1) ? fdt : (fdt / (uint64_t)df);
                    if (per_frame_dt > g_fps_win_max_dt_ns) g_fps_win_max_dt_ns = per_frame_dt;
                    g_fps_win_frames += df;
                } else {
                    g_fps_win_start_ns = now_ns;
                    g_fps_win_frames = 0;
                    g_fps_win_max_dt_ns = 0;
                }
            } else {
                g_fps_win_start_ns = now_ns;
                g_fps_win_frames = 0;
                g_fps_win_max_dt_ns = 0;
            }
            g_fps_last_frame_ns = now_ns;
            g_fps_prev_fc = fc;

            uint64_t win_ns = now_ns - g_fps_win_start_ns;
            if (win_ns >= 500000000ULL && g_fps_win_frames > 0) {
                uint64_t fps_x10 = ((uint64_t)g_fps_win_frames * 10000000000ULL + win_ns / 2ULL) / win_ns;
                uint64_t max_ms_x10 = (g_fps_win_max_dt_ns + 50000ULL) / 100000ULL;
                if (fps_x10 > 9999ULL) fps_x10 = 9999ULL;
                if (max_ms_x10 > 99999ULL) max_ms_x10 = 99999ULL;
                uint64_t packed = (1ULL << 62) | ((max_ms_x10 & 0xFFFFFFULL) << 24) | (fps_x10 & 0xFFFFFFULL);
                __atomic_store_n(&g_unity_fps_packed, packed, __ATOMIC_RELEASE);
                g_fps_win_start_ns = now_ns;
                g_fps_win_frames = 0;
                g_fps_win_max_dt_ns = 0;
            }
        }
    }
    kill_builtin_v110_touch_on_main_thread();
    vbtn_tick_on_main_thread();
    int st = compute_ui_state_on_main_thread();
    __atomic_store_n(&g_ui_state, st, __ATOMIC_RELEASE);
    if (!g_classes_ok || !g_mod_syms_resolved || !s_field_get || !s_field_set || !s_field_static_get) return;

    float fov;
    int inf_boost;
    float speed_mult;
    float jump_mult;
    int no_police;
    pthread_mutex_lock(&g_mod_lock);
    fov = g_mod_fov;
    inf_boost = g_mod_inf_boost;
    speed_mult = g_mod_speed_mult;
    jump_mult = g_mod_jump_mult;
    no_police = g_mod_no_police;
    pthread_mutex_unlock(&g_mod_lock);

    /* Custom FOV (with clean restore on reset) */
    if ((fov >= 45.0f || g_fov_was_overridden) && g_m_cam_get_main && g_m_cam_set_fov) {
        void* exc = NULL;
        void* cam = s_runtime_invoke(g_m_cam_get_main, NULL, NULL, &exc);
        if (!exc && is_unity_obj_alive(cam)) {
            if (fov >= 45.0f) {
                if (!g_fov_was_overridden || cam != g_orig_fov_cam) {
                    float cur_fov = 60.0f;
                    if (g_m_cam_get_fov) {
                        void* exc_g = NULL;
                        void* box = s_runtime_invoke(g_m_cam_get_fov, cam, NULL, &exc_g);
                        if (!exc_g && box) {
                            float val = *(const float*)((const uint8_t*)box + 0x10);
                            if (val >= 30.0f && val <= 130.0f) cur_fov = val;
                        }
                    }
                    g_orig_fov = cur_fov;
                    g_orig_fov_cam = cam;
                    g_fov_was_overridden = 1;
                }
                float f = fov;
                void* args[1] = { &f };
                void* exc2 = NULL;
                s_runtime_invoke(g_m_cam_set_fov, cam, args, &exc2);
            } else if (g_fov_was_overridden) {
                float restore_f = (g_orig_fov >= 30.0f && g_orig_fov <= 130.0f) ? g_orig_fov : 60.0f;
                void* args[1] = { &restore_f };
                void* exc2 = NULL;
                s_runtime_invoke(g_m_cam_set_fov, cam, args, &exc2);
                g_fov_was_overridden = 0;
                g_orig_fov_cam = NULL;
            }
        }
    }

    /* Player mods */
    if ((inf_boost || speed_mult != 1.0f || jump_mult != 1.0f || g_orig_player_ptr || g_stats_orig_count > 0)
            && g_f_wh_instance && g_f_wh_cur_player) {
        void* wh = NULL;
        s_field_static_get(g_f_wh_instance, &wh);
        if (is_unity_obj_alive(wh)) {
            void* pl = NULL;
            s_field_get(wh, g_f_wh_cur_player, &pl);
            if (is_unity_obj_alive(pl)) {
                if (inf_boost && g_f_pl_boost_charge && g_f_pl_max_boost) {
                    float max_b = 0.0f;
                    s_field_get(pl, g_f_pl_max_boost, &max_b);
                    if (max_b > 0.0f) {
                        s_field_set(pl, g_f_pl_boost_charge, &max_b);
                    }
                }
                if (g_f_pl_jump_spd && g_f_pl_normal_boost_spd) {
                    if (pl != g_orig_player_ptr) {
                        g_orig_player_ptr = pl;
                        s_field_get(pl, g_f_pl_jump_spd, &g_orig_jump_speed);
                        s_field_get(pl, g_f_pl_normal_boost_spd, &g_orig_boost_speed);
                    }
                    if (g_orig_jump_speed > 0.1f) {
                        float jv = g_orig_jump_speed * jump_mult;
                        s_field_set(pl, g_f_pl_jump_spd, &jv);
                    }
                    if (g_orig_boost_speed > 0.1f) {
                        float bv = g_orig_boost_speed * speed_mult;
                        s_field_set(pl, g_f_pl_normal_boost_spd, &bv);
                    }
                }
                if (g_f_pl_stats && g_f_stats_run_spd && g_f_stats_grind_spd) {
                    void* st = NULL;
                    s_field_get(pl, g_f_pl_stats, &st);
                    if (st) {
                        int si = -1;
                        for (int k = 0; k < g_stats_orig_count; k++) {
                            if (g_stats_orig[k].ptr == st) { si = k; break; }
                        }
                        if (si < 0 && g_stats_orig_count < MAX_STATS_ORIG) {
                            si = g_stats_orig_count++;
                            g_stats_orig[si].ptr = st;
                            s_field_get(st, g_f_stats_run_spd, &g_stats_orig[si].run_spd);
                            s_field_get(st, g_f_stats_grind_spd, &g_stats_orig[si].grind_spd);
                        }
                        if (si >= 0) {
                            if (g_stats_orig[si].run_spd > 0.1f) {
                                float rv = g_stats_orig[si].run_spd * speed_mult;
                                s_field_set(st, g_f_stats_run_spd, &rv);
                            }
                            if (g_stats_orig[si].grind_spd > 0.1f) {
                                float gv = g_stats_orig[si].grind_spd * speed_mult;
                                s_field_set(st, g_f_stats_grind_spd, &gv);
                            }
                        }
                    }
                    if (speed_mult == 1.0f && jump_mult == 1.0f) {
                        for (int k = 0; k < g_stats_orig_count; k++) {
                            if (g_stats_orig[k].ptr) {
                                if (g_stats_orig[k].run_spd > 0.1f) s_field_set(g_stats_orig[k].ptr, g_f_stats_run_spd, &g_stats_orig[k].run_spd);
                                if (g_stats_orig[k].grind_spd > 0.1f) s_field_set(g_stats_orig[k].ptr, g_f_stats_grind_spd, &g_stats_orig[k].grind_spd);
                            }
                        }
                        g_stats_orig_count = 0;
                        g_orig_player_ptr = NULL;
                    }
                }
            }
        }
    }

    /* No Police */
    if ((no_police || g_prev_no_police) && g_f_wm_instance && g_f_wm_blocked) {
        void* wm = NULL;
        s_field_static_get(g_f_wm_instance, &wm);
        if (is_unity_obj_alive(wm)) {
            uint8_t b = no_police ? 1 : 0;
            s_field_set(wm, g_f_wm_blocked, &b);
            if (no_police && g_f_wm_wanted && g_m_wm_stop) {
                uint8_t wanted = 0;
                s_field_get(wm, g_f_wm_wanted, &wanted);
                if (wanted) {
                    void* exc = NULL;
                    s_runtime_invoke(g_m_wm_stop, wm, NULL, &exc);
                }
            }
        }
        g_prev_no_police = (uint8_t)(no_police ? 1 : 0);
    }

    /* Character / Skin live swap */
    tick_character_and_skin_on_main_thread();

    /* Graphics & optimization overrides */
    tick_gfx_on_main_thread();

    /* Custom music async loader */
    tick_custom_music_on_main_thread();

    /* Native .so mod plugins */
    for (int i = 0; i < g_plugin_count; i++) {
        if (g_plugin_updates[i]) g_plugin_updates[i]();
    }
}

static float hook_get_axis_raw(void* str_obj) {
    __atomic_fetch_or(&g_diag_flags, 1 << 8, __ATOMIC_RELAXED);

    if (str_eq_ascii(str_obj, "MouseAxis1", 10)) {
        mod_tick_on_main_thread();
        if (__atomic_load_n(&g_mouse_hook_active, __ATOMIC_ACQUIRE)) {
            __atomic_fetch_or(&g_diag_flags, 1 << 6, __ATOMIC_RELAXED);
            pthread_mutex_lock(&g_cam_lock);
            float d = g_cam_dx_rw;
            g_cam_dx_rw = 0.0f;
            pthread_mutex_unlock(&g_cam_lock);
            if (d != 0.0f) return d;
        }
    } else if (__atomic_load_n(&g_mouse_hook_active, __ATOMIC_ACQUIRE)) {
        if (str_eq_ascii(str_obj, "MouseAxis2", 10)) {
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

static int32_t hook_get_touch_count(void) {
    mod_tick_on_main_thread();
    fn_get_touch_count orig = __atomic_load_n(&g_orig_get_touch_count, __ATOMIC_ACQUIRE);
    return orig ? orig() : 0;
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

static void* hook_late_update_invoker(void* mp, const void* mi, void* obj, void** args, void* ret) {
    fn_il2cpp_invoker orig = __atomic_load_n(&g_orig_late_invoker, __ATOMIC_ACQUIRE);
    void* res = orig ? orig(mp, mi, obj, args, ret) : NULL;
    if (g_in_late_hook) return res;
    if (!g_late_hook_is_global) {
        void* want = g_late_hook_is_cv ? g_applied_cv : g_applied_pl;
        if (!obj || obj != want) return res;
    }
    if (!is_unity_obj_alive(g_custom_prefab_go)) return res;

    g_in_late_hook = 1;
    if (g_cb_swapped_active) {
        set_crash_step("late_hook_cb_swap");
        apply_cb_jetpack_back_offset();
        apply_cb_inline_skate_offsets();
        apply_cb_special_skateboard_fallback();
        apply_cb_bmx_vanilla_scale();
        apply_cb_bmx_elbow_tuck();
        log_cb_bmx_rig_once();
        set_crash_step("late_hook_done");
        g_in_late_hook = 0;
        return res;
    }
    uint32_t hits = __atomic_add_fetch(&g_late_hook_hits, 1u, __ATOMIC_RELAXED);

    /* Sample pre-sync Animator output for diagnostics */
    Vec3 jp_before = {0.0f, 0.0f, 0.0f}, jp_cust = {0.0f, 0.0f, 0.0f};
    int have_pre = 0;
    if (!g_late_sync_logged && is_unity_obj_alive(g_orig_jetpack_tf) && is_unity_obj_alive(g_custom_jetpack_tf)) {
        have_pre = tf_get_vec3(g_m_tf_get_pos, g_orig_jetpack_tf, &jp_before) &&
                   tf_get_vec3(g_m_tf_get_pos, g_custom_jetpack_tf, &jp_cust);
    }

    set_crash_step("late_hook_sync");
    sync_native_props_to_custom_rig();

    if (!g_late_sync_logged && have_pre) {
        Vec3 jp_after = {0.0f, 0.0f, 0.0f};
        tf_get_vec3(g_m_tf_get_pos, g_orig_jetpack_tf, &jp_after);
        float ref_x = g_has_last_jp_target ? g_last_jp_target[0] : jp_cust.x;
        float ref_y = g_has_last_jp_target ? g_last_jp_target[1] : jp_cust.y;
        float ref_z = g_has_last_jp_target ? g_last_jp_target[2] : jp_cust.z;
        float dx = jp_before.x - ref_x, dy = jp_before.y - ref_y, dz = jp_before.z - ref_z;
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        g_late_sync_logged = 1;
        diag_log("LATE_SYNC", "hits=%u jp_anim=(%.3f,%.3f,%.3f) jp_cust=(%.3f,%.3f,%.3f) jp_tgt=(%.3f,%.3f,%.3f) drift=%.3f jp_after=(%.3f,%.3f,%.3f)",
                 hits, jp_before.x, jp_before.y, jp_before.z,
                 jp_cust.x, jp_cust.y, jp_cust.z,
                 ref_x, ref_y, ref_z, dist,
                 jp_after.x, jp_after.y, jp_after.z);
    }

    if (!g_board_late_logged && is_unity_obj_alive(g_orig_skateboard_tf) && get_tf_child_count_safe(g_orig_skateboard_tf) > 0) {
        Vec3 ob = {0.0f, 0.0f, 0.0f}, cb = {0.0f, 0.0f, 0.0f}, fl = {0.0f, 0.0f, 0.0f}, fr = {0.0f, 0.0f, 0.0f};
        int ho = tf_get_vec3(g_m_tf_get_pos, g_orig_skateboard_tf, &ob);
        int hc = is_unity_obj_alive(g_custom_skateboard_tf) && tf_get_vec3(g_m_tf_get_pos, g_custom_skateboard_tf, &cb);
        int hf = is_unity_obj_alive(g_custom_foot_l_tf) && is_unity_obj_alive(g_custom_foot_r_tf) &&
                 tf_get_vec3(g_m_tf_get_pos, g_custom_foot_l_tf, &fl) &&
                 tf_get_vec3(g_m_tf_get_pos, g_custom_foot_r_tf, &fr);
        if (ho && hf) {
            Vec3 mid = { 0.5f * (fl.x + fr.x), 0.5f * (fl.y + fr.y), 0.5f * (fl.z + fr.z) };
            float dmx = ob.x - mid.x, dmy = ob.y - mid.y, dmz = ob.z - mid.z;
            float dmid = sqrtf(dmx * dmx + dmy * dmy + dmz * dmz);
            g_board_late_logged = 1;
            diag_log("BOARD_LATE", "orig=(%.3f,%.3f,%.3f) foot_mid=(%.3f,%.3f,%.3f) d_mid=%.3f has_cust_b=%d cust_b=(%.3f,%.3f,%.3f)",
                     ob.x, ob.y, ob.z, mid.x, mid.y, mid.z, dmid, hc, cb.x, cb.y, cb.z);
        }
    }

    set_crash_step("late_hook_done");
    g_in_late_hook = 0;
    return res;
}

static void log_update_methods_once(void* kl, const char* ns, const char* cls) {
    if (!kl || !s_class_get_methods || !s_method_get_name) return;
    char buf[320];
    size_t pos = 0;
    buf[0] = '\0';
    int n = 0;
    void* iter = NULL;
    void* m = NULL;
    while ((m = s_class_get_methods(kl, &iter)) != NULL && n < 20) {
        const char* mn = s_method_get_name(m);
        if (!mn) continue;
        if (!str_contains_ci(mn, "update") && !str_contains_ci(mn, "anim")) continue;
        int pc = s_method_get_param_count ? (int)s_method_get_param_count(m) : -1;
        int w = snprintf(buf + pos, sizeof(buf) - pos, "%s%s(%d)", n ? "," : "", mn, pc);
        if (w <= 0 || pos + (size_t)w >= sizeof(buf)) break;
        pos += (size_t)w;
        n++;
    }
    if (n > 0) diag_log("LATE_METHODS", "%s.%s: %s", ns, cls, buf);
}

static void install_late_update_hook(const void** asms, size_t count) {
    if (g_late_hook_installed || g_late_hook_attempted || !s_class_get_method || !s_method_get_name) return;
    void* pl_kl = g_asm_csharp_img ? s_class_from_name(g_asm_csharp_img, "Reptile", "Player") : NULL;
    if (!pl_kl) pl_kl = find_class_any(asms, count, "Reptile", "Player");
    if (!pl_kl) return; /* wait until Assembly-CSharp is loaded */

    g_late_hook_attempted = 1;
    static const struct { const char* ns; const char* cls; int is_cv; int is_global; } cands[] = {
        { "Reptile", "Player", 0, 0 },
        { "Reptile", "CharacterVisual", 1, 0 },
        { "Reptile", "GameplayCamera", 0, 1 },
        { "Reptile", "WorldHandler", 0, 1 },
        { "Reptile", "StageManager", 0, 1 },
        { "Reptile", "Core", 0, 1 },
    };
    int probed_any = 0;
    for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
        void* kl = g_asm_csharp_img ? s_class_from_name(g_asm_csharp_img, cands[i].ns, cands[i].cls) : NULL;
        if (!kl) kl = find_class_any(asms, count, cands[i].ns, cands[i].cls);
        if (!kl) continue;
        void* mi = s_class_get_method(kl, "LateUpdate", 0);
        if (!mi || (uintptr_t)mi < 0x10000u) continue;
        const char* api_name = s_method_get_name(mi);
        if (!api_name || strcmp(api_name, "LateUpdate") != 0) continue;

        void* mp = *(void* const*)((const uint8_t*)mi + 0x00);
        if (!mp || (uintptr_t)mp < 0x10000u) continue;
        Dl_info di_mp;
        void* il2cpp_base = (dladdr(mp, &di_mp) && di_mp.dli_fbase) ? di_mp.dli_fbase : NULL;

        size_t name_off = 0;
        for (size_t off = 0x08; off <= 0x40; off += sizeof(void*)) {
            const char* p = *(const char* const*)((const uint8_t*)mi + off);
            if (p == api_name) {
                name_off = off;
                break;
            }
        }
        void* w08 = *(void* const*)((const uint8_t*)mi + 0x08);
        void* w10 = *(void* const*)((const uint8_t*)mi + 0x10);
        void* w18 = *(void* const*)((const uint8_t*)mi + 0x18);
        void* w20 = *(void* const*)((const uint8_t*)mi + 0x20);
        if (!probed_any) {
            probed_any = 1;
            diag_log("LATE_PROBE", "%s.%s::LateUpdate mi=%p mp=%p base=%p name_off=0x%zx w08=%p w10=%p w18=%p w20=%p",
                     cands[i].ns, cands[i].cls, mi, mp, il2cpp_base, name_off, w08, w10, w18, w20);
        }
        if (name_off < 0x10) continue;

        /* IL2CPP v29.0: [0x00]=mp [0x08]=invoker [0x10]=name
           IL2CPP v29.1 (Unity 2021.3+): [0x00]=mp [0x08]=virtual_mp [0x10]=invoker [0x18]=name */
        size_t inv_off = name_off - sizeof(void*);
        void* inv = *(void* const*)((const uint8_t*)mi + inv_off);
        if (!inv || (uintptr_t)inv < 0x10000u || inv == mp) continue;
        if (inv_off == 0x10 && inv == w08) continue;
        if (inv == (void*)hook_late_update_invoker) { g_late_hook_installed = 1; return; }
        if (il2cpp_base) {
            Dl_info di_inv;
            if (!dladdr(inv, &di_inv) || di_inv.dli_fbase != il2cpp_base) continue;
        }

        __atomic_store_n(&g_orig_late_invoker, (fn_il2cpp_invoker)inv, __ATOMIC_RELEASE);
        __atomic_store_n((void**)((uint8_t*)mi + inv_off), (void*)hook_late_update_invoker, __ATOMIC_RELEASE);
        g_late_hook_mi = mi;
        g_late_hook_is_cv = cands[i].is_cv;
        g_late_hook_is_global = cands[i].is_global;
        g_late_hook_desc = cands[i].cls;
        g_late_hook_installed = 1;
        diag_log("LATE_HOOK", "installed %s.%s::LateUpdate mi=%p mp=%p inv_off=0x%zx orig_inv=%p",
                 cands[i].ns, cands[i].cls, mi, mp, inv_off, inv);
        return;
    }

    diag_log("LATE_HOOK", "not installed (probed=%d) - dumping candidate Update/Anim methods once", probed_any);
    void* cv_kl = g_asm_csharp_img ? s_class_from_name(g_asm_csharp_img, "Reptile", "CharacterVisual") : NULL;
    if (!cv_kl) cv_kl = find_class_any(asms, count, "Reptile", "CharacterVisual");
    log_update_methods_once(pl_kl, "Reptile", "Player");
    if (cv_kl) log_update_methods_once(cv_kl, "Reptile", "CharacterVisual");
}

static void install_mouse_hooks(const void** asms, size_t count) {
    if (g_mouse_hooks_installed) return;
    void* input_klass = find_class_any(asms, count, "UnityEngine", "Input");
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

    void* m_tc = s_class_get_method(input_klass, "get_touchCount", 0);
    void** slot_tc = find_icall_slot(m_tc);
    if (slot_tc && (uintptr_t)slot_tc > 0x10000u) {
        void* cur = __atomic_load_n(slot_tc, __ATOMIC_ACQUIRE);
        if (!cur && s_resolve_icall) {
            cur = s_resolve_icall("UnityEngine.Input::get_touchCount()");
        }
        if (cur && cur != (void*)hook_get_touch_count) {
            __atomic_store_n(&g_orig_get_touch_count, (fn_get_touch_count)cur, __ATOMIC_RELEASE);
            __atomic_store_n(slot_tc, (void*)hook_get_touch_count, __ATOMIC_RELEASE);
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
    s_class_get_prop = (fn_class_get_property)dlsym(lib, "il2cpp_class_get_property_from_name");
    s_prop_get_getter = (fn_property_get_get_method)dlsym(lib, "il2cpp_property_get_get_method");
    s_field_get = (fn_field_get_value)dlsym(lib, "il2cpp_field_get_value");
    s_field_set = (fn_field_set_value)dlsym(lib, "il2cpp_field_set_value");
    s_field_static_get = (fn_field_static_get_value)dlsym(lib, "il2cpp_field_static_get_value");
    s_runtime_invoke = (fn_runtime_invoke)dlsym(lib, "il2cpp_runtime_invoke");
    s_resolve_icall = (fn_resolve_icall)dlsym(lib, "il2cpp_resolve_icall");
    s_object_new = (fn_object_new)dlsym(lib, "il2cpp_object_new");
    s_string_new = (fn_string_new)dlsym(lib, "il2cpp_string_new");
    s_gchandle_new = (fn_gchandle_new)dlsym(lib, "il2cpp_gchandle_new");
    s_gchandle_free = (fn_gchandle_free)dlsym(lib, "il2cpp_gchandle_free");
    s_array_new = (fn_array_new)dlsym(lib, "il2cpp_array_new");
    s_class_get_type = (fn_class_get_type)dlsym(lib, "il2cpp_class_get_type");
    s_type_get_object = (fn_type_get_object)dlsym(lib, "il2cpp_type_get_object");
    s_class_get_methods = (fn_class_get_methods)dlsym(lib, "il2cpp_class_get_methods");
    s_method_get_name = (fn_method_get_name)dlsym(lib, "il2cpp_method_get_name");
    s_method_get_flags = (fn_method_get_flags)dlsym(lib, "il2cpp_method_get_flags");
    s_method_get_param_count = (fn_method_get_param_count)dlsym(lib, "il2cpp_method_get_param_count");
    s_method_get_param = (fn_method_get_param)dlsym(lib, "il2cpp_method_get_param");
    s_type_get_name = (fn_type_get_name)dlsym(lib, "il2cpp_type_get_name");
    s_il2cpp_free = (fn_free)dlsym(lib, "il2cpp_free");
    s_object_get_class = (fn_object_get_class)dlsym(lib, "il2cpp_object_get_class");
    s_class_is_subclass_of = (fn_class_is_subclass_of)dlsym(lib, "il2cpp_class_is_subclass_of");
    s_object_unbox = (fn_object_unbox)dlsym(lib, "il2cpp_object_unbox");
    s_field_get_type = (fn_field_get_type)dlsym(lib, "il2cpp_field_get_type");
    s_class_from_type = (fn_class_from_type)dlsym(lib, "il2cpp_class_from_type");
    s_class_is_valuetype = (fn_class_is_valuetype)dlsym(lib, "il2cpp_class_is_valuetype");
    s_class_get_fields = (fn_class_get_fields)dlsym(lib, "il2cpp_class_get_fields");
    s_field_get_name = (fn_field_get_name)dlsym(lib, "il2cpp_field_get_name");
    s_field_get_offset = (fn_field_get_offset)dlsym(lib, "il2cpp_field_get_offset");
    s_class_instance_size = (fn_class_instance_size)dlsym(lib, "il2cpp_class_instance_size");

    g_syms_ok = (s_domain_get && s_thread_current && s_thread_attach && s_get_assemblies &&
                 s_asm_get_image && s_class_from_name && s_class_get_method &&
                 s_class_get_field && s_field_static_get && s_field_set && s_runtime_invoke);
    if (g_syms_ok) {
        __atomic_fetch_or(&g_diag_flags, 1 << 0, __ATOMIC_RELAXED);
        if (s_resolve_icall) __atomic_fetch_or(&g_diag_flags, 1 << 1, __ATOMIC_RELAXED);
    }
    brc_cbb_set_diag_logger(diag_log_cb);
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
            void* c = s_class_from_name(img, "Reptile.AndroidPort", "VirtualAndroidInput");
            if (c) {
                vclass = c;
                g_asm_csharp_img = img;
                break;
            }
        }
        if (!vclass) return 0;

        g_shared_field = s_class_get_field(vclass, "Shared");
        g_enabled_field = s_class_get_field(vclass, "Enabled");
        g_set_axis_method = s_class_get_method(vclass, "SetAxis", 2);
        g_set_btn_method = s_class_get_method(vclass, "SetButton", 2);
        g_press_btn_method = s_class_get_method(vclass, "PressButton", 1);
        g_release_btn_method = s_class_get_method(vclass, "ReleaseButton", 1);
        g_clear_held_method = s_class_get_method(vclass, "ClearHeld", 0);
        g_late_frame_method = s_class_get_method(vclass, "LateFrame", 0);
        g_k_al = s_class_from_name(g_asm_csharp_img, "Reptile.AndroidPort", "AndroidLifecycle");
        if (g_k_al) g_m_al_set_virtual_active = s_class_get_method(g_k_al, "SetVirtualInputActive", 1);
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

        if (g_set_btn_method) {
            const int32_t seed_btns[25] = {
                2, 3, 4, 7, 8, 10, 11, 12, 15, 16, 17, 18,
                19, 20, 21, 29, 45, 47, 48, 54, 56, 57, 59, 64, 65
            };
            for (int i = 0; i < 25; i++) {
                int32_t btn = seed_btns[i];
                uint8_t off = 0;
                void* args[2] = { &btn, &off };
                void* exc = NULL;
                s_runtime_invoke(g_set_btn_method, g_shared_obj, args, &exc);
            }
        }
    }

    install_mouse_hooks(asms, count);
    resolve_mod_syms(asms, count);
    install_late_update_hook(asms, count);
    resolve_music_syms(asms, count);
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
    (void)ensure_ready();
    pthread_mutex_lock(&g_vbtn_lock);
    g_virtual_enabled_req = 1;
    g_virtual_enabled_val = enabled ? 1 : 0;
    pthread_mutex_unlock(&g_vbtn_lock);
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
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetVirtualButton(JNIEnv* env, jclass cls, jint actionId, jboolean down) {
    (void)env; (void)cls;
    if (!ensure_ready()) return;
    int32_t act = (int32_t)actionId;
    pthread_mutex_lock(&g_vbtn_lock);
    int idx = -1;
    for (int i = 0; i < MAX_VBTNS; i++) {
        if (g_vbtns[i].used && g_vbtns[i].action_id == act) { idx = i; break; }
        if (!g_vbtns[i].used && idx < 0) idx = i;
    }
    if (idx >= 0) {
        if (!g_vbtns[idx].used) {
            memset(&g_vbtns[idx], 0, sizeof(VBtnSlot));
            g_vbtns[idx].used = 1;
            g_vbtns[idx].action_id = act;
        }
        if (down) {
            g_vbtns[idx].desired_held = 1;
            g_vbtns[idx].pending_press = 1;
        } else {
            g_vbtns[idx].desired_held = 0;
            g_vbtns[idx].pending_release = 1;
        }
    }
    pthread_mutex_unlock(&g_vbtn_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeClearVirtualButtons(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    if (!ensure_ready()) return;
    pthread_mutex_lock(&g_vbtn_lock);
    g_vbtn_clear_req = 1;
    for (int i = 0; i < MAX_VBTNS; i++) {
        g_vbtns[i].desired_held = 0;
        g_vbtns[i].pending_press = 0;
        g_vbtns[i].pending_release = 0;
    }
    pthread_mutex_unlock(&g_vbtn_lock);
}

JNIEXPORT jint JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetUiState(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    return (jint)__atomic_load_n(&g_ui_state, __ATOMIC_ACQUIRE);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetPlayerLook(
        JNIEnv* env, jclass cls, jint characterId, jint outfitId, jint moveStyleId) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_skin_lock);
    g_look_char_id = (int)characterId;
    g_look_outfit_id = (int)outfitId;
    g_look_style_id = (int)moveStyleId;
    if (outfitId >= 0 && outfitId < 4) g_desired_outfit_id = (int)outfitId;
    if (characterId >= 0) {
        g_manual_skin_active = 0;
        g_skin_gen++;
    }
    g_look_req_pending = 1;
    pthread_mutex_unlock(&g_skin_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeApplySkinFileEx(
        JNIEnv* env, jclass cls, jstring path, jstring prefabName, jstring meshName, jstring texName, jstring activeRends, jint outfitId) {
    (void)cls;
    if (!path) return;
    const char* cp = (*env)->GetStringUTFChars(env, path, NULL);
    const char* cpr = prefabName ? (*env)->GetStringUTFChars(env, prefabName, NULL) : NULL;
    const char* cm = meshName ? (*env)->GetStringUTFChars(env, meshName, NULL) : NULL;
    const char* ct = texName ? (*env)->GetStringUTFChars(env, texName, NULL) : NULL;
    const char* cr = activeRends ? (*env)->GetStringUTFChars(env, activeRends, NULL) : NULL;
    int oi = (outfitId >= 0 && outfitId < 4) ? (int)outfitId : 0;
    if (cp) {
        pthread_mutex_lock(&g_skin_lock);
        if (g_skin_req_path) free(g_skin_req_path);
        if (g_skin_req_prefab) free(g_skin_req_prefab);
        if (g_skin_req_mesh) free(g_skin_req_mesh);
        if (g_skin_req_tex) free(g_skin_req_tex);
        if (g_skin_req_rends) free(g_skin_req_rends);
        g_skin_req_path = strdup(cp);
        g_skin_req_prefab = (cpr && cpr[0]) ? strdup(cpr) : NULL;
        g_skin_req_mesh = (cm && cm[0]) ? strdup(cm) : NULL;
        g_skin_req_tex = (ct && ct[0]) ? strdup(ct) : NULL;
        g_skin_req_rends = (cr && cr[0]) ? strdup(cr) : NULL;
        g_skin_req_outfit = oi;
        g_desired_outfit_id = oi;
        g_skin_req_pending = 1;
        g_skin_gen++;
        pthread_mutex_unlock(&g_skin_lock);
    }
    if (cp) (*env)->ReleaseStringUTFChars(env, path, cp);
    if (cpr) (*env)->ReleaseStringUTFChars(env, prefabName, cpr);
    if (cm) (*env)->ReleaseStringUTFChars(env, meshName, cm);
    if (ct) (*env)->ReleaseStringUTFChars(env, texName, ct);
    if (cr) (*env)->ReleaseStringUTFChars(env, activeRends, cr);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeApplySkinFile(
        JNIEnv* env, jclass cls, jstring path, jstring prefabName, jstring meshName, jstring texName, jstring activeRends) {
    Java_red_cyberhead_brc_BrcTouchActivity_nativeApplySkinFileEx(env, cls, path, prefabName, meshName, texName, activeRends, 0);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetBoundSkinEx(
        JNIEnv* env, jclass cls, jint charId, jstring path, jstring prefabName, jstring meshName, jstring texName, jstring activeRends, jint outfitId) {
    (void)cls;
    if (charId < 0 || charId >= MAX_BOUND_CHARS) return;
    const char* cp = path ? (*env)->GetStringUTFChars(env, path, NULL) : NULL;
    const char* cpr = prefabName ? (*env)->GetStringUTFChars(env, prefabName, NULL) : NULL;
    const char* cm = meshName ? (*env)->GetStringUTFChars(env, meshName, NULL) : NULL;
    const char* ct = texName ? (*env)->GetStringUTFChars(env, texName, NULL) : NULL;
    const char* cr = activeRends ? (*env)->GetStringUTFChars(env, activeRends, NULL) : NULL;
    int oi = (outfitId >= 0 && outfitId < 4) ? (int)outfitId : 0;
    pthread_mutex_lock(&g_skin_lock);
    BoundSkinSlot* s = &g_bound_skins[charId];
    if (s->path) { free(s->path); s->path = NULL; }
    if (s->prefab) { free(s->prefab); s->prefab = NULL; }
    if (s->mesh) { free(s->mesh); s->mesh = NULL; }
    if (s->tex) { free(s->tex); s->tex = NULL; }
    if (s->rends) { free(s->rends); s->rends = NULL; }
    if (cp && cp[0]) {
        s->enabled = 1;
        s->outfit = oi;
        s->path = strdup(cp);
        s->prefab = (cpr && cpr[0]) ? strdup(cpr) : NULL;
        s->mesh = (cm && cm[0]) ? strdup(cm) : NULL;
        s->tex = (ct && ct[0]) ? strdup(ct) : NULL;
        s->rends = (cr && cr[0]) ? strdup(cr) : NULL;
    } else {
        s->enabled = 0;
        s->outfit = 0;
    }
    g_skin_gen++;
    pthread_mutex_unlock(&g_skin_lock);
    if (cp) (*env)->ReleaseStringUTFChars(env, path, cp);
    if (cpr) (*env)->ReleaseStringUTFChars(env, prefabName, cpr);
    if (cm) (*env)->ReleaseStringUTFChars(env, meshName, cm);
    if (ct) (*env)->ReleaseStringUTFChars(env, texName, ct);
    if (cr) (*env)->ReleaseStringUTFChars(env, activeRends, cr);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetBoundSkin(
        JNIEnv* env, jclass cls, jint charId, jstring path, jstring prefabName, jstring meshName, jstring texName, jstring activeRends) {
    Java_red_cyberhead_brc_BrcTouchActivity_nativeSetBoundSkinEx(env, cls, charId, path, prefabName, meshName, texName, activeRends, 0);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetSkinOutfit(JNIEnv* env, jclass cls, jint outfitId) {
    (void)env; (void)cls;
    int oi = (outfitId >= 0 && outfitId < 4) ? (int)outfitId : 0;
    pthread_mutex_lock(&g_skin_lock);
    g_desired_outfit_id = oi;
    if (g_manual_skin_active) g_manual_skin_outfit = oi;
    if (g_applied_cc >= 0 && g_applied_cc < MAX_BOUND_CHARS && g_bound_skins[g_applied_cc].enabled) {
        g_bound_skins[g_applied_cc].outfit = oi;
    }
    g_skin_gen++;
    pthread_mutex_unlock(&g_skin_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeClearBoundSkins(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_skin_lock);
    for (int i = 0; i < MAX_BOUND_CHARS; i++) {
        if (g_bound_skins[i].path) { free(g_bound_skins[i].path); g_bound_skins[i].path = NULL; }
        if (g_bound_skins[i].prefab) { free(g_bound_skins[i].prefab); g_bound_skins[i].prefab = NULL; }
        if (g_bound_skins[i].mesh) { free(g_bound_skins[i].mesh); g_bound_skins[i].mesh = NULL; }
        if (g_bound_skins[i].tex) { free(g_bound_skins[i].tex); g_bound_skins[i].tex = NULL; }
        if (g_bound_skins[i].rends) { free(g_bound_skins[i].rends); g_bound_skins[i].rends = NULL; }
        g_bound_skins[i].enabled = 0;
        g_bound_skins[i].outfit = 0;
    }
    g_skin_gen++;
    pthread_mutex_unlock(&g_skin_lock);
}

JNIEXPORT jint JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetSkinDiag(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    return (jint)__atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED);
}

JNIEXPORT jstring JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetSkinError(JNIEnv* env, jclass cls) {
    (void)cls;
    char buf[256];
    pthread_mutex_lock(&g_skin_err_lock);
    snprintf(buf, sizeof(buf), "%s", g_skin_err_detail);
    pthread_mutex_unlock(&g_skin_err_lock);
    return (*env)->NewStringUTF(env, buf);
}

JNIEXPORT jstring JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeConvertCbb(
        JNIEnv* env, jclass cls, jstring inPath, jstring outDir) {
    (void)cls;
    if (!inPath || !outDir) return (*env)->NewStringUTF(env, "null args");
    const char* cin = (*env)->GetStringUTFChars(env, inPath, NULL);
    const char* cout = (*env)->GetStringUTFChars(env, outDir, NULL);
    char err[256];
    err[0] = '\0';
    int rc = -1;
    brc_cbb_set_diag_logger(diag_log_cb);
    if (cin && cout) rc = brc_convert_cbb_file(cin, cout, err, (int)sizeof(err));
    diag_log("CONVERT", "rc=%d in=%s out=%s err=%s", rc, cin ? cin : "", cout ? cout : "", err);
    if (cin) (*env)->ReleaseStringUTFChars(env, inPath, cin);
    if (cout) (*env)->ReleaseStringUTFChars(env, outDir, cout);
    if (rc == 0) return NULL;
    return (*env)->NewStringUTF(env, err[0] ? err : "cbb convert failed");
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetBoostVfxConfig(
        JNIEnv* env, jclass cls, jint hideVfx, jfloat offY, jfloat offZ) {
    (void)env; (void)cls;
    float cy = (float)offY;
    float cz = (float)offZ;
    if (!isfinite(cy)) cy = 0.0f;
    if (!isfinite(cz)) cz = 0.0f;
    if (cy < -1.0f) cy = -1.0f;
    if (cy > 1.0f) cy = 1.0f;
    if (cz < -1.0f) cz = -1.0f;
    if (cz > 1.0f) cz = 1.0f;
    int hide_all = (hideVfx & 1) ? 1 : 0;
    int hide_burst = (hideVfx & 2) ? 1 : 0;
    __atomic_store_n(&g_hide_boost_vfx, hide_all, __ATOMIC_RELAXED);
    __atomic_store_n(&g_hide_boost_burst, hide_burst, __ATOMIC_RELAXED);
    pthread_mutex_lock(&g_skin_lock);
    g_boost_off_y = cy;
    g_boost_off_z = cz;
    pthread_mutex_unlock(&g_skin_lock);
    diag_log("BOOST_VFX", "cfg hide_all=%d hide_burst=%d offY=%.2f offZ=%.2f", hide_all, hide_burst, cy, cz);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeClearSkin(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_skin_lock);
    g_skin_clear_req = 1;
    g_skin_req_pending = 0;
    g_skin_gen++;
    pthread_mutex_unlock(&g_skin_lock);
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

JNIEXPORT jlong JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetUnityFpsPacked(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    uint64_t packed = __atomic_load_n(&g_unity_fps_packed, __ATOMIC_ACQUIRE);
    if (!(packed & (1ULL << 62))) return 0;
    uint64_t last_ns = __atomic_load_n(&g_fps_last_ns_atomic, __ATOMIC_RELAXED);
    if (last_ns != 0) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t now_ns = (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
        if (now_ns > last_ns && (now_ns - last_ns) > 1500000000ULL) return 0;
    }
    return (jlong)packed;
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetModConfig(
        JNIEnv* env, jclass cls, jfloat fov, jint infBoost, jfloat speedMult, jfloat jumpMult, jint noPolice) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_mod_lock);
    g_mod_fov = (float)fov;
    g_mod_inf_boost = (int)infBoost;
    g_mod_speed_mult = (float)speedMult;
    g_mod_jump_mult = (float)jumpMult;
    g_mod_no_police = (int)noPolice;
    pthread_mutex_unlock(&g_mod_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetGraphicsConfig(
        JNIEnv* env, jclass cls, jint targetFps, jint vsync, jint msaa, jint shadows,
        jint shadowRes, jint shadowCascades, jfloat shadowDist, jfloat lodBias,
        jint aniso, jint maxQueued, jint postProcess, jint dynBones, jfloat farClip) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_mod_lock);
    g_gfx_cfg.target_fps = (int)targetFps;
    g_gfx_cfg.vsync = (int)vsync;
    g_gfx_cfg.msaa = (int)msaa;
    g_gfx_cfg.shadows = (int)shadows;
    g_gfx_cfg.shadow_res = (int)shadowRes;
    g_gfx_cfg.shadow_cascades = (int)shadowCascades;
    g_gfx_cfg.shadow_dist = (float)shadowDist;
    g_gfx_cfg.lod_bias = (float)lodBias;
    g_gfx_cfg.aniso = (int)aniso;
    g_gfx_cfg.max_queued = (int)maxQueued;
    g_gfx_cfg.post_process = (int)postProcess;
    g_gfx_cfg.dyn_bones = (int)dynBones;
    g_gfx_cfg.far_clip = (float)farClip;
    g_gfx_dirty = 1;
    pthread_mutex_unlock(&g_mod_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetRenderResolution(JNIEnv* env, jclass cls, jint width, jint height) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_mod_lock);
    g_req_res_w = (int)width;
    g_req_res_h = (int)height;
    g_gfx_dirty = 1;
    pthread_mutex_unlock(&g_mod_lock);
}

JNIEXPORT jstring JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetGraphicsInfo(JNIEnv* env, jclass cls) {
    (void)cls;
    char buf[160];
    char out[224];
    int32_t sw = 0, sh = 0;
    pthread_mutex_lock(&g_mod_lock);
    memcpy(buf, g_gfx_info_buf, sizeof(buf));
    sw = g_live_scr_w;
    sh = g_live_scr_h;
    pthread_mutex_unlock(&g_mod_lock);
    buf[sizeof(buf) - 1] = '\0';
    if (buf[0] && sw > 0 && sh > 0) {
        snprintf(out, sizeof(out), "%s | %dx%d", buf, (int)sw, (int)sh);
    } else if (sw > 0 && sh > 0) {
        snprintf(out, sizeof(out), "%dx%d", (int)sw, (int)sh);
    } else {
        snprintf(out, sizeof(out), "%s", buf);
    }
    return (*env)->NewStringUTF(env, out);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeQueueCustomMusic(
        JNIEnv* env, jclass cls, jstring uri, jstring title, jint audioType, jboolean playNow) {
    (void)cls;
    if (!uri) return;
    const char* c_uri = (*env)->GetStringUTFChars(env, uri, NULL);
    const char* c_title = title ? (*env)->GetStringUTFChars(env, title, NULL) : NULL;
    if (c_uri) {
        pthread_mutex_lock(&g_music_lock);
        int next = (g_music_q_tail + 1) % MAX_PENDING_MUSIC;
        if (next != g_music_q_head) {
            size_t ulen = strlen(c_uri);
            char* ucopy = (char*)malloc(ulen + 1);
            char* tcopy = NULL;
            if (ucopy) {
                memcpy(ucopy, c_uri, ulen + 1);
                const char* src_t = c_title ? c_title : "Custom Track";
                size_t tlen = strlen(src_t);
                tcopy = (char*)malloc(tlen + 1);
                if (tcopy) memcpy(tcopy, src_t, tlen + 1);
                g_music_queue[g_music_q_tail].uri = ucopy;
                g_music_queue[g_music_q_tail].title = tcopy;
                g_music_queue[g_music_q_tail].audio_type = (int)audioType;
                g_music_queue[g_music_q_tail].play_now = playNow ? 1 : 0;
                g_music_q_tail = next;
            }
        }
        pthread_mutex_unlock(&g_music_lock);
    }
    if (c_uri) (*env)->ReleaseStringUTFChars(env, uri, c_uri);
    if (c_title) (*env)->ReleaseStringUTFChars(env, title, c_title);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeNextMusicTrack(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_music_lock);
    g_mod_skip_track_req = 1;
    pthread_mutex_unlock(&g_music_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativePrevMusicTrack(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_music_lock);
    g_mod_prev_track_req = 1;
    pthread_mutex_unlock(&g_music_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeClearMusicTracks(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_music_lock);
    while (g_music_q_head != g_music_q_tail) {
        if (g_music_queue[g_music_q_head].uri) free(g_music_queue[g_music_q_head].uri);
        if (g_music_queue[g_music_q_head].title) free(g_music_queue[g_music_q_head].title);
        g_music_queue[g_music_q_head].uri = NULL;
        g_music_queue[g_music_q_head].title = NULL;
        g_music_q_head = (g_music_q_head + 1) % MAX_PENDING_MUSIC;
    }
    g_mod_clear_music_req = 1;
    pthread_mutex_unlock(&g_music_lock);
}

JNIEXPORT jstring JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetCurrentMusicTitle(JNIEnv* env, jclass cls) {
    (void)cls;
    char buf[256];
    pthread_mutex_lock(&g_music_lock);
    memcpy(buf, g_cur_track_title, sizeof(buf));
    pthread_mutex_unlock(&g_music_lock);
    buf[sizeof(buf) - 1] = '\0';
    return (*env)->NewStringUTF(env, buf);
}

JNIEXPORT jstring JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeGetPersistentDataPath(JNIEnv* env, jclass cls) {
    (void)cls;
    if (!ensure_ready() || !g_m_app_get_pdp || !s_runtime_invoke) return NULL;
    void* exc = NULL;
    void* str_obj = s_runtime_invoke(g_m_app_get_pdp, NULL, NULL, &exc);
    if (exc || !str_obj) return NULL;
    const uint8_t* p = (const uint8_t*)str_obj;
    int32_t len = *(const int32_t*)(p + 0x10);
    if (len <= 0 || len > 4096) return NULL;
    const jchar* chars = (const jchar*)(p + 0x14);
    return (*env)->NewString(env, chars, len);
}

JNIEXPORT jstring JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeLoadModLibrary(JNIEnv* env, jclass cls, jstring soPath) {
    (void)cls;
    if (!soPath) return (*env)->NewStringUTF(env, "null path");
    const char* c_path = (*env)->GetStringUTFChars(env, soPath, NULL);
    if (!c_path) return (*env)->NewStringUTF(env, "bad path");
    void* h = dlopen(c_path, RTLD_NOW | RTLD_LOCAL);
    (*env)->ReleaseStringUTFChars(env, soPath, c_path);
    if (!h) {
        const char* err = dlerror();
        return (*env)->NewStringUTF(env, err ? err : "dlopen failed");
    }
    fn_mod_init init_fn = (fn_mod_init)dlsym(h, "brc_mod_init");
    fn_mod_update upd_fn = (fn_mod_update)dlsym(h, "brc_mod_update");
    if (init_fn) init_fn();
    if (upd_fn && g_plugin_count < MAX_MOD_PLUGINS) {
        int dup = 0;
        for (int i = 0; i < g_plugin_count; i++) {
            if (g_plugin_updates[i] == upd_fn) { dup = 1; break; }
        }
        if (!dup) g_plugin_updates[g_plugin_count++] = upd_fn;
    }
    return NULL;
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetDiagRecording(
        JNIEnv* env, jclass cls, jboolean enabled, jstring logPath) {
    (void)cls;
    brc_cbb_set_diag_logger(diag_log_cb);
    if (enabled) {
        const char* cp = logPath ? (*env)->GetStringUTFChars(env, logPath, NULL) : NULL;
        pthread_mutex_lock(&g_diag_lock);
        if (g_diag_fp) { fclose(g_diag_fp); g_diag_fp = NULL; }
        if (cp && cp[0]) {
            snprintf(g_diag_path, sizeof(g_diag_path), "%s", cp);
            g_diag_fp = fopen(g_diag_path, "a");
            if (g_diag_fp) {
                g_diag_recording = 1;
                fprintf(g_diag_fp, "\n=== BRC BLACKBOX SESSION START (syms=%d flags=0x%x skin_diag=0x%x) ===\n",
                        g_syms_ok, (unsigned)__atomic_load_n(&g_diag_flags, __ATOMIC_RELAXED),
                        (unsigned)__atomic_load_n(&g_skin_diag, __ATOMIC_RELAXED));
                fprintf(g_diag_fp, "=== RECENT RING BUFFER (%d lines) ===\n", g_diag_ring_count);
                int start = (g_diag_ring_head - g_diag_ring_count + DIAG_RING_LINES) % DIAG_RING_LINES;
                for (int i = 0; i < g_diag_ring_count; i++) {
                    int idx = (start + i) % DIAG_RING_LINES;
                    fputs(g_diag_ring[idx], g_diag_fp);
                    fputc('\n', g_diag_fp);
                }
                fprintf(g_diag_fp, "=== LIVE STREAM ===\n");
                fflush(g_diag_fp);
            }
        }
        pthread_mutex_unlock(&g_diag_lock);
        if (cp) (*env)->ReleaseStringUTFChars(env, logPath, cp);
        diag_log("REC", "started native diag path=%s", g_diag_path);
    } else {
        diag_log("REC", "stopping native diag");
        pthread_mutex_lock(&g_diag_lock);
        if (g_diag_fp) {
            fprintf(g_diag_fp, "=== BRC BLACKBOX SESSION END ===\n");
            fflush(g_diag_fp);
            fclose(g_diag_fp);
            g_diag_fp = NULL;
        }
        g_diag_recording = 0;
        pthread_mutex_unlock(&g_diag_lock);
    }
}

JNIEXPORT jboolean JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeIsDiagRecording(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_diag_lock);
    int r = g_diag_recording;
    pthread_mutex_unlock(&g_diag_lock);
    return r ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeLogDiagEvent(
        JNIEnv* env, jclass cls, jstring tag, jstring msg) {
    (void)cls;
    const char* ct = tag ? (*env)->GetStringUTFChars(env, tag, NULL) : NULL;
    const char* cm = msg ? (*env)->GetStringUTFChars(env, msg, NULL) : NULL;
    diag_emit_raw(ct ? ct : "UI", cm ? cm : "");
    if (ct) (*env)->ReleaseStringUTFChars(env, tag, ct);
    if (cm) (*env)->ReleaseStringUTFChars(env, msg, cm);
}

JNIEXPORT jint JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeRepairSkinBundle(
        JNIEnv* env, jclass cls, jstring bundlePath) {
    (void)cls;
    if (!bundlePath) return -1;
    brc_cbb_set_diag_logger(diag_log_cb);
    const char* cp = (*env)->GetStringUTFChars(env, bundlePath, NULL);
    int rc = -1;
    char info[224]; info[0] = '\0';
    if (cp) {
        rc = brc_repair_bundle_file(cp, info, (int)sizeof(info));
        diag_log("REPAIR", "rc=%d path=%s info=%s", rc, cp, info);
        (*env)->ReleaseStringUTFChars(env, bundlePath, cp);
    }
    return (jint)rc;
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeInstallCrashHandler(
        JNIEnv* env, jclass cls, jstring crashPath) {
    (void)cls;
    const char* cp = crashPath ? (*env)->GetStringUTFChars(env, crashPath, NULL) : NULL;
    install_native_crash_handler(cp);
    if (cp) (*env)->ReleaseStringUTFChars(env, crashPath, cp);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeDumpRingBuffer(
        JNIEnv* env, jclass cls, jstring outPath) {
    (void)cls;
    if (!outPath) return;
    const char* cp = (*env)->GetStringUTFChars(env, outPath, NULL);
    if (!cp) return;
    int fd = open(cp, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        crash_ws(fd, "\n=== NATIVE RING BUFFER ===\n");
        crash_ws(fd, "step="); crash_ws(fd, (const char*)g_last_crash_step);
        crash_ws(fd, " skin_diag="); crash_wu64_hex(fd, (uint64_t)g_skin_diag_shadow);
        crash_ws(fd, "\nskin_err="); crash_ws(fd, g_skin_err_shadow);
        crash_ws(fd, "\nskin_path="); crash_ws(fd, g_skin_path_shadow);
        crash_ws(fd, "\n");
        pthread_mutex_lock(&g_diag_lock);
        int start = (g_diag_ring_head - g_diag_ring_count + DIAG_RING_LINES) % DIAG_RING_LINES;
        for (int i = 0; i < g_diag_ring_count; i++) {
            int idx = (start + i) % DIAG_RING_LINES;
            crash_ws(fd, g_diag_ring[idx]);
            crash_ws(fd, "\n");
        }
        pthread_mutex_unlock(&g_diag_lock);
        fsync(fd);
        close(fd);
    }
    (*env)->ReleaseStringUTFChars(env, outPath, cp);
}
