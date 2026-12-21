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
static int g_hooks_done = 0, g_hooks_ok = 0;
static void *g_f_msp_skate_l = NULL, *g_f_msp_skate_r = NULL, *g_f_cs_selectable = NULL, *g_m_list_add = NULL;
static int32_t g_mode_active_val = 2;

typedef void (*fn_cv_init)(void*, int32_t, void*, uint8_t, float, const void*);
typedef void (*fn_cv_set_skates)(void*, int32_t, const void*);
typedef int32_t (*fn_cv_anim_static)(int32_t, const void*);
typedef void* (*fn_cl_get_fbx)(void*, int32_t, const void*);
typedef void* (*fn_get_char_name_s)(int32_t, const void*);
typedef void* (*fn_get_char_name_i)(void*, int32_t, const void*);
typedef void* (*fn_gai_find_char)(void*, int32_t, const void*);
typedef int32_t (*fn_am_get_voice_col)(void*, int32_t, const void*);
typedef int32_t (*fn_am_play_voice_char)(void*, int32_t, int32_t, const void*);
typedef void (*fn_cs_populate)(void*, void*, const void*);

static fn_cv_init g_orig_cv_init = NULL;
static fn_cv_set_skates g_orig_cv_set_skates = NULL;
static fn_cv_anim_static g_orig_cv_freestyle = NULL, g_orig_cv_bounce = NULL;
static fn_cl_get_fbx g_orig_cl_get_fbx = NULL;
static fn_get_char_name_s g_orig_get_char_name_s = NULL;
static fn_get_char_name_i g_orig_get_char_name_i = NULL;
static fn_gai_find_char g_orig_gai_find_char = NULL;
static fn_am_get_voice_col g_orig_am_get_voice_col = NULL;
static fn_am_play_voice_char g_orig_am_play_voice_char = NULL;
static fn_cs_populate g_orig_cs_populate = NULL;

static int is_method_static(void* mi) {
    if (!mi || !g_env.method_get_flags) return -1;
    uint32_t iflags = 0;
    return (g_env.method_get_flags(mi, &iflags) & METHOD_ATTR_STATIC) ? 1 : 0;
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

static void hook_cv_init(void* self, int32_t ch, void* ctrl, uint8_t ik, float gl, const void* mi) {
    if (g_orig_cv_init) g_orig_cv_init(self, ch, ctrl, ik, gl, mi);
    if (!self || !g_env.f_cv_can_blink || !g_env.field_set) return;
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc) { uint8_t nb = cc->loaded ? (uint8_t)(cc->can_blink ? 1 : 0) : 0; g_env.field_set(self, g_env.f_cv_can_blink, &nb); }
}

static void hook_cv_set_skates(void* self, int32_t mode, const void* mi) {
    if (g_orig_cv_set_skates) g_orig_cv_set_skates(self, mode, mi);
    if (mode != g_mode_active_val || !self || !g_env.f_cv_footl || !g_env.f_cv_footr || !g_env.f_cv_msp || !g_env.field_get || !g_f_msp_skate_l || !g_f_msp_skate_r || !g_env.m_go_get_tf) return;
    void *fl = NULL, *fr = NULL, *msp = NULL, *sl = NULL, *sr = NULL;
    g_env.field_get(self, g_env.f_cv_footl, &fl);
    g_env.field_get(self, g_env.f_cv_footr, &fr);
    g_env.field_get(self, g_env.f_cv_msp, &msp);
    if (!fl || !fr || !msp) return;
    void* ol = find_direct_child_ci(fl, "skateOffsetL");
    void* or_ = find_direct_child_ci(fr, "skateOffsetR");
    if (!ol || !or_) return;
    g_env.field_get(msp, g_f_msp_skate_l, &sl);
    g_env.field_get(msp, g_f_msp_skate_r, &sr);
    if (!sl || !sr) return;
    void *e1 = NULL, *e2 = NULL;
    void* slt = g_env.runtime_invoke(g_env.m_go_get_tf, sl, NULL, &e1);
    void* srt = g_env.runtime_invoke(g_env.m_go_get_tf, sr, NULL, &e2);
    if (!e1 && slt) copy_local_trs(ol, slt);
    if (!e2 && srt) copy_local_trs(or_, srt);
}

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

