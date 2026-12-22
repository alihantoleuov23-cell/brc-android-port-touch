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
static int32_t g_mode_active_val = 2;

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
typedef void* (*fn_gai_find_char)(void*, int32_t, const void*);
typedef void* (*fn_gai_find_title)(void*, void*, const void*);
typedef void (*fn_gg_set_state_visual)(void*, int32_t, const void*);
typedef int32_t (*fn_am_get_voice_col)(void*, int32_t, const void*);
typedef int32_t (*fn_am_play_voice_char)(void*, int32_t, int32_t, const void*);
typedef void (*fn_cs_populate)(void*, void*, const void*);
typedef void (*fn_cs_set_player)(void*, int32_t, const void*);
typedef void (*fn_osm_activate)(void*, const void*);

static fn_cv_init g_orig_cv_init = NULL;
static fn_cv_set_skates g_orig_cv_set_skates = NULL;
static fn_cv_anim_static g_orig_cv_freestyle = NULL, g_orig_cv_bounce = NULL;
static fn_cl_get_fbx g_orig_cl_get_fbx = NULL;
static fn_get_char_name_s g_orig_get_char_name_s = NULL;
static fn_get_char_name_i g_orig_get_char_name_i = NULL;
static fn_get_skin_text_s g_orig_get_skin_text_s = NULL;
static fn_get_skin_text_i g_orig_get_skin_text_i = NULL;
static fn_gai_find_char g_orig_gai_find_char = NULL;
static fn_gai_find_title g_orig_gai_find_title = NULL;
static fn_gg_set_state_visual g_orig_gg_set_state_visual = NULL;
static fn_am_get_voice_col g_orig_am_get_voice_col = NULL;
static fn_am_play_voice_char g_orig_am_play_voice_char = NULL;
static fn_cs_populate g_orig_cs_populate = NULL;
static fn_cs_set_player g_orig_cs_set_player = NULL;
static fn_osm_activate g_orig_osm_activate = NULL;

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
    if (g_env.m_go_get_tf) {
        void* exc = NULL;
        void* tf = g_env.runtime_invoke(g_env.m_go_get_tf, obj, NULL, &exc);
        if (!exc && tf && (!g_env.is_unity_alive || g_env.is_unity_alive(tf))) return tf;
    }
    if (g_m_comp_get_tf) {
        void* exc = NULL;
        void* tf = g_env.runtime_invoke(g_m_comp_get_tf, obj, NULL, &exc);
        if (!exc && tf && (!g_env.is_unity_alive || g_env.is_unity_alive(tf))) return tf;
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
        if (nm[0] && strcasecmp(nm, target) == 0) return ctf;
    }
    return NULL;
}

static void copy_local_trs(void* src_tf, void* dst_tf) {
    if (!src_tf || !dst_tf || !g_env.runtime_invoke) return;
    if (g_env.is_unity_alive && (!g_env.is_unity_alive(src_tf) || !g_env.is_unity_alive(dst_tf))) return;
    void* e = NULL;
    if (g_env.m_tf_get_lpos && g_env.m_tf_set_lpos) {
        void* bp = g_env.runtime_invoke(g_env.m_tf_get_lpos, src_tf, NULL, &e);
        if (!e && bp) { CbVec3 lp = *(const CbVec3*)((const uint8_t*)bp + 0x10); void* a[1] = { &lp }; void* e2 = NULL; g_env.runtime_invoke(g_env.m_tf_set_lpos, dst_tf, a, &e2); }
    }
    if (g_env.m_tf_get_lrot && g_env.m_tf_set_lrot) {
        e = NULL;
        void* br = g_env.runtime_invoke(g_env.m_tf_get_lrot, src_tf, NULL, &e);
        if (!e && br) { CbQuat lr = *(const CbQuat*)((const uint8_t*)br + 0x10); void* a[1] = { &lr }; void* e2 = NULL; g_env.runtime_invoke(g_env.m_tf_set_lrot, dst_tf, a, &e2); }
    }
    if (g_env.m_tf_get_lscale && g_env.m_tf_set_lscale) {
        e = NULL;
        void* bs = g_env.runtime_invoke(g_env.m_tf_get_lscale, src_tf, NULL, &e);
        if (!e && bs) { CbVec3 ls = *(const CbVec3*)((const uint8_t*)bs + 0x10); void* a[1] = { &ls }; void* e2 = NULL; g_env.runtime_invoke(g_env.m_tf_set_lscale, dst_tf, a, &e2); }
    }
}

