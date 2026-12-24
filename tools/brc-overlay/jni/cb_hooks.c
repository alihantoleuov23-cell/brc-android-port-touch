#define _GNU_SOURCE
#include "cb_hooks.h"
#include "cb_database.h"
#include "hook_arm64.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define METHOD_ATTR_STATIC 0x0010u

typedef struct { float x, y, z; } CbVec3;
typedef struct { float x, y, z, w; } CbQuat;

static CbHookEnv g_env;
static int g_hooks_done = 0, g_hooks_ok = 0, g_hooks_total = 0;
static int32_t g_mode_active_val = 1;
static int g_skates_hook_logged = 0;

/* Live pointers captured directly from game hooks */
static void* g_cached_gai = NULL;
static void* g_cached_sfx_lib = NULL;
static void* g_active_cs_obj = NULL;
static int g_skin_text_logged = 0;
#define CB_MAX_CUSTOM_CVS 32
static void* g_custom_cv_ptrs[CB_MAX_CUSTOM_CVS];
static int g_custom_cv_ptr_cnt = 0;
static void* g_f_cs_positions = NULL;
static void* g_f_cs_directions = NULL;
static void* g_f_cs_tf = NULL;
static void* g_f_cs_char_col = NULL;
static void* g_f_cs_char_trig = NULL;
static void* g_f_cs_swap_seq = NULL;
static void* g_m_list_vec_get = NULL;
static void* g_m_csc_init = NULL;
static void* g_m_csc_set_state = NULL;
static void* g_f_pl_motor_gd = NULL;
static void* g_f_gd_ground_limit = NULL;
static void* g_f_osc_char = NULL;

/* Cached IL2CPP fields & methods */
static void *g_f_msp_skate_l = NULL, *g_f_msp_skate_r = NULL;
static void *g_f_cs_selectable = NULL, *g_f_cs_chars_in_circle = NULL, *g_f_cs_player = NULL;
static void *g_m_cs_shuffle = NULL, *g_m_cs_create_char = NULL;
static void *g_m_list_add = NULL;
static void *g_f_csc_char = NULL, *g_f_csc_visual = NULL;
static void *g_f_pl_cv = NULL;
static void *g_m_pl_set_char = NULL, *g_m_pl_init_visual = NULL, *g_m_pl_play_anim = NULL;
static void *g_m_pl_set_rot_hard = NULL, *g_f_cv_bounce_hash = NULL;
static void *g_m_comp_get_go = NULL, *g_m_comp_get_tf = NULL, *g_m_tf_get_fwd = NULL;
static void *g_m_uobj_destroy = NULL;
static void *g_f_am_audio_sources = NULL, *g_f_am_mixer_groups = NULL, *g_m_am_play_nonloop = NULL;
static void *g_m_sc_get_random_clip = NULL;
static void *g_f_gg_player = NULL, *g_f_gg_graf_art = NULL, *g_f_gg_gai = NULL;
static void *g_f_pl_ui = NULL, *g_f_ui_graf_title = NULL, *g_m_tmp_set_text = NULL;
static void *g_f_osm_player = NULL;
static void *g_m_gai_find_char = NULL;
static void *g_f_csui_name = NULL, *g_f_csui_outfits = NULL, *g_m_csui_set_ms = NULL;
static void *g_f_sl_dict = NULL, *g_m_dict_contains = NULL, *g_m_dict_add = NULL;
static void *g_m_as_get_playing = NULL;
static int32_t g_gg_state_show_piece = -1;

/* Original function pointers */
typedef void (*fn_cv_init)(void*, int32_t, void*, uint8_t, float, const void*);
typedef void (*fn_cv_set_skates)(void*, int32_t, const void*);
typedef int32_t (*fn_cv_anim_static)(int32_t, const void*);
typedef void* (*fn_cl_get_fbx)(void*, int32_t, const void*);
typedef void* (*fn_get_char_name_s)(int32_t, const void*);
typedef void* (*fn_get_char_name_i)(void*, int32_t, const void*);
typedef void* (*fn_get_skin_text_s)(void*, const void*);
typedef void* (*fn_get_skin_text_i)(void*, void*, const void*);
typedef void* (*fn_get_skin_text_s2)(void*, void*, const void*);
typedef void* (*fn_gai_find_char)(void*, int32_t, const void*);
typedef void* (*fn_gai_find_title)(void*, void*, const void*);
typedef void (*fn_gg_set_state_visual)(void*, int32_t, const void*);
typedef int32_t (*fn_am_get_voice_col)(void*, int32_t, const void*);
typedef int32_t (*fn_am_play_voice_char)(void*, int32_t, int32_t, const void*);
typedef void (*fn_am_play_voice_full)(void*, int32_t*, int32_t, int32_t, void*, int32_t, const void*);
typedef void (*fn_sl_init)(void*, const void*);
typedef void* (*fn_sl_get_col)(void*, int32_t, const void*);
typedef void (*fn_cs_populate)(void*, void*, const void*);
typedef void (*fn_cs_set_player)(void*, int32_t, const void*);
typedef int32_t (*fn_cs_seq_anim)(void*, int32_t, const void*);
typedef void (*fn_cs_create_char)(void*, int32_t, int32_t, int32_t, const void*);
typedef void* (*fn_ssd_get_progress)(void*, int32_t, const void*);
typedef void (*fn_csui_set_info)(void*, int32_t, const void*);
typedef void (*fn_osm_activate)(void*, const void*);
typedef void (*fn_osm_btn_ev)(void*, void*, int32_t, const void*);

static fn_cv_init g_orig_cv_init = NULL;
typedef void* (*fn_cc_get_visual)(void*, int32_t, const void*);
typedef void* (*fn_cc_create_visual)(void*, int32_t, void*, uint8_t, float, const void*);
static fn_cc_get_visual g_orig_cc_get_visual = NULL;
static fn_cc_create_visual g_orig_cc_create_visual = NULL;
static fn_cv_set_skates g_orig_cv_set_skates = NULL;
static fn_cv_anim_static g_orig_cv_freestyle = NULL, g_orig_cv_bounce = NULL;
static fn_cl_get_fbx g_orig_cl_get_fbx = NULL;
static fn_get_char_name_s g_orig_get_char_name_s0 = NULL, g_orig_get_char_name_s1 = NULL;
static fn_get_char_name_i g_orig_get_char_name_i = NULL;
static fn_get_skin_text_s g_orig_get_skin_text_s = NULL;
static fn_get_skin_text_i g_orig_get_skin_text_i = NULL;
typedef void* (*fn_get_skin_text_i2)(void*, void*, void*, const void*);
static fn_get_skin_text_s2 g_orig_get_skin_text_s2 = NULL;
static fn_get_skin_text_i2 g_orig_get_skin_text_i2 = NULL;
static fn_gai_find_char g_orig_gai_find_char = NULL;
static fn_gai_find_title g_orig_gai_find_title = NULL;
static fn_gg_set_state_visual g_orig_gg_set_state_visual = NULL;
static fn_am_get_voice_col g_orig_am_get_voice_col = NULL;
static fn_am_play_voice_char g_orig_am_play_voice_char = NULL;
static fn_am_play_voice_full g_orig_am_play_voice_full = NULL;
static fn_sl_init g_orig_sl_init = NULL;
static fn_sl_get_col g_orig_sl_get_col = NULL;
static fn_cs_populate g_orig_cs_populate = NULL;
static fn_cs_set_player g_orig_cs_set_player = NULL;
static fn_cs_seq_anim g_orig_cs_seq_anim = NULL;
static fn_cs_create_char g_orig_cs_create_char = NULL;
typedef void (*fn_osc_set_mat)(void*, uintptr_t, uintptr_t, const void*);
static fn_ssd_get_progress g_orig_ssd_get_progress = NULL;
static fn_osc_set_mat g_orig_osc_set_mat = NULL;
static fn_csui_set_info g_orig_csui_set_info = NULL;
static fn_osm_activate g_orig_osm_activate = NULL;
static fn_osm_btn_ev g_orig_osm_btn_sel = NULL, g_orig_osm_btn_clk = NULL;

void* cb_hooks_get_cached_gai(void) {
    void* p = __atomic_load_n(&g_cached_gai, __ATOMIC_RELAXED);
    if (p && g_env.is_unity_alive && !g_env.is_unity_alive(p)) return NULL;
    return p;
}

void* cb_hooks_get_cached_sfx_lib(void) {
    void* p = __atomic_load_n(&g_cached_sfx_lib, __ATOMIC_RELAXED);
    if (p && g_env.is_unity_alive && !g_env.is_unity_alive(p)) return NULL;
    return p;
}

int cb_hooks_is_in_cypher(void) {
    void* cs = __atomic_load_n(&g_active_cs_obj, __ATOMIC_RELAXED);
    if (!cs) return 0;
    if (g_env.is_unity_alive && !g_env.is_unity_alive(cs)) {
        __atomic_store_n(&g_active_cs_obj, NULL, __ATOMIC_RELAXED);
        return 0;
    }
    if (g_m_comp_get_go && g_env.m_go_get_active_hier && g_env.runtime_invoke) {
        void* e = NULL;
        void* go = g_env.runtime_invoke(g_m_comp_get_go, cs, NULL, &e);
        if (!e && go) {
            e = NULL;
            void* ab = g_env.runtime_invoke(g_env.m_go_get_active_hier, go, NULL, &e);
            if (!e && ab && *(const uint8_t*)((const uint8_t*)ab + 0x10) == 0) return 0;
        }
    }
    return 1;
}

static void cache_gai(void* gai) {
    if (!gai) return;
    if (g_env.is_unity_alive && !g_env.is_unity_alive(gai)) return;
    void* prev = __atomic_load_n(&g_cached_gai, __ATOMIC_RELAXED);
    if (prev != gai) {
        __atomic_store_n(&g_cached_gai, gai, __ATOMIC_RELAXED);
        if (g_env.log_fn) g_env.log_fn("CB_HOOK", "captured live GraffitiArtInfo=%p", gai);
    }
}

static void cache_sfx_lib(void* sl) {
    if (!sl) return;
    if (g_env.is_unity_alive && !g_env.is_unity_alive(sl)) return;
    void* prev = __atomic_load_n(&g_cached_sfx_lib, __ATOMIC_RELAXED);
    if (prev != sl) {
        __atomic_store_n(&g_cached_sfx_lib, sl, __ATOMIC_RELAXED);
        if (g_env.log_fn) g_env.log_fn("CB_HOOK", "captured live SfxLibrary=%p", sl);
    }
}

static int is_method_static(void* mi) {
    if (!mi || !g_env.method_get_flags) return -1;
    uint32_t iflags = 0;
    return (g_env.method_get_flags(mi, &iflags) & METHOD_ATTR_STATIC) ? 1 : 0;
}

