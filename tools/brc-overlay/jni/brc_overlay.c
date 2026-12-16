#include <jni.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef void* (*fn_domain_get)(void);
typedef void* (*fn_thread_current)(void);
typedef void* (*fn_thread_attach)(void* domain);
typedef const void** (*fn_domain_get_assemblies)(const void* domain, size_t* size);
typedef const void* (*fn_assembly_get_image)(const void* assembly);
typedef void* (*fn_class_from_name)(const void* image, const char* ns, const char* name);
typedef void* (*fn_class_get_method)(void* klass, const char* name, int argsCount);
typedef void* (*fn_class_get_field)(void* klass, const char* name);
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

typedef float (*fn_get_axis_raw)(void* il2cpp_str);
typedef uint8_t (*fn_get_mouse_present)(void);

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
static fn_method_get_name s_method_get_name = NULL;
static fn_method_get_param_count s_method_get_param_count = NULL;
static fn_method_get_param s_method_get_param = NULL;
static fn_type_get_name s_type_get_name = NULL;
static fn_free s_il2cpp_free = NULL;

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

/* Mod engine classes/fields/methods */
static int g_mod_syms_resolved = 0;
static void* g_f_unity_cached_ptr = NULL;
static void* g_m_cam_get_main = NULL;
static void* g_m_cam_get_fov = NULL;
static void* g_m_cam_set_fov = NULL;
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
static void* g_f_pl_char_visual = NULL;
static void* g_m_pl_set_char = NULL;
static void* g_m_pl_set_outfit = NULL;
static void* g_m_pl_set_style = NULL;
static void* g_f_stats_run_spd = NULL;
static void* g_f_stats_grind_spd = NULL;