static void* hook_cl_get_fbx(void* self, int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->loaded && cc->prefab_go && (!g_env.is_unity_alive || g_env.is_unity_alive(cc->prefab_go))) return cc->prefab_go;
    if (ch > cb_db_characters_max()) ch = 3;
    return g_orig_cl_get_fbx ? g_orig_cl_get_fbx(self, ch, mi) : NULL;
}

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

static void* hook_gai_find_char(void* self, int32_t ch, const void* mi) {
    const CbCharacter* cc = cb_db_get_by_char(ch);
    if (cc && cc->has_graffiti && cc->graf_art && (!g_env.is_unity_alive || g_env.is_unity_alive(cc->graf_art))) return cc->graf_art;
    if (ch > cb_db_characters_max()) ch = 3;
    return g_orig_gai_find_char ? g_orig_gai_find_char(self, ch, mi) : NULL;
}

static int32_t hook_am_get_voice_col(void* self, int32_t ch, const void* mi) {
    if (ch > cb_db_characters_max()) {
        const CbCharacter* cc = cb_db_get_by_char(ch);
        return (cc && cc->has_voices && cc->sfx_col) ? cc->sfx_id : 0;
    }
    return g_orig_am_get_voice_col ? g_orig_am_get_voice_col(self, ch, mi) : 0;
}

static int32_t hook_am_play_voice_char(void* self, int32_t ch, int32_t clip_id, const void* mi) {
    if (ch > cb_db_characters_max()) return 0;
    return g_orig_am_play_voice_char ? g_orig_am_play_voice_char(self, ch, clip_id, mi) : 0;
}

static void hook_cs_populate(void* self, void* player, const void* mi) {
    if (g_orig_cs_populate) g_orig_cs_populate(self, player, mi);
    if (!self || !g_f_cs_selectable || !g_env.field_get || !g_env.runtime_invoke) return;
    void* list = NULL;
    g_env.field_get(self, g_f_cs_selectable, &list);
    if (!list) return;
    if (!g_m_list_add && g_env.object_get_class && g_env.class_get_method) {
        void* lk = g_env.object_get_class(list);
        if (lk) g_m_list_add = g_env.class_get_method(lk, "Add", 1);
    }
    if (!g_m_list_add) return;
    int32_t pchar = -1;
    if (player && g_env.f_pl_char) g_env.field_get(player, g_env.f_pl_char, &pchar);
    int32_t max_c = cb_db_characters_max();
    for (int i = 0, total = cb_db_count(); i < total; i++) {
        const CbCharacter* cc = cb_db_get_by_index(i);
        if (!cc || !cc->active || cc->char_id <= max_c || !cc->cypher_enabled || !cc->loaded || cc->char_id == pchar) continue;
        int32_t val = cc->char_id; void* args[1] = { &val }; void* exc = NULL;
        g_env.runtime_invoke(g_m_list_add, list, args, &exc);
    }
}