static void* get_ref_field(void* obj, void* field) {
    if (!obj || !field || !g_env.field_get) return NULL;
    void* val = NULL;
    g_env.field_get(obj, field, &val);
    return val;
}

static void* obj_to_tf(void* obj) {
    if (!obj) return NULL;
    if (g_env.is_unity_alive && !g_env.is_unity_alive(obj)) return NULL;
    if (!g_env.runtime_invoke) return NULL;
    int is_go = 0;
    if (g_env.object_get_class && g_env.k_gameobject) {
        is_go = (g_env.object_get_class(obj) == g_env.k_gameobject);
    }
    if (is_go && g_env.m_go_get_tf) {
        void* exc = NULL;
        void* tf = g_env.runtime_invoke(g_env.m_go_get_tf, obj, NULL, &exc);
        if (!exc && tf && (!g_env.is_unity_alive || g_env.is_unity_alive(tf))) return tf;
    }
    if (!is_go && g_m_comp_get_tf) {
        void* exc = NULL;
        void* tf = g_env.runtime_invoke(g_m_comp_get_tf, obj, NULL, &exc);
        if (!exc && tf && (!g_env.is_unity_alive || g_env.is_unity_alive(tf))) return tf;
    }
    if (!g_env.object_get_class || !g_env.k_gameobject) {
        if (g_m_comp_get_tf) {
            void* exc = NULL;
            void* tf = g_env.runtime_invoke(g_m_comp_get_tf, obj, NULL, &exc);
            if (!exc && tf && (!g_env.is_unity_alive || g_env.is_unity_alive(tf))) return tf;
        }
    }
    return NULL;
}

static void* find_direct_child_ci(void* parent_tf, const char* target) {
    if (!parent_tf || !target || !g_env.runtime_invoke || !g_env.m_tf_child_cnt ||
        !g_env.m_tf_get_child || !g_env.m_uobj_get_name || !g_env.il2cpp_str_to_utf8) return NULL;
    if (g_env.is_unity_alive && !g_env.is_unity_alive(parent_tf)) return NULL;
    void* exc = NULL;
    void* bcnt = g_env.runtime_invoke(g_env.m_tf_child_cnt, parent_tf, NULL, &exc);
    if (exc || !bcnt) return NULL;
    int32_t cnt = *(const int32_t*)((const uint8_t*)bcnt + 0x10);
    char nm[128];
    for (int32_t i = 0; i < cnt; i++) {
        void* a[1] = { &i }; void* e2 = NULL;
        void* ctf = g_env.runtime_invoke(g_env.m_tf_get_child, parent_tf, a, &e2);
        if (e2 || !ctf) continue;
        void* e3 = NULL;
        void* s = g_env.runtime_invoke(g_env.m_uobj_get_name, ctf, NULL, &e3);
        if (e3 || !s) continue;
        nm[0] = '\0'; g_env.il2cpp_str_to_utf8(s, nm, (int)sizeof(nm));
        if (strcasecmp(nm, target) == 0) return ctf;
    }
    return NULL;
}

static void copy_local_trs(void* src_tf, void* dst_tf) {
    if (!src_tf || !dst_tf || !g_env.runtime_invoke) return;
    if (g_env.m_tf_get_lpos && g_env.m_tf_set_lpos) {
        void* e = NULL; void* b = g_env.runtime_invoke(g_env.m_tf_get_lpos, src_tf, NULL, &e);
        if (!e && b) { CbVec3 v = *(const CbVec3*)((const uint8_t*)b + 0x10); void* a[1] = { &v }; e = NULL; g_env.runtime_invoke(g_env.m_tf_set_lpos, dst_tf, a, &e); }
    }
    if (g_env.m_tf_get_lrot && g_env.m_tf_set_lrot) {
        void* e = NULL; void* b = g_env.runtime_invoke(g_env.m_tf_get_lrot, src_tf, NULL, &e);
        if (!e && b) { CbQuat q = *(const CbQuat*)((const uint8_t*)b + 0x10); void* a[1] = { &q }; e = NULL; g_env.runtime_invoke(g_env.m_tf_set_lrot, dst_tf, a, &e); }
    }
    if (g_env.m_tf_get_lscale && g_env.m_tf_set_lscale) {
        void* e = NULL; void* b = g_env.runtime_invoke(g_env.m_tf_get_lscale, src_tf, NULL, &e);
        if (!e && b) { CbVec3 v = *(const CbVec3*)((const uint8_t*)b + 0x10); void* a[1] = { &v }; e = NULL; g_env.runtime_invoke(g_env.m_tf_set_lscale, dst_tf, a, &e); }
    }
}

static void tmp_set_text_str(void* tmp_obj, const char* txt) {
    if (!tmp_obj || !txt || !g_env.string_new || !g_env.runtime_invoke) return;
    if (!g_m_tmp_set_text && g_env.object_get_class && g_env.class_get_method) {
        void* tk = g_env.object_get_class(tmp_obj);
        if (tk) g_m_tmp_set_text = g_env.class_get_method(tk, "set_text", 1);
    }
    if (!g_m_tmp_set_text) return;
    void* s = g_env.string_new(txt);
    if (!s) return;
    void* a[1] = { s };
    void* e = NULL;
    g_env.runtime_invoke(g_m_tmp_set_text, tmp_obj, a, &e);
}

/* ---------- 0. CharacterConstructor::GetCharacterVisual & CreateNewCharacterVisual ---------- */
static void* hook_cc_get_visual(void* self, int32_t ch, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        int32_t fb = (cc && cc->bound_vanilla >= 0 && cc->bound_vanilla <= cb_db_characters_max()) ? cc->bound_vanilla : 3;
        ch = fb;
    }
    return g_orig_cc_get_visual ? g_orig_cc_get_visual(self, ch, mi) : NULL;
}

static void* build_cb_custom_visual(int32_t ch, const CbCharacter* cc, void* anim_ctrl, uint8_t ik, float ground_limit) {
    if (!cc || !cc->loaded || !cc->prefab_go) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR build_cv ch=%d reason=bad_cc(cc=%p ld=%d p=%p)", ch, cc, cc ? cc->loaded : -1, cc ? cc->prefab_go : NULL);
        return NULL;
    }
    if (g_env.is_unity_alive && !g_env.is_unity_alive(cc->prefab_go)) {
        if (g_env.log_fn) g_env.log_fn("VISUAL_WARN", "CYPHER build_cv ch=%d reason=prefab_dead(p=%p)", ch, cc->prefab_go);
        return NULL;
    }
    if (!g_env.object_new || !g_env.k_gameobject || !g_env.m_go_ctor1 || !g_env.m_go_add_comp ||
        !g_env.m_go_set_active || !g_env.m_tf_set_parent || !g_env.m_uobj_inst1 ||
        !g_env.t_cv || !g_env.m_cv_init || !g_env.runtime_invoke) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR build_cv ch=%d reason=missing_api", ch);
        return NULL;
    }
    void* wrapper = g_env.object_new(g_env.k_gameobject);
    if (!wrapper) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR build_cv ch=%d reason=obj_new_null", ch);
        return NULL;
    }
    char wlabel[96];
    snprintf(wlabel, sizeof(wlabel), "%s Visuals", cc->name[0] ? cc->name : "Custom");
    void* wname = g_env.string_new ? g_env.string_new(wlabel) : NULL;
    void* exc = NULL;
    if (wname) { void* ca[1] = { wname }; g_env.runtime_invoke(g_env.m_go_ctor1, wrapper, ca, &exc); }
    if (exc || (g_env.is_unity_alive && !g_env.is_unity_alive(wrapper))) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR build_cv ch=%d reason=go_ctor exc=%p", ch, exc);
        return NULL;
    }
    uint8_t off = 0, on = 1;
    void* sa_off[1] = { &off };
    void* sa_on[1] = { &on };
    exc = NULL; g_env.runtime_invoke(g_env.m_go_set_active, wrapper, sa_off, &exc);
    void* wrap_tf = obj_to_tf(wrapper);
    if (!wrap_tf) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR build_cv ch=%d reason=wrap_tf_null", ch);
        if (g_m_uobj_destroy) { void* da[1] = { wrapper }; void* de = NULL; g_env.runtime_invoke(g_m_uobj_destroy, NULL, da, &de); }
        return NULL;
    }
    void* ia[1] = { cc->prefab_go };
    exc = NULL;
    void* model = g_env.runtime_invoke(g_env.m_uobj_inst1, NULL, ia, &exc);
    if (exc || !model || (g_env.is_unity_alive && !g_env.is_unity_alive(model))) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR build_cv ch=%d reason=inst_fail exc=%p model=%p", ch, exc, model);
        if (g_m_uobj_destroy) { void* da[1] = { wrapper }; void* de = NULL; g_env.runtime_invoke(g_m_uobj_destroy, NULL, da, &de); }
        return NULL;
    }
    void* model_tf = obj_to_tf(model);
    if (model_tf) {
        uint8_t wp_stays = 0; void* pa[2] = { wrap_tf, &wp_stays };
        exc = NULL; g_env.runtime_invoke(g_env.m_tf_set_parent, model_tf, pa, &exc);
    }
    if (g_env.apply_cypher_mats_fn) g_env.apply_cypher_mats_fn(model, ch);
    exc = NULL; g_env.runtime_invoke(g_env.m_go_set_active, model, sa_on, &exc);
    if (g_env.t_animator && g_env.m_go_get_comp) {
        void* aa[1] = { g_env.t_animator }; exc = NULL;
        void* anim = g_env.runtime_invoke(g_env.m_go_get_comp, model, aa, &exc);
        if ((exc || !anim) && g_env.m_go_get_comps_children) {
            uint8_t inc = 1; void* a2[2] = { g_env.t_animator, &inc }; exc = NULL;
            void* arr = g_env.runtime_invoke(g_env.m_go_get_comps_children, model, a2, &exc);
            if (!exc && arr && *(const int32_t*)((const uint8_t*)arr + 0x18) > 0)
                anim = ((void* const*)((const uint8_t*)arr + 0x20))[0];
        }
        if (anim && (!g_env.is_unity_alive || g_env.is_unity_alive(anim))) {
            if (g_env.m_anim_set_root_mot) { exc = NULL; g_env.runtime_invoke(g_env.m_anim_set_root_mot, anim, sa_off, &exc); }
            if (g_env.m_anim_set_cull) { int32_t cm = 0; void* cma[1] = { &cm }; exc = NULL; g_env.runtime_invoke(g_env.m_anim_set_cull, anim, cma, &exc); }
        }
    }
    if (g_env.t_skinned_rend && g_env.m_go_get_comps_children && g_env.m_smr_set_offscr) {
        uint8_t inc = 1; void* ra[2] = { g_env.t_skinned_rend, &inc }; exc = NULL;
        void* rarr = g_env.runtime_invoke(g_env.m_go_get_comps_children, model, ra, &exc);
        if (!exc && rarr) {
            int32_t rlen = *(const int32_t*)((const uint8_t*)rarr + 0x18);
            void* const* ritems = (void* const*)((const uint8_t*)rarr + 0x20);
            for (int32_t ri = 0; ri < rlen; ri++) {
                if (ritems[ri] && (!g_env.is_unity_alive || g_env.is_unity_alive(ritems[ri]))) {
                    void* re = NULL; g_env.runtime_invoke(g_env.m_smr_set_offscr, ritems[ri], sa_on, &re);
                }
            }
        }
    }
    void* aca[1] = { g_env.t_cv }; exc = NULL;
    void* new_cv = g_env.runtime_invoke(g_env.m_go_add_comp, wrapper, aca, &exc);
    if (exc || !new_cv || (g_env.is_unity_alive && !g_env.is_unity_alive(new_cv))) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR build_cv ch=%d reason=add_cv_fail exc=%p cv=%p", ch, exc, new_cv);
        if (g_m_uobj_destroy) { void* da[1] = { wrapper }; void* de = NULL; g_env.runtime_invoke(g_m_uobj_destroy, NULL, da, &de); }
        return NULL;
    }
    void* init_a[4] = { &ch, anim_ctrl, &ik, &ground_limit }; exc = NULL;
    g_env.runtime_invoke(g_env.m_cv_init, new_cv, init_a, &exc);
    if (exc) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "CreateNewCharacterVisual Init exc ch=%d", ch);
        if (g_m_uobj_destroy) { void* da[1] = { wrapper }; void* de = NULL; g_env.runtime_invoke(g_m_uobj_destroy, NULL, da, &de); }
        return NULL;
    }
    if (g_custom_cv_ptr_cnt < CB_MAX_CUSTOM_CVS) {
        g_custom_cv_ptrs[g_custom_cv_ptr_cnt++] = new_cv;
    } else {
        g_custom_cv_ptrs[0] = new_cv;
    }
    exc = NULL; g_env.runtime_invoke(g_env.m_go_set_active, wrapper, sa_on, &exc);
    return new_cv;
}