/* ---------- 1. CharacterVisual::Init (BlinkPatch) ---------- */
static void hook_cv_init(void* self, int32_t ch, void* ctrl, uint8_t ik, float gl, const void* mi) {
    if (g_orig_cv_init) g_orig_cv_init(self, ch, ctrl, ik, gl, mi);
    if (!self || !g_env.f_cv_can_blink || !g_env.field_set) return;
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc) { uint8_t nb = cc->loaded ? (uint8_t)(cc->can_blink ? 1 : 0) : 0; g_env.field_set(self, g_env.f_cv_can_blink, &nb); }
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
    if (!ol || !or_) return;
    void* sl = get_ref_field(msp, g_f_msp_skate_l);
    void* sr = get_ref_field(msp, g_f_msp_skate_r);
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
static void* hook_get_char_name_s(int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->name[0] && g_env.string_new) return g_env.string_new(cc->name);
    if (ch > cb_db_characters_max()) return g_env.string_new ? g_env.string_new("Custom") : NULL;
    return g_orig_get_char_name_s ? g_orig_get_char_name_s(ch, mi) : NULL;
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

/* ---------- 8-9. GraffitiArtInfo::FindByCharacter / FindByTitle ---------- */
static void* hook_gai_find_char(void* self, int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->has_graffiti && cc->graf_art && (!g_env.is_unity_alive || g_env.is_unity_alive(cc->graf_art))) {
        return cc->graf_art;
    }
    if (ch > cb_db_characters_max()) ch = 3;
    return g_orig_gai_find_char ? g_orig_gai_find_char(self, ch, mi) : NULL;
}

static void* hook_gai_find_title(void* self, void* title_str, const void* mi) {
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

/* ---------- 10. GraffitiGame::SetStateVisual (title update) ---------- */
static void hook_gg_set_state_visual(void* self, int32_t set_state, const void* mi) {
    if (g_orig_gg_set_state_visual) g_orig_gg_set_state_visual(self, set_state, mi);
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
        void* fa[1] = { &pch };
        void* exc = NULL;
        void* expected = g_env.runtime_invoke(g_m_gai_find_char, gai, fa, &exc);
        if (exc || expected != ga) return;
    }
    void* ui = get_ref_field(pl, g_f_pl_ui);
    void* tmp = ui ? get_ref_field(ui, g_f_ui_graf_title) : NULL;
    if (!tmp) return;
    if (!g_m_tmp_set_text && g_env.object_get_class && g_env.class_get_method) {
        void* tk = g_env.object_get_class(tmp);
        if (tk) g_m_tmp_set_text = g_env.class_get_method(tk, "set_text", 1);
    }
    if (!g_m_tmp_set_text) return;
    char quoted[140];
    snprintf(quoted, sizeof(quoted), "'%s'", cc->graffiti_title);
    void* qs = g_env.string_new(quoted);
    if (!qs) return;
    void* ta[1] = { qs };
    void* te = NULL;
    g_env.runtime_invoke(g_m_tmp_set_text, tmp, ta, &te);
}

/* ---------- 11-12. AudioManager voice hooks ---------- */
static int32_t hook_am_get_voice_col(void* self, int32_t ch, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        return (cc && cc->has_voices && cc->sfx_col) ? cc->sfx_id : 0;
    }
    return g_orig_am_get_voice_col ? g_orig_am_get_voice_col(self, ch, mi) : 0;
}