static void try_hook(void* klass, const char* cls_name, const char* meth_name, int argc, void* detour, void** orig, int expect_static) {
    if (!klass || !g_env.class_get_method) return;
    void* mi = g_env.class_get_method(klass, meth_name, argc);
    if (!mi) { if (g_env.log_fn) g_env.log_fn("CB_HOOK", "SKIP %s::%s/%d (not found)", cls_name, meth_name, argc); return; }
    if (expect_static >= 0) {
        int st = is_method_static(mi);
        if (st >= 0 && st != expect_static) {
            if (g_env.log_fn) g_env.log_fn("CB_HOOK", "SKIP %s::%s/%d (static=%d expected=%d)", cls_name, meth_name, argc, st, expect_static);
            return;
        }
    }
    char tag[64];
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

    void* k_chars = g_env.class_from_name(g_env.csharp_img, "Reptile", "Characters");
    if (k_chars && g_env.class_get_field && g_env.field_static_get) {
        void* f_max = g_env.class_get_field(k_chars, "MAX");
        if (f_max) { int32_t mv = 26; g_env.field_static_get(f_max, &mv); cb_db_init(mv); if (g_env.log_fn) g_env.log_fn("CB_HOOK", "Characters.MAX=%d", mv); }
    }
    void* k_msp = g_env.class_from_name(g_env.csharp_img, "Reptile", "PlayerMoveStyleProps");
    if (k_msp && g_env.class_get_field) { g_f_msp_skate_l = g_env.class_get_field(k_msp, "skateL"); g_f_msp_skate_r = g_env.class_get_field(k_msp, "skateR"); }
    void* k_mode = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterVisual/MoveStylePropMode");
    if (!k_mode) k_mode = g_env.class_from_name(g_env.csharp_img, "Reptile", "MoveStylePropMode");
    if (k_mode && g_env.class_get_field && g_env.field_static_get) {
        void* f_act = g_env.class_get_field(k_mode, "ACTIVE");
        if (f_act) { int32_t av = 2; g_env.field_static_get(f_act, &av); g_mode_active_val = av; }
    }
    void* k_cv = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterVisual");
    if (k_cv) {
        try_hook(k_cv, "CharacterVisual", "Init", 4, (void*)hook_cv_init, (void**)&g_orig_cv_init, 0);
        try_hook(k_cv, "CharacterVisual", "SetInlineSkatesPropsMode", 1, (void*)hook_cv_set_skates, (void**)&g_orig_cv_set_skates, 0);
        try_hook(k_cv, "CharacterVisual", "GetCharacterFreestyleAnim", 1, (void*)hook_cv_freestyle, (void**)&g_orig_cv_freestyle, 1);
        try_hook(k_cv, "CharacterVisual", "GetCharacterBounceAnim", 1, (void*)hook_cv_bounce, (void**)&g_orig_cv_bounce, 1);
    }
    void* k_cl = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterLoader");
    if (k_cl) try_hook(k_cl, "CharacterLoader", "GetCharacterFbx", 1, (void*)hook_cl_get_fbx, (void**)&g_orig_cl_get_fbx, 0);
    void* k_loc = g_env.class_from_name(g_env.csharp_img, "Reptile", "TextMeshProGameTextLocalizer");
    if (k_loc) {
        void* mi_loc = g_env.class_get_method(k_loc, "GetCharacterName", 1);
        if (mi_loc) {
            int st = is_method_static(mi_loc);
            if (st == 1) try_hook(k_loc, "TextLocalizer", "GetCharacterName", 1, (void*)hook_get_char_name_s, (void**)&g_orig_get_char_name_s, 1);
            else if (st == 0) try_hook(k_loc, "TextLocalizer", "GetCharacterName", 1, (void*)hook_get_char_name_i, (void**)&g_orig_get_char_name_i, 0);
        }
    }
    void* k_gai = g_env.class_from_name(g_env.csharp_img, "Reptile", "GraffitiArtInfo");
    if (k_gai) try_hook(k_gai, "GraffitiArtInfo", "FindByCharacter", 1, (void*)hook_gai_find_char, (void**)&g_orig_gai_find_char, 0);
    void* k_am = g_env.class_from_name(g_env.csharp_img, "Reptile", "AudioManager");
    if (k_am) {
        try_hook(k_am, "AudioManager", "GetCharacterVoiceSfxCollection", 1, (void*)hook_am_get_voice_col, (void**)&g_orig_am_get_voice_col, 0);
        try_hook(k_am, "AudioManager", "PlayVoice", 2, (void*)hook_am_play_voice_char, (void**)&g_orig_am_play_voice_char, 0);
    }
    void* k_cs = g_env.class_from_name(g_env.csharp_img, "Reptile", "CharacterSelect");
    if (k_cs && g_env.class_get_field) {
        g_f_cs_selectable = g_env.class_get_field(k_cs, "selectableCharacters");
        try_hook(k_cs, "CharacterSelect", "PopulateListOfSelectableCharacters", 1, (void*)hook_cs_populate, (void**)&g_orig_cs_populate, 0);
    }
    if (g_env.log_fn) g_env.log_fn("CB_HOOK", "installed %d CrewBoom inline hooks (mode_active=%d)", g_hooks_ok, g_mode_active_val);
    return g_hooks_ok;
}