static void* hook_cc_create_visual(void* self, int32_t ch, void* anim_ctrl, uint8_t ik, float ground_limit, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        void* custom_cv = build_cb_custom_visual(ch, cc, anim_ctrl, ik, ground_limit);
        if (g_env.log_fn) {
            g_env.log_fn("CB_CYPHER", "CreateNewCharacterVisual ch=%d loaded=%d custom_cv=%p",
                         ch, cc ? cc->loaded : 0, custom_cv);
        }
        if (custom_cv) return custom_cv;
        return g_orig_cc_create_visual ? g_orig_cc_create_visual(self, 3, anim_ctrl, ik, ground_limit, mi) : NULL;
    }
    return g_orig_cc_create_visual ? g_orig_cc_create_visual(self, ch, anim_ctrl, ik, ground_limit, mi) : NULL;
}

/* ---------- 0d. OutfitSwappableCharacter::SetMaterialAndOutfit guard ---------- */
static int is_tracked_custom_cv(void* obj) {
    if (!obj) return 0;
    for (int i = 0; i < g_custom_cv_ptr_cnt; i++) {
        if (g_custom_cv_ptrs[i] == obj) return 1;
    }
    if (g_f_osc_char && g_env.field_get) {
        int32_t ch = -1;
        g_env.field_get(obj, g_f_osc_char, &ch);
        if (ch > cb_db_characters_max()) return 1;
    }
    return 0;
}

static void hook_osc_set_mat(void* self, uintptr_t a0, uintptr_t a1, const void* mi) {
    if (is_tracked_custom_cv(self)) return;
    if (g_orig_osc_set_mat) g_orig_osc_set_mat(self, a0, a1, mi);
}

/* ---------- 1. CharacterVisual::Init ---------- */
static void hook_cv_init(void* self, int32_t ch, void* anim_ctrl, uint8_t ik, float ground_limit, const void* mi) {
    if (g_orig_cv_init) g_orig_cv_init(self, ch, anim_ctrl, ik, ground_limit, mi);
    if (!self || !g_env.f_cv_can_blink || !g_env.field_set) return;
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc) {
        uint8_t nb = cc->loaded ? (uint8_t)(cc->can_blink ? 1 : 0) : 0;
        g_env.field_set(self, g_env.f_cv_can_blink, &nb);
    } else if (ch > cb_db_characters_max()) {
        uint8_t nb = 0;
        g_env.field_set(self, g_env.f_cv_can_blink, &nb);
    }
}

/* ---------- 2. CharacterVisual::SetInlineSkatesPropsMode ---------- */
static void hook_cv_set_skates(void* self, int32_t mode, const void* mi) {
    if (g_orig_cv_set_skates) g_orig_cv_set_skates(self, mode, mi);
    if (mode != g_mode_active_val || !self || !g_env.f_cv_footl || !g_env.f_cv_footr ||
        !g_env.f_cv_msp || !g_env.field_get || !g_f_msp_skate_l || !g_f_msp_skate_r) return;
    void* fl = get_ref_field(self, g_env.f_cv_footl);
    void* fr = get_ref_field(self, g_env.f_cv_footr);
    void* msp = get_ref_field(self, g_env.f_cv_msp);
    if (!fl || !fr || !msp) return;
    void* ol = find_direct_child_ci(fl, "skateOffsetL");
    void* or_ = find_direct_child_ci(fr, "skateOffsetR");
    void* sl = get_ref_field(msp, g_f_msp_skate_l);
    void* sr = get_ref_field(msp, g_f_msp_skate_r);
    if (!g_skates_hook_logged && g_env.log_fn) {
        g_skates_hook_logged = 1;
        g_env.log_fn("CB_SKATES", "ACTIVE offL=%p offR=%p skateL=%p skateR=%p", ol, or_, sl, sr);
    }
    if (!ol || !or_) return;
    void* slt = obj_to_tf(sl);
    void* srt = obj_to_tf(sr);
    if (slt) copy_local_trs(ol, slt);
    if (srt) copy_local_trs(or_, srt);
}

/* ---------- 3-4. Freestyle & Bounce anims ---------- */
static int32_t hook_cv_freestyle(int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc) ch = cc->loaded ? cc->freestyle_anim : 3;
    else if (ch > cb_db_characters_max()) ch = 3;
    return g_orig_cv_freestyle ? g_orig_cv_freestyle(ch, mi) : 0;
}

static int32_t hook_cv_bounce(int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc) ch = cc->bounce_anim;
    else if (ch > cb_db_characters_max()) ch = 3;
    return g_orig_cv_bounce ? g_orig_cv_bounce(ch, mi) : 0;
}

/* ---------- 5. CharacterLoader::GetCharacterFbx ---------- */
static void* hook_cl_get_fbx(void* self, int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->loaded && cc->prefab_go && (!g_env.is_unity_alive || g_env.is_unity_alive(cc->prefab_go))) {
        return cc->prefab_go;
    }
    if (ch > cb_db_characters_max()) ch = 3;
    return g_orig_cl_get_fbx ? g_orig_cl_get_fbx(self, ch, mi) : NULL;
}

/* ---------- 6. TextMeshProGameTextLocalizer::GetCharacterName ---------- */
static void* hook_get_char_name_s0(int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->name[0] && g_env.string_new) return g_env.string_new(cc->name);
    if (ch > cb_db_characters_max()) return g_env.string_new ? g_env.string_new("Custom") : NULL;
    return g_orig_get_char_name_s0 ? g_orig_get_char_name_s0(ch, mi) : NULL;
}

static void* hook_get_char_name_s1(int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->name[0] && g_env.string_new) return g_env.string_new(cc->name);
    return g_orig_get_char_name_s1 ? g_orig_get_char_name_s1(ch, mi) : NULL;
}

static void* hook_get_char_name_i(void* self, int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->name[0] && g_env.string_new) return g_env.string_new(cc->name);
    if (ch > cb_db_characters_max()) return g_env.string_new ? g_env.string_new("Custom") : NULL;
    return g_orig_get_char_name_i ? g_orig_get_char_name_i(self, ch, mi) : NULL;
}

/* ---------- 7. TextMeshProGameTextLocalizer::GetSkinText ---------- */
static void* resolve_custom_skin_text(void* loc_key_str) {
    if (!loc_key_str || !g_env.il2cpp_str_to_utf8 || !g_env.string_new) return NULL;
    int32_t ch = cb_db_get_selected_outfit_char();
    if (ch < 0) return NULL;
    char key[64];
    key[0] = '\0';
    g_env.il2cpp_str_to_utf8(loc_key_str, key, (int)sizeof(key));
    int oi = -1;
    if (strcmp(key, "U_SKIN_SPRING") == 0) oi = 0;
    else if (strcmp(key, "U_SKIN_SUMMER") == 0) oi = 1;
    else if (strcmp(key, "U_SKIN_AUTUMN") == 0) oi = 2;
    else if (strcmp(key, "U_SKIN_WINTER") == 0) oi = 3;
    if (oi < 0) return NULL;
    const char* oname = cb_db_get_outfit_name(ch, oi);
    return (oname && oname[0]) ? g_env.string_new(oname) : NULL;
}

static void* hook_get_skin_text_s(void* loc_key_str, const void* mi) {
    void* res = resolve_custom_skin_text(loc_key_str);
    if (res) return res;
    return g_orig_get_skin_text_s ? g_orig_get_skin_text_s(loc_key_str, mi) : NULL;
}

static void* hook_get_skin_text_i(void* self, void* loc_key_str, const void* mi) {
    void* res = resolve_custom_skin_text(loc_key_str);
    if (res) return res;
    return g_orig_get_skin_text_i ? g_orig_get_skin_text_i(self, loc_key_str, mi) : NULL;
}

static void* hook_get_skin_text_s2(void* loc_key_str, void* arg2, const void* mi) {
    void* res = resolve_custom_skin_text(loc_key_str);
    if (res) return res;
    return g_orig_get_skin_text_s2 ? g_orig_get_skin_text_s2(loc_key_str, arg2, mi) : NULL;
}