/* Skin / Texture / Bundle runtime swap */
static void* g_k_byte = NULL;
static void* g_k_tex2d = NULL;
static void* g_m_tex2d_ctor2 = NULL;
static void* g_m_img_load = NULL;
static void* g_m_comp_get_go = NULL;
static void* g_m_go_get_comps_children = NULL;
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
static void* g_m_mp_play_next = NULL;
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
static int g_mod_skip_track_req = 0;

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
    if (k_uobj) g_f_unity_cached_ptr = s_class_get_field(k_uobj, "m_CachedPtr");

    void* k_cam = find_class_any(asms, count, "UnityEngine", "Camera");
    if (k_cam) {
        g_m_cam_get_main = s_class_get_method(k_cam, "get_main", 0);
        g_m_cam_get_fov = s_class_get_method(k_cam, "get_fieldOfView", 0);
        g_m_cam_set_fov = s_class_get_method(k_cam, "set_fieldOfView", 1);
    }

    void* k_app = find_class_any(asms, count, "UnityEngine", "Application");
    if (k_app) {
        g_m_app_get_pdp = s_class_get_method(k_app, "get_persistentDataPath", 0);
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
        g_f_pl_char_visual = s_class_get_field(k_player, "characterVisual");
        g_m_pl_set_char = s_class_get_method(k_player, "SetCharacter", 2);
        g_m_pl_set_outfit = s_class_get_method(k_player, "SetOutfit", 1);
        g_m_pl_set_style = s_class_get_method(k_player, "ChangeMoveStyleForTests", 1);
    }

    g_k_byte = find_class_any(asms, count, "System", "Byte");
    g_k_tex2d = find_class_any(asms, count, "UnityEngine", "Texture2D");
    if (g_k_tex2d) {
        g_m_tex2d_ctor2 = find_method_sig(g_k_tex2d, ".ctor", 2, "Int32", "Int32");
        g_t_tex2d = get_refl_type(g_k_tex2d);
    }
    void* k_imgc = find_class_any(asms, count, "UnityEngine", "ImageConversion");
    if (k_imgc) g_m_img_load = find_method_sig(k_imgc, "LoadImage", 2, "Texture2D", "Byte");
    void* k_comp = find_class_any(asms, count, "UnityEngine", "Component");
    if (k_comp) g_m_comp_get_go = s_class_get_method(k_comp, "get_gameObject", 0);
    void* k_go = find_class_any(asms, count, "UnityEngine", "GameObject");
    if (k_go) {
        g_m_go_get_comps_children = find_method_sig(k_go, "GetComponentsInChildren", 2, "System.Type", "Boolean");
        g_t_gameobject = get_refl_type(k_go);
    }
    void* k_rend = find_class_any(asms, count, "UnityEngine", "Renderer");
    if (k_rend) {
        g_t_renderer = get_refl_type(k_rend);
        g_m_rend_get_mat = s_class_get_method(k_rend, "get_material", 0);
    }
    void* k_smr = find_class_any(asms, count, "UnityEngine", "SkinnedMeshRenderer");
    if (k_smr) {
        g_t_skinned_rend = get_refl_type(k_smr);
        g_m_smr_get_mesh = s_class_get_method(k_smr, "get_sharedMesh", 0);
        g_m_smr_set_mesh = s_class_get_method(k_smr, "set_sharedMesh", 1);
    }
    void* k_mesh = find_class_any(asms, count, "UnityEngine", "Mesh");
    if (k_mesh) g_t_mesh = get_refl_type(k_mesh);
    void* k_mat = find_class_any(asms, count, "UnityEngine", "Material");
    if (k_mat) {
        g_m_mat_get_tex = s_class_get_method(k_mat, "get_mainTexture", 0);
        g_m_mat_set_tex = s_class_get_method(k_mat, "set_mainTexture", 1);
    }
    void* k_ab = find_class_any(asms, count, "UnityEngine", "AssetBundle");
    if (k_ab) {
        g_m_ab_load_file = find_method_sig(k_ab, "LoadFromFile", 1, "String", NULL);
        g_m_ab_load_asset = find_method_sig(k_ab, "LoadAsset", 2, "String", "Type");
    }

    void* k_stats = s_class_from_name(g_asm_csharp_img, "Reptile", "MovementStats");
    if (k_stats) {
        g_f_stats_run_spd = s_class_get_field(k_stats, "runSpeed");
        g_f_stats_grind_spd = s_class_get_field(k_stats, "grindSpeed");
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
        g_m_mp_play_next = s_class_get_method(k_mp, "PlayNext", 0);
    }

    void* k_mlp = s_class_from_name(g_asm_csharp_img, "Reptile", "MusicLibraryPlayer");
    if (k_mlp) {
        g_m_mlp_add_track = s_class_get_method(k_mlp, "AddTrack", 1);
        g_m_mlp_start_track = s_class_get_method(k_mlp, "StartTrack", 1);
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

    /* Handle skip next request */
    int do_skip = 0;
    pthread_mutex_lock(&g_music_lock);
    if (g_mod_skip_track_req) {
        do_skip = 1;
        g_mod_skip_track_req = 0;
    }
    pthread_mutex_unlock(&g_music_lock);
    if (do_skip && g_m_mp_play_next) {
        void* exc = NULL;
        s_runtime_invoke(g_m_mp_play_next, mp, NULL, &exc);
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
                    void* exc4 = NULL;
                    s_runtime_invoke(g_m_mp_add_track, mp, add_args, &exc4);
                    if (mlp && g_m_mlp_add_track) {
                        void* exc5 = NULL;
                        s_runtime_invoke(g_m_mlp_add_track, mlp, add_args, &exc5);
                    }
                    if (g_active_play_now && mlp && g_m_mlp_start_track) {
                        void* exc6 = NULL;
                        s_runtime_invoke(g_m_mlp_start_track, mlp, add_args, &exc6);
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

static void vbtn_tick_on_main_thread(void) {
    if (!g_classes_ok || !g_shared_obj || !s_runtime_invoke) return;
    int do_clear = 0;
    VBtnSlot snap[MAX_VBTNS];
    pthread_mutex_lock(&g_vbtn_lock);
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

static void clear_custom_skin_on_player(void) {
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
    if (s_gchandle_free && g_custom_tex_gc) { s_gchandle_free(g_custom_tex_gc); g_custom_tex_gc = 0; }
    if (s_gchandle_free && g_custom_mesh_gc) { s_gchandle_free(g_custom_mesh_gc); g_custom_mesh_gc = 0; }
    g_custom_tex_obj = NULL;
    g_custom_mesh_obj = NULL;
}

static void tick_character_and_skin_on_main_thread(void) {
    if (!g_f_wh_instance || !g_f_wh_cur_player) return;

    int do_look = 0, ch = -1, outf = -1, st = -1;
    int do_clear = 0, do_skin = 0;
    char* path = NULL;
    char* mesh_n = NULL;
    char* tex_n = NULL;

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
        mesh_n = g_skin_req_mesh; g_skin_req_mesh = NULL;
        tex_n = g_skin_req_tex; g_skin_req_tex = NULL;
        g_skin_req_pending = 0;
    }
    pthread_mutex_unlock(&g_skin_lock);

    if (!do_look && !do_clear && !do_skin) return;

    void* wh = NULL;
    s_field_static_get(g_f_wh_instance, &wh);
    if (!is_unity_obj_alive(wh)) goto cleanup;
    void* pl = NULL;
    s_field_get(wh, g_f_wh_cur_player, &pl);
    if (!is_unity_obj_alive(pl)) goto cleanup;

    if (do_look) {
        g_orig_mat_tex_count = 0;
        g_orig_smr = NULL;
        g_orig_smr_mesh = NULL;
        if (ch >= 0 && g_m_pl_set_char) {
            int32_t c = (int32_t)ch;
            int32_t o = (int32_t)(outf >= 0 ? outf : 0);
            void* a[2] = { &c, &o };
            void* exc = NULL;
            s_runtime_invoke(g_m_pl_set_char, pl, a, &exc);
        } else if (outf >= 0 && g_m_pl_set_outfit) {
            int32_t o = (int32_t)outf;
            void* a[1] = { &o };
            void* exc = NULL;
            s_runtime_invoke(g_m_pl_set_outfit, pl, a, &exc);
        }
        if (st >= 0 && g_m_pl_set_style) {
            int32_t ms = (int32_t)st;
            void* a[1] = { &ms };
            void* exc = NULL;
            s_runtime_invoke(g_m_pl_set_style, pl, a, &exc);
        }
    }

    if (do_clear) {
        clear_custom_skin_on_player();
    }

    if (do_skin && path) {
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
                                        }
                                    }
                                }
                            }
                        }
                    }
                    fclose(fp);
                }
            }
        } else if (g_m_ab_load_file && g_m_ab_load_asset && s_string_new) {
            void* pstr = s_string_new(path);
            if (pstr) {
                void* args[1] = { pstr };
                void* exc = NULL;
                void* ab = s_runtime_invoke(g_m_ab_load_file, NULL, args, &exc);
                if (!exc && is_unity_obj_alive(ab)) {
                    if (s_gchandle_free && g_active_bundle_gc) { s_gchandle_free(g_active_bundle_gc); g_active_bundle_gc = 0; }
                    g_active_bundle = ab;
                    if (s_gchandle_new) g_active_bundle_gc = s_gchandle_new(ab, 0);
                    if (tex_n && tex_n[0] && g_t_tex2d) {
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
                            }
                        }
                    }
                    if (mesh_n && mesh_n[0] && g_t_mesh) {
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
                            }
                        }
                    }
                }
            }
        }
    }