static int32_t hook_am_play_voice_char(void* self, int32_t ch, int32_t clip_id, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        if (cc && cc->has_voices && cc->sfx_col && self && g_env.runtime_invoke &&
            g_m_sc_get_random_clip && g_m_am_play_nonloop &&
            g_f_am_audio_sources && g_f_am_mixer_groups) {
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

/* ---------- 13. CharacterSelect::PopulateListOfSelectableCharacters ---------- */
static void hook_cs_populate(void* self, void* player, const void* mi) {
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
    int added = 0;
    for (int i = 0, total = cb_db_count(); i < total; i++) {
        const CbCharacter* cc = cb_db_get_by_index(i);
        if (!cc || !cc->active || cc->char_id <= max_c || !cc->cypher_enabled || !cc->loaded || cc->char_id == pchar) continue;
        int32_t val = cc->char_id;
        void* args[1] = { &val };
        void* exc = NULL;
        g_env.runtime_invoke(g_m_list_add, list, args, &exc);
        if (!exc) added++;
    }
    if (added > 0 && g_m_cs_shuffle) {
        void* args[1] = { list };
        void* exc = NULL;
        g_env.runtime_invoke(g_m_cs_shuffle, self, args, &exc);
    }
}

/* ---------- 14. CharacterSelect::SetPlayerToCharacter ---------- */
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
    int32_t state_bouncing = 1; /* CharSelectCharState.BOUNCING */
    void* ca[3] = { &old_ch, &index, &state_bouncing };
    e = NULL;
    g_env.runtime_invoke(g_m_cs_create_char, self, ca, &e);
}

/* ---------- 15. OutfitSwitchMenu::Activate ---------- */
static void hook_osm_activate(void* self, const void* mi) {
    if (self && g_f_osm_player && g_env.f_pl_char && g_env.field_get) {
        void* pl = get_ref_field(self, g_f_osm_player);
        if (pl) {
            int32_t pch = -1;
            g_env.field_get(pl, g_env.f_pl_char, &pch);
            cb_db_set_selected_outfit_char(pch);
        }
    }
    if (g_orig_osm_activate) g_orig_osm_activate(self, mi);
}

/* ---------- Helper ---------- */
static void try_hook(void* klass, const char* cls_name, const char* meth_name, int argc, void* detour, void** orig, int expect_static) {
    g_hooks_total++;
    if (!klass || !g_env.class_get_method) return;
    void* mi = g_env.class_get_method(klass, meth_name, argc);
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
    snprintf(tag, sizeof(tag), "%s::%s", cls_name, meth_name);
    if (a64_hook_il2cpp_method(mi, detour, orig, tag) == 0) g_hooks_ok++;
}

int cb_hooks_installed_count(void) { return g_hooks_ok; }

int cb_hooks_install(const CbHookEnv* env) {
    if (g_hooks_done) return g_hooks_ok;
    if (!env || !env->csharp_img || !env->class_from_name || !env->class_get_method) return 0;
    g_env = *env;
    a64_hook_set_logger(g_env.log_fn);
    g_hooks_done = 1;
    g_hooks_ok = 0;
    g_hooks_total = 0;

    void* k_chars = g_env.class_from_name(g_env.csharp_img, "Reptile", "Characters");
    if (k_chars && g_env.class_get_field && g_env.field_static_get) {
        void* f_max = g_env.class_get_field(k_chars, "MAX");
        if (f_max) {
            int32_t mv = 26;
            g_env.field_static_get(f_max, &mv);
            cb_db_init(mv);
            if (g_env.log_fn) g_env.log_fn("CB_HOOK", "Characters.MAX=%d", mv);
        }
    }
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

    /* 5: CharacterLoader */
    void* k_cl = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterLoader");
    if (k_cl) {
        try_hook(k_cl, "CharacterLoader", "GetCharacterFbx", 1, (void*)hook_cl_get_fbx, (void**)&g_orig_cl_get_fbx, 0);
    }

    /* 6-7: TextMeshProGameTextLocalizer */
    void* k_loc = g_env.class_from_name(g_env.csharp_img, "Reptile", "TextMeshProGameTextLocalizer");
    if (k_loc) {
        void* mi_loc = g_env.class_get_method(k_loc, "GetCharacterName", 1);
        if (mi_loc) {
            int st = is_method_static(mi_loc);
            if (st == 1) try_hook(k_loc, "TextLocalizer", "GetCharacterName", 1, (void*)hook_get_char_name_s, (void**)&g_orig_get_char_name_s, 1);
            else if (st == 0) try_hook(k_loc, "TextLocalizer", "GetCharacterName", 1, (void*)hook_get_char_name_i, (void**)&g_orig_get_char_name_i, 0);
        }
        void* mi_skin = g_env.class_get_method(k_loc, "GetSkinText", 1);
        if (mi_skin) {
            int st = is_method_static(mi_skin);
            if (st == 1) try_hook(k_loc, "TextLocalizer", "GetSkinText", 1, (void*)hook_get_skin_text_s, (void**)&g_orig_get_skin_text_s, 1);
            else if (st == 0) try_hook(k_loc, "TextLocalizer", "GetSkinText", 1, (void*)hook_get_skin_text_i, (void**)&g_orig_get_skin_text_i, 0);
        }
    }

    /* 8-10: Graffiti */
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

    /* 11-12: AudioManager */
    void* k_am = g_env.class_from_name(g_env.csharp_img, "Reptile", "AudioManager");
    if (k_am) {
        if (g_env.class_get_field) {
            g_f_am_audio_sources = g_env.class_get_field(k_am, "audioSources");
            g_f_am_mixer_groups = g_env.class_get_field(k_am, "mixerGroups");
        }
        g_m_am_play_nonloop = g_env.class_get_method(k_am, "PlayNonloopingSfx", 4);
        try_hook(k_am, "AudioManager", "GetCharacterVoiceSfxCollection", 1, (void*)hook_am_get_voice_col, (void**)&g_orig_am_get_voice_col, 0);
        try_hook(k_am, "AudioManager", "PlayVoice", 2, (void*)hook_am_play_voice_char, (void**)&g_orig_am_play_voice_char, 0);
    }
    void* k_sc = g_env.class_from_name(g_env.csharp_img, "Reptile", "SfxCollection");
    if (k_sc) g_m_sc_get_random_clip = g_env.class_get_method(k_sc, "GetRandomAudioClipById", 1);

    /* 13-14: CharacterSelect */
    void* k_csc = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterSelectCharacter");
    if (k_csc && g_env.class_get_field) {
        g_f_csc_char = g_env.class_get_field(k_csc, "character");
        g_f_csc_visual = g_env.class_get_field(k_csc, "visual");
    }
    void* k_cs = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterSelect");
    if (k_cs && g_env.class_get_field) {
        g_f_cs_selectable = g_env.class_get_field(k_cs, "selectableCharacters");
        g_f_cs_chars_in_circle = g_env.class_get_field(k_cs, "charactersInCircle");
        g_f_cs_player = g_env.class_get_field(k_cs, "player");
        g_m_cs_shuffle = g_env.class_get_method(k_cs, "Shuffle", 1);
        g_m_cs_create_char = g_env.class_get_method(k_cs, "CreateCharacterSelectCharacter", 3);
        try_hook(k_cs, "CharacterSelect", "PopulateListOfSelectableCharacters", 1, (void*)hook_cs_populate, (void**)&g_orig_cs_populate, 0);
        try_hook(k_cs, "CharacterSelect", "SetPlayerToCharacter", 1, (void*)hook_cs_set_player, (void**)&g_orig_cs_set_player, 0);
    }

    /* 15: OutfitSwitchMenu */
    void* k_osm = g_env.class_from_name(g_env.csharp_img, "Reptile", "OutfitSwitchMenu");
    if (k_osm) {
        if (g_env.class_get_field) g_f_osm_player = g_env.class_get_field(k_osm, "player");
        try_hook(k_osm, "OutfitSwitchMenu", "Activate", 0, (void*)hook_osm_activate, (void**)&g_orig_osm_activate, 0);
    }

    if (g_env.log_fn) {
        g_env.log_fn("CB_HOOK", "installed %d/%d CrewBoom inline hooks (phase=2 mode_active=%d max_char=%d gg_show=%d)",
                     g_hooks_ok, g_hooks_total, g_mode_active_val, cb_db_characters_max(), g_gg_state_show_piece);
    }
    return g_hooks_ok;
}