static void* hook_get_skin_text_i2(void* self, void* loc_key_str, void* arg2, const void* mi) {
    if (!g_skin_text_logged && g_env.log_fn) {
        g_skin_text_logged = 1;
        char kbuf[64]; kbuf[0] = '\0';
        if (loc_key_str && g_env.il2cpp_str_to_utf8) g_env.il2cpp_str_to_utf8(loc_key_str, kbuf, (int)sizeof(kbuf));
        g_env.log_fn("CB_OUTFIT", "GetSkinText/2(I) key='%s' sel_char=%d", kbuf, cb_db_get_selected_outfit_char());
    }
    void* res = resolve_custom_skin_text(loc_key_str);
    if (res) return res;
    return g_orig_get_skin_text_i2 ? g_orig_get_skin_text_i2(self, loc_key_str, arg2, mi) : NULL;
}

/* ---------- 8-9. GraffitiArtInfo::FindByCharacter / FindByTitle ---------- */
static void* hook_gai_find_char(void* self, int32_t ch, const void* mi) {
    cache_gai(self);
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->has_graffiti && cc->graf_art && (!g_env.is_unity_alive || g_env.is_unity_alive(cc->graf_art))) {
        return cc->graf_art;
    }
    if (ch > cb_db_characters_max()) ch = 3;
    return g_orig_gai_find_char ? g_orig_gai_find_char(self, ch, mi) : NULL;
}

static void* hook_gai_find_title(void* self, void* title_str, const void* mi) {
    cache_gai(self);
    void* orig = g_orig_gai_find_title ? g_orig_gai_find_title(self, title_str, mi) : NULL;
    if (orig) return orig;
    if (title_str && g_env.il2cpp_str_to_utf8) {
        char buf[128];
        buf[0] = '\0';
        g_env.il2cpp_str_to_utf8(title_str, buf, (int)sizeof(buf));
        if (buf[0]) {
            const CbCharacter* cc = cb_db_get_by_graffiti_title(buf);
            if (cc && cc->has_graffiti && cc->graf_art &&
                (!g_env.is_unity_alive || g_env.is_unity_alive(cc->graf_art))) {
                return cc->graf_art;
            }
        }
    }
    return NULL;
}

/* ---------- 10. GraffitiGame::SetStateVisual (title update + capture gai) ---------- */
static void hook_gg_set_state_visual(void* self, int32_t set_state, const void* mi) {
    if (g_orig_gg_set_state_visual) g_orig_gg_set_state_visual(self, set_state, mi);
    if (self && g_f_gg_gai) {
        void* gai = get_ref_field(self, g_f_gg_gai);
        if (gai) cache_gai(gai);
    }
    if (!self || g_gg_state_show_piece < 0 || set_state != g_gg_state_show_piece) return;
    if (!g_f_gg_player || !g_f_gg_graf_art || !g_f_gg_gai || !g_env.f_pl_char || !g_env.field_get ||
        !g_f_pl_ui || !g_f_ui_graf_title || !g_env.string_new || !g_env.runtime_invoke) return;
    void* pl = get_ref_field(self, g_f_gg_player);
    if (!pl) return;
    int32_t pch = -1;
    g_env.field_get(pl, g_env.f_pl_char, &pch);
    const CbCharacter* cc = cb_db_get_by_char(pch);
    if (!cc || !cc->has_graffiti || !cc->graffiti_title[0]) return;
    void* ga = get_ref_field(self, g_f_gg_graf_art);
    void* gai = get_ref_field(self, g_f_gg_gai);
    if (cc->graf_art && ga && ga != cc->graf_art) return;
    if (!cc->graf_art && gai && g_m_gai_find_char && ga) {
        int32_t qch = (pch > cb_db_characters_max()) ? 3 : pch;
        void* fa[1] = { &qch };
        void* exc = NULL;
        void* expected = g_env.runtime_invoke(g_m_gai_find_char, gai, fa, &exc);
        if (exc || expected != ga) return;
    }
    void* ui = get_ref_field(pl, g_f_pl_ui);
    void* tmp = ui ? get_ref_field(ui, g_f_ui_graf_title) : NULL;
    if (!tmp) return;
    char quoted[140];
    snprintf(quoted, sizeof(quoted), "'%s'", cc->graffiti_title);
    tmp_set_text_str(tmp, quoted);
}

/* ---------- 11-13. AudioManager voice hooks ---------- */
static int32_t hook_am_get_voice_col(void* self, int32_t ch, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        if (cc && cc->sfx_id > 0) return cc->sfx_id;
        return 0; /* SfxCollectionID.NONE */
    }
    return g_orig_am_get_voice_col ? g_orig_am_get_voice_col(self, ch, mi) : 0;
}

static int32_t hook_am_play_voice_char(void* self, int32_t ch, int32_t clip_id, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        if (cc && cc->sfx_col && g_m_sc_get_random_clip && g_m_am_play_nonloop &&
            g_f_am_audio_sources && g_f_am_mixer_groups && g_env.runtime_invoke) {
            void* as_arr = get_ref_field(self, g_f_am_audio_sources);
            void* mg_arr = get_ref_field(self, g_f_am_mixer_groups);
            if (as_arr && mg_arr) {
                uintptr_t as_len = *(const uintptr_t*)((const uint8_t*)as_arr + 0x18);
                uintptr_t mg_len = *(const uintptr_t*)((const uint8_t*)mg_arr + 0x18);
                if (as_len > 5 && mg_len > 5) {
                    void* src = ((void* const*)((const uint8_t*)as_arr + 0x20))[5];
                    void* grp = ((void* const*)((const uint8_t*)mg_arr + 0x20))[5];
                    void* ga[1] = { &clip_id };
                    void* ge = NULL;
                    void* clip = g_env.runtime_invoke(g_m_sc_get_random_clip, cc->sfx_col, ga, &ge);
                    if (!ge && clip && src) {
                        float delay = 0.0f;
                        void* pa[4] = { src, clip, grp, &delay };
                        void* pe = NULL;
                        g_env.runtime_invoke(g_m_am_play_nonloop, self, pa, &pe);
                    }
                }
            }
        }
        return 0; /* VoicePriority.MOVEMENT */
    }
    return g_orig_am_play_voice_char ? g_orig_am_play_voice_char(self, ch, clip_id, mi) : 0;
}

static void hook_am_play_voice_full(void* self, int32_t* cur_prio, int32_t ch, int32_t clip_id, void* audio_src, int32_t play_prio, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        if (cc && cur_prio && audio_src && g_env.runtime_invoke) {
            int is_playing = 0;
            if (!g_m_as_get_playing && g_env.object_get_class && g_env.class_get_method) {
                void* ak = g_env.object_get_class(audio_src);
                if (ak) g_m_as_get_playing = g_env.class_get_method(ak, "get_isPlaying", 0);
            }
            if (g_m_as_get_playing) {
                void* pe = NULL;
                void* pb = g_env.runtime_invoke(g_m_as_get_playing, audio_src, NULL, &pe);
                if (!pe && pb) is_playing = *(const uint8_t*)((const uint8_t*)pb + 0x10) ? 1 : 0;
            }
            if (play_prio <= *cur_prio && is_playing) return;
            if (cc->sfx_col && g_m_sc_get_random_clip && g_m_am_play_nonloop && g_f_am_mixer_groups) {
                void* mg_arr = get_ref_field(self, g_f_am_mixer_groups);
                if (mg_arr) {
                    uintptr_t mg_len = *(const uintptr_t*)((const uint8_t*)mg_arr + 0x18);
                    if (mg_len > 5) {
                        void* grp = ((void* const*)((const uint8_t*)mg_arr + 0x20))[5];
                        void* ga[1] = { &clip_id };
                        void* ge = NULL;
                        void* clip = g_env.runtime_invoke(g_m_sc_get_random_clip, cc->sfx_col, ga, &ge);
                        if (!ge && clip) {
                            float delay = 0.0f;
                            void* pa[4] = { audio_src, clip, grp, &delay };
                            void* pe = NULL;
                            g_env.runtime_invoke(g_m_am_play_nonloop, self, pa, &pe);
                            *cur_prio = play_prio;
                        }
                    }
                }
            }
        }
        return;
    }
    if (g_orig_am_play_voice_full) g_orig_am_play_voice_full(self, cur_prio, ch, clip_id, audio_src, play_prio, mi);
}

/* ---------- 14-15. SfxLibrary hooks ---------- */
static void hook_sl_init(void* self, const void* mi) {
    if (g_orig_sl_init) g_orig_sl_init(self, mi);
    cache_sfx_lib(self);
    if (!self || !g_f_sl_dict || !g_env.runtime_invoke) return;
    void* dict = get_ref_field(self, g_f_sl_dict);
    if (!dict) return;
    if (!g_m_dict_add && g_env.object_get_class && g_env.class_get_method) {
        void* dk = g_env.object_get_class(dict);
        if (dk) {
            g_m_dict_contains = g_env.class_get_method(dk, "ContainsKey", 1);
            g_m_dict_add = g_env.class_get_method(dk, "Add", 2);
        }
    }
    if (!g_m_dict_add) return;
    for (int i = 0, total = cb_db_count(); i < total; i++) {
        const CbCharacter* cc = cb_db_get_by_index(i);
        if (!cc || !cc->active || cc->sfx_id <= 0 || !cc->sfx_col) continue;
        if (g_env.is_unity_alive && !g_env.is_unity_alive(cc->sfx_col)) continue;
        int32_t sid = cc->sfx_id;
        int exists = 0;
        if (g_m_dict_contains) {
            void* ca[1] = { &sid }; void* ce = NULL;
            void* cb = g_env.runtime_invoke(g_m_dict_contains, dict, ca, &ce);
            if (!ce && cb) exists = *(const uint8_t*)((const uint8_t*)cb + 0x10) ? 1 : 0;
        }
        if (!exists) {
            void* aa[2] = { &sid, cc->sfx_col }; void* ae = NULL;
            g_env.runtime_invoke(g_m_dict_add, dict, aa, &ae);
        }
    }
}

static void* hook_sl_get_col(void* self, int32_t sfx_id, const void* mi) {
    cache_sfx_lib(self);
    if (sfx_id >= 10000) {
        const CbCharacter* cc = cb_db_get_by_sfx_id(sfx_id);
        if (cc && cc->sfx_col && (!g_env.is_unity_alive || g_env.is_unity_alive(cc->sfx_col))) {
            return cc->sfx_col;
        }
    }
    return g_orig_sl_get_col ? g_orig_sl_get_col(self, sfx_id, mi) : NULL;
}