cleanup:
    if (path) free(path);
    if (mesh_n) free(mesh_n);
    if (tex_n) free(tex_n);
}

static void mod_tick_on_main_thread(void) {
    vbtn_tick_on_main_thread();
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
    s_method_get_param_count = (fn_method_get_param_count)dlsym(lib, "il2cpp_method_get_param_count");
    s_method_get_param = (fn_method_get_param)dlsym(lib, "il2cpp_method_get_param");
    s_type_get_name = (fn_type_get_name)dlsym(lib, "il2cpp_type_get_name");
    s_il2cpp_free = (fn_free)dlsym(lib, "il2cpp_free");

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

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeSetPlayerLook(
        JNIEnv* env, jclass cls, jint characterId, jint outfitId, jint moveStyleId) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_skin_lock);
    g_look_char_id = (int)characterId;
    g_look_outfit_id = (int)outfitId;
    g_look_style_id = (int)moveStyleId;
    g_look_req_pending = 1;
    pthread_mutex_unlock(&g_skin_lock);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeApplySkinFile(
        JNIEnv* env, jclass cls, jstring path, jstring meshName, jstring texName) {
    (void)cls;
    if (!path) return;
    const char* cp = (*env)->GetStringUTFChars(env, path, NULL);
    const char* cm = meshName ? (*env)->GetStringUTFChars(env, meshName, NULL) : NULL;
    const char* ct = texName ? (*env)->GetStringUTFChars(env, texName, NULL) : NULL;
    if (cp) {
        pthread_mutex_lock(&g_skin_lock);
        if (g_skin_req_path) free(g_skin_req_path);
        if (g_skin_req_mesh) free(g_skin_req_mesh);
        if (g_skin_req_tex) free(g_skin_req_tex);
        g_skin_req_path = strdup(cp);
        g_skin_req_mesh = (cm && cm[0]) ? strdup(cm) : NULL;
        g_skin_req_tex = (ct && ct[0]) ? strdup(ct) : NULL;
        g_skin_req_pending = 1;
        pthread_mutex_unlock(&g_skin_lock);
    }
    if (cp) (*env)->ReleaseStringUTFChars(env, path, cp);
    if (cm) (*env)->ReleaseStringUTFChars(env, meshName, cm);
    if (ct) (*env)->ReleaseStringUTFChars(env, texName, ct);
}

JNIEXPORT void JNICALL
Java_red_cyberhead_brc_BrcTouchActivity_nativeClearSkin(JNIEnv* env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_skin_lock);
    g_skin_clear_req = 1;
    g_skin_req_pending = 0;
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