/* ---------- 16-18. CharacterSelect & CharacterSelectUI ---------- */
static void hook_cs_populate(void* self, void* player, const void* mi) {
    if (self) __atomic_store_n(&g_active_cs_obj, self, __ATOMIC_RELAXED);
    if (g_orig_cs_populate) g_orig_cs_populate(self, player, mi);
    if (!self || !g_f_cs_selectable || !g_env.field_get || !g_env.runtime_invoke) return;
    void* list = get_ref_field(self, g_f_cs_selectable);
    if (!list) return;
    if (!g_m_list_add && g_env.object_get_class && g_env.class_get_method) {
        void* lk = g_env.object_get_class(list);
        if (lk) g_m_list_add = g_env.class_get_method(lk, "Add", 1);
    }
    if (!g_m_list_add) return;
    int32_t pchar = -1;
    if (player && g_env.f_pl_char) g_env.field_get(player, g_env.f_pl_char, &pchar);
    int32_t max_c = cb_db_characters_max();
    int added = 0, skipped_unloaded = 0;
    for (int i = 0, total = cb_db_count(); i < total; i++) {
        const CbCharacter* cc = cb_db_get_by_index(i);
        if (!cc || !cc->active || cc->char_id <= max_c || !cc->cypher_enabled || cc->char_id == pchar) continue;
        if (!cc->loaded) { skipped_unloaded++; continue; }
        if (!cc->prefab_go || (g_env.is_unity_alive && !g_env.is_unity_alive(cc->prefab_go))) {
            skipped_unloaded++;
            if (g_env.log_fn) g_env.log_fn("VISUAL_WARN", "CYPHER populate dead_prefab ch=%d p=%p", cc->char_id, cc->prefab_go);
            continue;
        }
        int32_t val = cc->char_id;
        void* args[1] = { &val };
        void* exc = NULL;
        g_env.runtime_invoke(g_m_list_add, list, args, &exc);
        if (!exc) added++;
    }
    if (g_env.log_fn && (added > 0 || skipped_unloaded > 0)) {
        g_env.log_fn("CB_CYPHER", "populate added=%d skipped_unloaded=%d pchar=%d", added, skipped_unloaded, pchar);
    }
    if (added > 0 && g_m_cs_shuffle) {
        void* args[1] = { list };
        void* exc = NULL;
        g_env.runtime_invoke(g_m_cs_shuffle, self, args, &exc);
    }
}

static void hook_cs_set_player(void* self, int32_t index, const void* mi) {
    if (!self || !g_f_cs_chars_in_circle || !g_f_cs_player || !g_f_csc_char || !g_env.field_get ||
        !g_env.f_pl_char || !g_m_pl_set_char || !g_m_pl_init_visual || !g_m_cs_create_char ||
        !g_env.runtime_invoke) {
        if (g_orig_cs_set_player) g_orig_cs_set_player(self, index, mi);
        return;
    }
    void* arr = get_ref_field(self, g_f_cs_chars_in_circle);
    void* pl = get_ref_field(self, g_f_cs_player);
    if (!arr || !pl) {
        if (g_orig_cs_set_player) g_orig_cs_set_player(self, index, mi);
        return;
    }
    uintptr_t len = *(const uintptr_t*)((const uint8_t*)arr + 0x18);
    if (index < 0 || (uintptr_t)index >= len) {
        if (g_orig_cs_set_player) g_orig_cs_set_player(self, index, mi);
        return;
    }
    void* csc = ((void* const*)((const uint8_t*)arr + 0x20))[index];
    if (!csc || (g_env.is_unity_alive && !g_env.is_unity_alive(csc))) {
        if (g_orig_cs_set_player) g_orig_cs_set_player(self, index, mi);
        return;
    }
    int32_t target_ch = -1;
    g_env.field_get(csc, g_f_csc_char, &target_ch);
    if (target_ch <= cb_db_characters_max()) {
        if (g_orig_cs_set_player) g_orig_cs_set_player(self, index, mi);
        return;
    }
    int32_t old_ch = -1;
    g_env.field_get(pl, g_env.f_pl_char, &old_ch);
    if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "SetPlayerToCharacter idx=%d %d->%d", index, old_ch, target_ch);

    void* e = NULL;
    int32_t zero_outfit = 0;
    void* sc_args[2] = { &target_ch, &zero_outfit };
    g_env.runtime_invoke(g_m_pl_set_char, pl, sc_args, &e);
    e = NULL;
    g_env.runtime_invoke(g_m_pl_init_visual, pl, NULL, &e);

    if (g_f_pl_cv && g_f_cv_bounce_hash && g_m_pl_play_anim) {
        void* pcv = get_ref_field(pl, g_f_pl_cv);
        if (pcv) {
            int32_t bh = 0;
            g_env.field_get(pcv, g_f_cv_bounce_hash, &bh);
            if (bh != 0) {
                uint8_t bfalse = 0, btrue = 1;
                float fzero = 0.0f;
                void* pa[4] = { &bh, &bfalse, &btrue, &fzero };
                e = NULL;
                g_env.runtime_invoke(g_m_pl_play_anim, pl, pa, &e);
            }
        }
    }
    if (g_f_csc_visual && g_m_pl_set_rot_hard && g_m_tf_get_fwd) {
        void* sv = get_ref_field(csc, g_f_csc_visual);
        void* stf = sv ? obj_to_tf(sv) : NULL;
        if (stf) {
            e = NULL;
            void* bfwd = g_env.runtime_invoke(g_m_tf_get_fwd, stf, NULL, &e);
            if (!e && bfwd) {
                CbVec3 fwd = *(const CbVec3*)((const uint8_t*)bfwd + 0x10);
                void* ra[1] = { &fwd };
                e = NULL;
                g_env.runtime_invoke(g_m_pl_set_rot_hard, pl, ra, &e);
            }
        }
    }
    if (g_m_comp_get_go && g_m_uobj_destroy) {
        e = NULL;
        void* go = g_env.runtime_invoke(g_m_comp_get_go, csc, NULL, &e);
        if (!e && go) {
            void* da[1] = { go };
            e = NULL;
            g_env.runtime_invoke(g_m_uobj_destroy, NULL, da, &e);
        }
    }
    int32_t state_bouncing = 1;
    void* ca[3] = { &old_ch, &index, &state_bouncing };
    e = NULL;
    g_env.runtime_invoke(g_m_cs_create_char, self, ca, &e);
}

static int32_t hook_cs_seq_anim(void* self, int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc) ch = cc->loaded ? cc->freestyle_anim : 3;
    else if (ch > cb_db_characters_max()) ch = 3;
    return g_orig_cs_seq_anim ? g_orig_cs_seq_anim(self, ch, mi) : 0;
}

static int cb_list_get_vec3(void* list, int32_t idx, CbVec3* out) {
    if (!list || !out || !g_env.runtime_invoke) return 0;
    if (!g_m_list_vec_get && g_env.object_get_class && g_env.class_get_method) {
        void* lk = g_env.object_get_class(list);
        if (lk) g_m_list_vec_get = g_env.class_get_method(lk, "get_Item", 1);
    }
    if (!g_m_list_vec_get) return 0;
    void* a[1] = { &idx };
    void* exc = NULL;
    void* boxed = g_env.runtime_invoke(g_m_list_vec_get, list, a, &exc);
    if (exc || !boxed) return 0;
    *out = *(const CbVec3*)((const uint8_t*)boxed + 0x10);
    return 1;
}

static int build_cb_custom_csc(void* cs, int32_t ch, int32_t slot, int32_t start_state) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (!cc || !cc->loaded || !cc->prefab_go) return 0;
    if (!cs || !g_f_cs_player || !g_f_cs_chars_in_circle || !g_f_cs_positions || !g_f_cs_directions ||
        !g_f_cs_char_col || !g_f_cs_char_trig || !g_f_cs_swap_seq ||
        !g_m_csc_init || !g_m_csc_set_state || !g_env.t_csc || !g_env.m_go_add_comp ||
        !g_env.m_tf_set_pos || !g_env.m_tf_set_rot || !g_env.m_tf_get_pos || !g_env.m_tf_set_parent ||
        !g_env.m_quat_look_rot || !g_env.m_uobj_inst1 || !g_env.f_pl_anim_ctrl || !g_env.runtime_invoke) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR missing syms for custom csc");
        return 0;
    }
    void* arr = get_ref_field(cs, g_f_cs_chars_in_circle);
    void* pl = get_ref_field(cs, g_f_cs_player);
    void* pos_list = get_ref_field(cs, g_f_cs_positions);
    void* dir_list = get_ref_field(cs, g_f_cs_directions);
    void* cs_tf = g_f_cs_tf ? get_ref_field(cs, g_f_cs_tf) : NULL;
    if (!cs_tf && g_m_comp_get_tf) {
        void* te = NULL;
        void* tf = g_env.runtime_invoke(g_m_comp_get_tf, cs, NULL, &te);
        if (!te && tf && (!g_env.is_unity_alive || g_env.is_unity_alive(tf))) cs_tf = tf;
    }
    void* char_col = get_ref_field(cs, g_f_cs_char_col);
    void* char_trig = get_ref_field(cs, g_f_cs_char_trig);
    void* swap_seq = get_ref_field(cs, g_f_cs_swap_seq);
    if (!arr || !pl || !pos_list || !dir_list || !cs_tf || !swap_seq) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR null cs refs arr=%p pl=%p tf=%p seq=%p", arr, pl, cs_tf, swap_seq);
        return 0;
    }
    uintptr_t alen = *(const uintptr_t*)((const uint8_t*)arr + 0x18);
    if (slot < 0 || (uintptr_t)slot >= alen) return 0;
    CbVec3 cpos = {0, 0, 0}, cdir = {0, 0, 1}, cs_pos = {0, 0, 0};
    if (!cb_list_get_vec3(pos_list, slot, &cpos) || !cb_list_get_vec3(dir_list, slot, &cdir)) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR get_Item slot=%d failed", slot);
        return 0;
    }
    void* exc = NULL;
    void* b_csp = g_env.runtime_invoke(g_env.m_tf_get_pos, cs_tf, NULL, &exc);
    if (!exc && b_csp) cs_pos = *(const CbVec3*)((const uint8_t*)b_csp + 0x10);
    void* anim_ctrl = get_ref_field(pl, g_env.f_pl_anim_ctrl);
    float ground_limit = 45.0f;
    if (g_env.f_pl_motor && g_env.class_get_field && g_env.object_get_class && g_env.field_get) {
        void* motor = get_ref_field(pl, g_env.f_pl_motor);
        if (motor) {
            if (!g_f_pl_motor_gd) {
                void* mk = g_env.object_get_class(motor);
                if (mk) g_f_pl_motor_gd = g_env.class_get_field(mk, "groundDetection");
            }
            void* gd = g_f_pl_motor_gd ? get_ref_field(motor, g_f_pl_motor_gd) : NULL;
            if (gd) {
                if (!g_f_gd_ground_limit) {
                    void* gk = g_env.object_get_class(gd);
                    if (gk) g_f_gd_ground_limit = g_env.class_get_field(gk, "groundLimit");
                }
                if (g_f_gd_ground_limit) g_env.field_get(gd, g_f_gd_ground_limit, &ground_limit);
            }
        }
    }
    void* new_cv = build_cb_custom_visual(ch, cc, anim_ctrl, 1, ground_limit);
    if (!new_cv) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR build_cb_custom_visual NULL ch=%d", ch);
        return 0;
    }
    void* cv_go = g_m_comp_get_go ? g_env.runtime_invoke(g_m_comp_get_go, new_cv, NULL, &exc) : NULL;
    if (exc || !cv_go) return 0;
    void* aca[1] = { g_env.t_csc };
    exc = NULL;
    void* csc = g_env.runtime_invoke(g_env.m_go_add_comp, cv_go, aca, &exc);
    if (exc || !csc) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR AddComponent<CSC> exc=%p", exc);
        if (g_m_uobj_destroy) { void* da[1] = { cv_go }; void* de = NULL; g_env.runtime_invoke(g_m_uobj_destroy, NULL, da, &de); }
        return 0;
    }
    ((void**)((uint8_t*)arr + 0x20))[slot] = csc;
    void* csc_tf = NULL;
    if (g_m_comp_get_tf) {
        void* te = NULL;
        void* tf = g_env.runtime_invoke(g_m_comp_get_tf, csc, NULL, &te);
        if (!te && tf && (!g_env.is_unity_alive || g_env.is_unity_alive(tf))) csc_tf = tf;
    }
    if (g_env.log_fn) {
        g_env.log_fn("CB_CYPHER", "stage csc=%p cv=%p csc_tf=%p cs_tf=%p", csc, new_cv, csc_tf, cs_tf);
    }
    if (csc_tf) {
        void* pa[1] = { &cpos }; exc = NULL; g_env.runtime_invoke(g_env.m_tf_set_pos, csc_tf, pa, &exc);
        CbVec3 ndir = { -cdir.x, -cdir.y, -cdir.z };
        void* la[1] = { &ndir }; exc = NULL;
        void* bq = g_env.runtime_invoke(g_env.m_quat_look_rot, NULL, la, &exc);
        if (!exc && bq) {
            float rot4[4];
            memcpy(rot4, (const uint8_t*)bq + 0x10, sizeof(rot4));
            void* ra[1] = { rot4 }; exc = NULL; g_env.runtime_invoke(g_env.m_tf_set_rot, csc_tf, ra, &exc);
        }
        uint8_t wp_stays = 1;
        void* spa[2] = { cs_tf, &wp_stays }; exc = NULL; g_env.runtime_invoke(g_env.m_tf_set_parent, csc_tf, spa, &exc);
    }
    void* director = NULL;
    void* ia[1] = { swap_seq }; exc = NULL;
    void* seq_go = g_env.runtime_invoke(g_env.m_uobj_inst1, NULL, ia, &exc);
    if (!exc && seq_go) {
        void* seq_tf = NULL;
        if (g_env.m_go_get_tf && (!g_env.object_get_class || !g_env.k_gameobject || g_env.object_get_class(seq_go) == g_env.k_gameobject)) {
            void* se = NULL;
            void* tf = g_env.runtime_invoke(g_env.m_go_get_tf, seq_go, NULL, &se);
            if (!se && tf && (!g_env.is_unity_alive || g_env.is_unity_alive(tf))) seq_tf = tf;
        }
        if (!seq_tf) seq_tf = obj_to_tf(seq_go);
        if (seq_tf && csc_tf) {
            uint8_t wp_stays = 0; void* spa[2] = { csc_tf, &wp_stays }; exc = NULL;
            g_env.runtime_invoke(g_env.m_tf_set_parent, seq_tf, spa, &exc);
        }
        if (g_env.t_playable_dir && g_env.m_go_get_comp) {
            void* ga[1] = { g_env.t_playable_dir }; exc = NULL;
            void* pd = g_env.runtime_invoke(g_env.m_go_get_comp, seq_go, ga, &exc);
            if (!exc && pd) director = pd;
        }
    }
    void* init_a[6] = { cs, &ch, char_col, char_trig, &cs_pos, director };
    exc = NULL;
    g_env.runtime_invoke(g_m_csc_init, csc, init_a, &exc);
    if (exc) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "ERR csc.Init threw exc=%p ch=%d pd=%p", exc, ch, director);
        ((void**)((uint8_t*)arr + 0x20))[slot] = NULL;
        if (g_m_uobj_destroy) { void* da[1] = { cv_go }; void* de = NULL; g_env.runtime_invoke(g_m_uobj_destroy, NULL, da, &de); }
        return 0;
    }
    void* st_a[1] = { &start_state };
    exc = NULL;
    g_env.runtime_invoke(g_m_csc_set_state, csc, st_a, &exc);
    if (exc) {
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "WARN csc.SetState threw exc=%p ch=%d", exc, ch);
    }
    if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "custom csc OK ch=%d slot=%d csc=%p cv=%p pd=%p", ch, slot, csc, new_cv, director);
    return 1;
}

static void hook_cs_create_char(void* self, int32_t ch, int32_t num_in_circle, int32_t start_state, const void* mi) {
    int is_custom = (ch > cb_db_characters_max());
    if (is_custom) {
        if (build_cb_custom_csc(self, ch, num_in_circle, start_state)) {
            return;
        }
        if (g_env.log_fn) g_env.log_fn("CB_CYPHER", "fallback3 ch=%d slot=%d", ch, num_in_circle);
        if (g_orig_cs_create_char) g_orig_cs_create_char(self, 3, num_in_circle, start_state, mi);
        if (g_f_cs_chars_in_circle && g_f_csc_char && g_env.field_set) {
            void* arr = get_ref_field(self, g_f_cs_chars_in_circle);
            if (arr) {
                uintptr_t len = *(const uintptr_t*)((const uint8_t*)arr + 0x18);
                if (num_in_circle >= 0 && (uintptr_t)num_in_circle < len) {
                    void* csc = ((void* const*)((const uint8_t*)arr + 0x20))[num_in_circle];
                    if (csc) g_env.field_set(csc, g_f_csc_char, &ch);
                }
            }
        }
        return;
    }
    if (g_orig_cs_create_char) g_orig_cs_create_char(self, ch, num_in_circle, start_state, mi);
    if (g_env.log_fn && g_f_cs_chars_in_circle && g_env.m_tf_get_pos && g_f_csc_visual && g_env.runtime_invoke) {
        void* arr = get_ref_field(self, g_f_cs_chars_in_circle);
        if (arr) {
            uintptr_t len = *(const uintptr_t*)((const uint8_t*)arr + 0x18);
            void* const* items = (void* const*)((const uint8_t*)arr + 0x20);
            CbVec3 pos[16]; int ids[16]; int cnt = 0;
            for (uintptr_t i = 0; i < len && i < 16; i++) {
                void* ci = items[i];
                if (!ci || (g_env.is_unity_alive && !g_env.is_unity_alive(ci))) continue;
                void* cv = get_ref_field(ci, g_f_csc_visual);
                void* tf = cv ? obj_to_tf(cv) : NULL;
                if (!tf) continue;
                void* pe = NULL; void* bp = g_env.runtime_invoke(g_env.m_tf_get_pos, tf, NULL, &pe);
                if (pe || !bp) continue;
                pos[cnt] = *(const CbVec3*)((const uint8_t*)bp + 0x10);
                ids[cnt] = (int)i;
                cnt++;
            }
            for (int a = 0; a < cnt; a++) {
                for (int b = a + 1; b < cnt; b++) {
                    float dx = pos[a].x - pos[b].x, dz = pos[a].z - pos[b].z;
                    float d2 = dx * dx + dz * dz;
                    if (d2 < 0.35f * 0.35f) {
                        g_env.log_fn("VISUAL_WARN", "CYPHER overlap slot=%d slot=%d dist_sq=%.3f", ids[a], ids[b], d2);
                    }
                }
            }
        }
    }
}

static void* hook_ssd_get_progress(void* self, int32_t ch, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        int32_t fb = (cc && cc->bound_vanilla >= 0 && cc->bound_vanilla <= cb_db_characters_max()) ? cc->bound_vanilla : 3;
        return g_orig_ssd_get_progress ? g_orig_ssd_get_progress(self, fb, mi) : NULL;
    }
    return g_orig_ssd_get_progress ? g_orig_ssd_get_progress(self, ch, mi) : NULL;
}

static void hook_csui_set_info(void* self, int32_t ch, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        if (cc && self) {
            if (g_f_csui_name) {
                void* nm_tmp = get_ref_field(self, g_f_csui_name);
                if (nm_tmp && cc->name[0]) tmp_set_text_str(nm_tmp, cc->name);
            }
            if (g_f_csui_outfits) {
                void* of_tmp = get_ref_field(self, g_f_csui_outfits);
                if (of_tmp) {
                    char buf[16];
                    int oc = (cc->outfit_count > 0 && cc->outfit_count <= CB_MAX_OUTFITS) ? cc->outfit_count : 4;
                    snprintf(buf, sizeof(buf), "%d/4", oc);
                    tmp_set_text_str(of_tmp, buf);
                }
            }
            if (g_m_csui_set_ms && g_env.runtime_invoke && cc->move_style >= 0 && cc->move_style <= 4) {
                int32_t ms = cc->move_style;
                void* ma[1] = { &ms }; void* me = NULL;
                g_env.runtime_invoke(g_m_csui_set_ms, self, ma, &me);
            }
            return;
        }
    }
    if (g_orig_csui_set_info) g_orig_csui_set_info(self, ch, mi);
}

/* ---------- 19-21. OutfitSwitchMenu ---------- */
static void sync_osm_char(void* self) {
    if (self && g_f_osm_player && g_env.f_pl_char && g_env.field_get) {
        void* pl = get_ref_field(self, g_f_osm_player);
        if (pl) {
            int32_t pch = -1;
            g_env.field_get(pl, g_env.f_pl_char, &pch);
            cb_db_set_selected_outfit_char(pch);
        }
    }
}

static void hook_osm_activate(void* self, const void* mi) {
    sync_osm_char(self);
    if (g_orig_osm_activate) g_orig_osm_activate(self, mi);
}

static void hook_osm_btn_sel(void* self, void* btn, int32_t skin_idx, const void* mi) {
    sync_osm_char(self);
    if (g_orig_osm_btn_sel) g_orig_osm_btn_sel(self, btn, skin_idx, mi);
}

static void hook_osm_btn_clk(void* self, void* btn, int32_t skin_idx, const void* mi) {
    sync_osm_char(self);
    if (g_orig_osm_btn_clk) g_orig_osm_btn_clk(self, btn, skin_idx, mi);
}

/* ---------- Helpers ---------- */
static void probe_class_methods(void* klass, const char* tag, int only_text_related) {
    if (!klass || !g_env.class_get_methods || !g_env.method_get_name || !g_env.method_get_param_count || !g_env.log_fn) return;
    void* iter = NULL; void* m = NULL;
    char line[240]; line[0] = '\0';
    int part = 0;
    while ((m = g_env.class_get_methods(klass, &iter)) != NULL && part < 6) {
        const char* mn = g_env.method_get_name(m);
        if (!mn) continue;
        if (only_text_related &&
            !strstr(mn, "Skin") && !strstr(mn, "Outfit") && !strstr(mn, "Text") &&
            !strstr(mn, "Name") && !strstr(mn, "Local") && !strstr(mn, "Label")) {
            continue;
        }
        uint32_t pc = g_env.method_get_param_count(m);
        int st = is_method_static(m);
        char item[64];
        snprintf(item, sizeof(item), "%s/%u(%c)", mn, (unsigned)pc, st == 1 ? 'S' : (st == 0 ? 'I' : '?'));
        size_t l = strlen(line), il = strlen(item);
        if (l > 0 && l + il + 2 >= sizeof(line)) {
            g_env.log_fn("CB_PROBE", "%s[%d]: %s", tag, part++, line);
            line[0] = '\0';
            l = 0;
        }
        if (l + il + 2 < sizeof(line)) {
            if (l > 0) { line[l++] = ','; line[l] = '\0'; }
            memcpy(line + l, item, il + 1);
        }
    }
    if (line[0] && part < 6) g_env.log_fn("CB_PROBE", "%s[%d]: %s", tag, part, line);
}
static void try_hook_mi(void* mi, const char* cls_name, const char* meth_name, int argc, void* detour, void** orig, int expect_static) {
    g_hooks_total++;
    if (!mi) {
        if (g_env.log_fn) g_env.log_fn("CB_HOOK", "SKIP %s::%s/%d (not found)", cls_name, meth_name, argc);
        return;
    }
    if (expect_static >= 0) {
        int st = is_method_static(mi);
        if (st >= 0 && st != expect_static) {
            if (g_env.log_fn) g_env.log_fn("CB_HOOK", "SKIP %s::%s/%d (static=%d expected=%d)", cls_name, meth_name, argc, st, expect_static);
            return;
        }
    }
    char tag[80];
    snprintf(tag, sizeof(tag), "%s::%s/%d", cls_name, meth_name, argc);
    if (a64_hook_il2cpp_method(mi, detour, orig, tag) == 0) g_hooks_ok++;
}

static void try_hook(void* klass, const char* cls_name, const char* meth_name, int argc, void* detour, void** orig, int expect_static) {
    void* mi = (klass && g_env.class_get_method) ? g_env.class_get_method(klass, meth_name, argc) : NULL;
    try_hook_mi(mi, cls_name, meth_name, argc, detour, orig, expect_static);
}

int cb_hooks_installed_count(void) { return g_hooks_ok; }
int cb_hooks_total_count(void) { return g_hooks_total; }

int cb_hooks_install(const CbHookEnv* env) {
    if (g_hooks_done) return g_hooks_ok;
    if (!env || !env->csharp_img || !env->class_from_name || !env->class_get_method) return 0;
    g_env = *env;
    g_hooks_done = 1;
    g_hooks_ok = 0;
    g_hooks_total = 0;

    /* Read Characters.MAX from IL2CPP metadata */
    void* k_chars = g_env.class_from_name(g_env.csharp_img, "Reptile", "Characters");
    if (k_chars && g_env.class_get_field && g_env.field_static_get) {
        void* f_max = g_env.class_get_field(k_chars, "MAX");
        if (f_max) {
            int32_t mv = 26;
            g_env.field_static_get(f_max, &mv);
            if (mv > 0 && mv < 1000) cb_db_init(mv);
            if (g_env.log_fn) g_env.log_fn("CB_HOOK", "Characters.MAX=%d", mv);
        }
    }

    /* Resolve PlayerMoveStyleProps & MoveStylePropMode */
    void* k_msp = g_env.class_from_name(g_env.csharp_img, "Reptile", "PlayerMoveStyleProps");
    if (k_msp && g_env.class_get_field) {
        g_f_msp_skate_l = g_env.class_get_field(k_msp, "skateL");
        g_f_msp_skate_r = g_env.class_get_field(k_msp, "skateR");
    }
    void* k_mode = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterVisual/MoveStylePropMode");
    if (!k_mode) k_mode = g_env.class_from_name(g_env.csharp_img, "Reptile", "MoveStylePropMode");
    if (k_mode && g_env.class_get_field && g_env.field_static_get) {
        void* f_act = g_env.class_get_field(k_mode, "ACTIVE");
        if (f_act) { int32_t av = 1; g_env.field_static_get(f_act, &av); g_mode_active_val = av; }
    }

    /* Cache Unity/Reptile helpers */
    void* k_pl = g_env.class_from_name(g_env.csharp_img, "Reptile", "Player");
    if (k_pl) {
        if (g_env.class_get_field) {
            g_f_pl_cv = g_env.class_get_field(k_pl, "characterVisual");
            g_f_pl_ui = g_env.class_get_field(k_pl, "ui");
        }
        g_m_pl_set_char = g_env.class_get_method(k_pl, "SetCharacter", 2);
        g_m_pl_init_visual = g_env.class_get_method(k_pl, "InitVisual", 0);
        g_m_pl_play_anim = g_env.class_get_method(k_pl, "PlayAnim", 4);
        g_m_pl_set_rot_hard = g_env.class_get_method(k_pl, "SetRotHard", 1);
    }
    void* k_ui = g_env.class_from_name(g_env.csharp_img, "Reptile", "GameplayUI");
    if (k_ui && g_env.class_get_field) g_f_ui_graf_title = g_env.class_get_field(k_ui, "graffitiTitle");

    g_m_comp_get_go = g_env.m_comp_get_go;
    g_m_comp_get_tf = g_env.m_comp_get_tf;
    g_m_tf_get_fwd = g_env.m_tf_get_fwd;
    g_m_uobj_destroy = g_env.m_uobj_destroy1;

    /* 1-4: CharacterVisual */
    void* k_cv = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterVisual");
    if (k_cv) {
        if (g_env.class_get_field) g_f_cv_bounce_hash = g_env.class_get_field(k_cv, "bounceAnimHash");
        try_hook(k_cv, "CharacterVisual", "Init", 4, (void*)hook_cv_init, (void**)&g_orig_cv_init, 0);
        try_hook(k_cv, "CharacterVisual", "SetInlineSkatesPropsMode", 1, (void*)hook_cv_set_skates, (void**)&g_orig_cv_set_skates, 0);
        try_hook(k_cv, "CharacterVisual", "GetCharacterFreestyleAnim", 1, (void*)hook_cv_freestyle, (void**)&g_orig_cv_freestyle, 1);
        try_hook(k_cv, "CharacterVisual", "GetCharacterBounceAnim", 1, (void*)hook_cv_bounce, (void**)&g_orig_cv_bounce, 1);
    }

    /* 4b-4c: CharacterConstructor (instance methods!) */
    void* k_cc = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterConstructor");
    if (k_cc) {
        try_hook(k_cc, "CharacterConstructor", "GetCharacterVisual", 1, (void*)hook_cc_get_visual, (void**)&g_orig_cc_get_visual, 0);
        try_hook(k_cc, "CharacterConstructor", "CreateNewCharacterVisual", 4, (void*)hook_cc_create_visual, (void**)&g_orig_cc_create_visual, 0);
    }

    /* 5: CharacterLoader */
    void* k_cl = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterLoader");
    if (k_cl) {
        try_hook(k_cl, "CharacterLoader", "GetCharacterFbx", 1, (void*)hook_cl_get_fbx, (void**)&g_orig_cl_get_fbx, 0);
    }

    /* 6-8: TextMeshProGameTextLocalizer (both GetCharacterName overloads + GetSkinText probe) */
    void* k_loc = g_env.class_from_name(g_env.csharp_img, "Reptile", "TextMeshProGameTextLocalizer");
    if (k_loc) {
        int hooked_cn = 0, hooked_skin = 0;
        if (g_env.class_get_methods && g_env.method_get_name && g_env.method_get_param_count) {
            void* iter = NULL; void* m = NULL;
            char skin_candidates[256]; skin_candidates[0] = '\0';
            while ((m = g_env.class_get_methods(k_loc, &iter)) != NULL) {
                const char* mn = g_env.method_get_name(m);
                if (!mn) continue;
                uint32_t pc = g_env.method_get_param_count(m);
                if (strcmp(mn, "GetCharacterName") == 0 && pc == 1) {
                    int st = is_method_static(m);
                    if (st == 1 && hooked_cn == 0) {
                        try_hook_mi(m, "TextLocalizer", "GetCharacterName", 1, (void*)hook_get_char_name_s0, (void**)&g_orig_get_char_name_s0, 1);
                        hooked_cn++;
                    } else if (st == 1 && hooked_cn == 1) {
                        try_hook_mi(m, "TextLocalizer", "GetCharacterName", 1, (void*)hook_get_char_name_s1, (void**)&g_orig_get_char_name_s1, 1);
                        hooked_cn++;
                    } else if (st == 0 && !g_orig_get_char_name_i) {
                        try_hook_mi(m, "TextLocalizer", "GetCharacterName", 1, (void*)hook_get_char_name_i, (void**)&g_orig_get_char_name_i, 0);
                        hooked_cn++;
                    }
                } else if ((strcmp(mn, "GetSkinText") == 0 || strcmp(mn, "GetSkinName") == 0) && !hooked_skin) {
                    int st = is_method_static(m);
                    if (pc == 1 && st == 1) { try_hook_mi(m, "TextLocalizer", mn, 1, (void*)hook_get_skin_text_s, (void**)&g_orig_get_skin_text_s, 1); hooked_skin = 1; }
                    else if (pc == 1 && st == 0) { try_hook_mi(m, "TextLocalizer", mn, 1, (void*)hook_get_skin_text_i, (void**)&g_orig_get_skin_text_i, 0); hooked_skin = 1; }
                    else if (pc == 2 && st == 1) { try_hook_mi(m, "TextLocalizer", mn, 2, (void*)hook_get_skin_text_s2, (void**)&g_orig_get_skin_text_s2, 1); hooked_skin = 1; }
                    else if (pc == 2 && st == 0) { try_hook_mi(m, "TextLocalizer", mn, 2, (void*)hook_get_skin_text_i2, (void**)&g_orig_get_skin_text_i2, 0); hooked_skin = 1; }
                } else if ((strstr(mn, "Skin") || strstr(mn, "Outfit")) && strlen(skin_candidates) < 200) {
                    size_t l = strlen(skin_candidates);
                    snprintf(skin_candidates + l, sizeof(skin_candidates) - l, "%s%s/%u", l ? "," : "", mn, (unsigned)pc);
                }
            }
            if (!hooked_skin && g_env.log_fn) {
                g_env.log_fn("CB_HOOK", "SKIP TextLocalizer::GetSkinText (not found; skin_methods=[%s])", skin_candidates);
                probe_class_methods(k_loc, "TextLocalizer", 0);
                void* k_ig = g_env.class_from_name(g_env.csharp_img, "Reptile", "IGameTextLocalizer");
                if (k_ig) probe_class_methods(k_ig, "IGameTextLocalizer", 1);
            }
        } else {
            try_hook(k_loc, "TextLocalizer", "GetCharacterName", 1, (void*)hook_get_char_name_s0, (void**)&g_orig_get_char_name_s0, -1);
            try_hook(k_loc, "TextLocalizer", "GetSkinText", 1, (void*)hook_get_skin_text_s, (void**)&g_orig_get_skin_text_s, -1);
        }
    }

    /* 9-11: Graffiti */
    void* k_gai = g_env.class_from_name(g_env.csharp_img, "Reptile", "GraffitiArtInfo");
    if (k_gai) {
        g_m_gai_find_char = g_env.class_get_method(k_gai, "FindByCharacter", 1);
        try_hook(k_gai, "GraffitiArtInfo", "FindByCharacter", 1, (void*)hook_gai_find_char, (void**)&g_orig_gai_find_char, 0);
        try_hook(k_gai, "GraffitiArtInfo", "FindByTitle", 1, (void*)hook_gai_find_title, (void**)&g_orig_gai_find_title, 0);
    }
    void* k_gg = g_env.class_from_name(g_env.csharp_img, "Reptile", "GraffitiGame");
    if (k_gg && g_env.class_get_field) {
        g_f_gg_player = g_env.class_get_field(k_gg, "player");
        g_f_gg_graf_art = g_env.class_get_field(k_gg, "grafArt");
        g_f_gg_gai = g_env.class_get_field(k_gg, "graffitiArtInfo");
        void* k_ggs = g_env.class_from_name(g_env.csharp_img, "Reptile", "GraffitiGame/GraffitiGameState");
        if (k_ggs && g_env.field_static_get) {
            void* f_sp = g_env.class_get_field(k_ggs, "SHOW_PIECE");
            if (f_sp) { int32_t sv = -1; g_env.field_static_get(f_sp, &sv); g_gg_state_show_piece = sv; }
        }
        try_hook(k_gg, "GraffitiGame", "SetStateVisual", 1, (void*)hook_gg_set_state_visual, (void**)&g_orig_gg_set_state_visual, 0);
    }

    /* 12-14: AudioManager (GetCharacterVoiceSfxCollection + PlayVoice 2-arg & 5-arg) */
    void* k_am = g_env.class_from_name(g_env.csharp_img, "Reptile", "AudioManager");
    if (k_am) {
        if (g_env.class_get_field) {
            g_f_am_audio_sources = g_env.class_get_field(k_am, "audioSources");
            g_f_am_mixer_groups = g_env.class_get_field(k_am, "mixerGroups");
        }
        g_m_am_play_nonloop = g_env.class_get_method(k_am, "PlayNonloopingSfx", 4);
        try_hook(k_am, "AudioManager", "GetCharacterVoiceSfxCollection", 1, (void*)hook_am_get_voice_col, (void**)&g_orig_am_get_voice_col, 0);
        try_hook(k_am, "AudioManager", "PlayVoice", 2, (void*)hook_am_play_voice_char, (void**)&g_orig_am_play_voice_char, 0);
        try_hook(k_am, "AudioManager", "PlayVoice", 5, (void*)hook_am_play_voice_full, (void**)&g_orig_am_play_voice_full, 0);
    }
    void* k_sc = g_env.class_from_name(g_env.csharp_img, "Reptile", "SfxCollection");
    if (k_sc) g_m_sc_get_random_clip = g_env.class_get_method(k_sc, "GetRandomAudioClipById", 1);

    /* 15-16: SfxLibrary */
    void* k_sl = g_env.class_from_name(g_env.csharp_img, "Reptile", "SfxLibrary");
    if (k_sl) {
        if (g_env.class_get_field) g_f_sl_dict = g_env.class_get_field(k_sl, "sfxCollectionIDDictionary");
        try_hook(k_sl, "SfxLibrary", "Init", 0, (void*)hook_sl_init, (void**)&g_orig_sl_init, 0);
        try_hook(k_sl, "SfxLibrary", "GetSfxCollectionById", 1, (void*)hook_sl_get_col, (void**)&g_orig_sl_get_col, 0);
    }

    /* 16b: OutfitSwappableCharacter::SetMaterialAndOutfit guard */
    void* k_osc = g_env.class_from_name(g_env.csharp_img, "Reptile", "OutfitSwappableCharacter");
    if (k_osc) {
        if (g_env.class_get_field) g_f_osc_char = g_env.class_get_field(k_osc, "character");
        try_hook(k_osc, "OutfitSwappableCharacter", "SetMaterialAndOutfit", 2, (void*)hook_osc_set_mat, (void**)&g_orig_osc_set_mat, 0);
        if (!g_orig_osc_set_mat) {
            if (g_env.class_get_methods && g_env.method_get_name && g_env.log_fn) {
                void* it = NULL; void* m = NULL; char mbuf[256]; int pos = 0; mbuf[0] = '\0';
                while ((m = g_env.class_get_methods(k_osc, &it)) != NULL && pos < 210) {
                    const char* mn = g_env.method_get_name(m);
                    if (mn && (strstr(mn, "Outfit") || strstr(mn, "Mat") || strstr(mn, "Skin"))) {
                        uint32_t pc = g_env.method_get_param_count ? g_env.method_get_param_count(m) : 99;
                        pos += snprintf(mbuf + pos, sizeof(mbuf) - (size_t)pos, "%s%s/%u", pos ? "," : "", mn, pc);
                    }
                }
                g_env.log_fn("CB_PROBE", "OutfitSwappableCharacter: %s", mbuf[0] ? mbuf : "(none)");
            }
        }
    }

    /* 17-20: CharacterSelect & CharacterSelectUI */
    void* k_csc = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterSelectCharacter");
    if (k_csc) {
        if (g_env.class_get_field) {
            g_f_csc_char = g_env.class_get_field(k_csc, "character");
            g_f_csc_visual = g_env.class_get_field(k_csc, "visual");
        }
        g_m_csc_init = g_env.class_get_method(k_csc, "Init", 6);
        g_m_csc_set_state = g_env.class_get_method(k_csc, "SetState", 1);
    }
    void* k_cs = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterSelect");
    if (k_cs && g_env.class_get_field) {
        g_f_cs_selectable = g_env.class_get_field(k_cs, "selectableCharacters");
        g_f_cs_chars_in_circle = g_env.class_get_field(k_cs, "charactersInCircle");
        g_f_cs_player = g_env.class_get_field(k_cs, "player");
        g_f_cs_positions = g_env.class_get_field(k_cs, "characterPositions");
        g_f_cs_directions = g_env.class_get_field(k_cs, "characterDirections");
        g_f_cs_tf = g_env.class_get_field(k_cs, "tf");
        g_f_cs_char_col = g_env.class_get_field(k_cs, "charCollision");
        g_f_cs_char_trig = g_env.class_get_field(k_cs, "charTrigger");
        g_f_cs_swap_seq = g_env.class_get_field(k_cs, "swapSequence");
        g_m_cs_shuffle = g_env.class_get_method(k_cs, "Shuffle", 1);
        g_m_cs_create_char = g_env.class_get_method(k_cs, "CreateCharacterSelectCharacter", 3);
        try_hook(k_cs, "CharacterSelect", "PopulateListOfSelectableCharacters", 1, (void*)hook_cs_populate, (void**)&g_orig_cs_populate, 0);
        try_hook(k_cs, "CharacterSelect", "SetPlayerToCharacter", 1, (void*)hook_cs_set_player, (void**)&g_orig_cs_set_player, 0);
        try_hook(k_cs, "CharacterSelect", "GetSelectSequenceAnim", 1, (void*)hook_cs_seq_anim, (void**)&g_orig_cs_seq_anim, 0);
        try_hook(k_cs, "CharacterSelect", "CreateCharacterSelectCharacter", 3, (void*)hook_cs_create_char, (void**)&g_orig_cs_create_char, 0);
    }
    void* k_csui = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterSelectUI");
    if (k_csui) {
        if (g_env.class_get_field) {
            g_f_csui_name = g_env.class_get_field(k_csui, "characterNameLabel");
            g_f_csui_outfits = g_env.class_get_field(k_csui, "characterUnlockedOutfitCountLabel");
        }
        g_m_csui_set_ms = g_env.class_get_method(k_csui, "SetCharacterSelectUIMoveStyle", 1);
        try_hook(k_csui, "CharacterSelectUI", "SetCharacterInformation", 1, (void*)hook_csui_set_info, (void**)&g_orig_csui_set_info, 0);
    }

    /* 21-23: OutfitSwitchMenu */
    void* k_osm = g_env.class_from_name(g_env.csharp_img, "Reptile", "OutfitSwitchMenu");
    if (k_osm) {
        if (g_env.class_get_field) g_f_osm_player = g_env.class_get_field(k_osm, "player");
        try_hook(k_osm, "OutfitSwitchMenu", "Activate", 0, (void*)hook_osm_activate, (void**)&g_orig_osm_activate, 0);
        try_hook(k_osm, "OutfitSwitchMenu", "SkinButtonSelected", 2, (void*)hook_osm_btn_sel, (void**)&g_orig_osm_btn_sel, 0);
        try_hook(k_osm, "OutfitSwitchMenu", "SkinButtonClicked", 2, (void*)hook_osm_btn_clk, (void**)&g_orig_osm_btn_clk, 0);
        probe_class_methods(k_osm, "OutfitSwitchMenu", 1);
    }

    /* 23: SaveSlotData::GetCharacterProgress (protects standalone > MAX slots) */
    void* k_ssd = g_env.class_from_name(g_env.csharp_img, "Reptile", "SaveSlotData");
    if (k_ssd) {
        try_hook(k_ssd, "SaveSlotData", "GetCharacterProgress", 1, (void*)hook_ssd_get_progress, (void**)&g_orig_ssd_get_progress, 0);
    }

    if (g_env.log_fn) {
        g_env.log_fn("CB_HOOK", "installed %d/%d CrewBoom inline hooks (phase=9 mode_active=%d max_char=%d gg_show=%d)",
                     g_hooks_ok, g_hooks_total, g_mode_active_val, cb_db_characters_max(), g_gg_state_show_piece);
    }
    return g_hooks_ok;
}
