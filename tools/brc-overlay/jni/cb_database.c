#define _GNU_SOURCE
#include "cb_database.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static pthread_mutex_t g_db_lock = PTHREAD_MUTEX_INITIALIZER;
static CbCharacter g_chars[CB_MAX_CHARS];
static int32_t g_characters_max = 26;

void cb_db_init(int32_t characters_max) {
    pthread_mutex_lock(&g_db_lock);
    if (characters_max >= 20 && characters_max < 256) g_characters_max = characters_max;
    pthread_mutex_unlock(&g_db_lock);
}

int32_t cb_db_characters_max(void) { return g_characters_max; }

int cb_db_count(void) {
    pthread_mutex_lock(&g_db_lock);
    int n = 0;
    for (int i = 0; i < CB_MAX_CHARS; i++) if (g_chars[i].active) n++;
    pthread_mutex_unlock(&g_db_lock);
    return n;
}

static void copy_str(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, cap, "%s", src);
}

CbCharacter* cb_db_register(const CbCharDesc* desc) {
    if (!desc || !desc->bundle_path || !desc->bundle_path[0]) return NULL;
    pthread_mutex_lock(&g_db_lock);
    int slot = -1;
    for (int i = 0; i < CB_MAX_CHARS; i++) {
        if (!g_chars[i].active) continue;
        if ((strcmp(g_chars[i].bundle_path, desc->bundle_path) == 0 && g_chars[i].bound_vanilla == desc->bound_vanilla) ||
            (desc->bound_vanilla >= 0 && g_chars[i].bound_vanilla == desc->bound_vanilla)) {
            slot = i; break;
        }
    }
    if (slot < 0) for (int i = 0; i < CB_MAX_CHARS; i++) if (!g_chars[i].active) { slot = i; break; }
    if (slot < 0) { pthread_mutex_unlock(&g_db_lock); return NULL; }
    CbCharacter* c = &g_chars[slot];
    int32_t prev_id = c->active ? c->char_id : 0;
    uint32_t pab = c->ab_gc, ppf = c->prefab_go_gc, pvis = c->visual_go_gc, pgr = c->graf_art_gc, psx = c->sfx_col_gc;
    memset(c, 0, sizeof(*c));
    c->active = 1;
    c->bound_vanilla = desc->bound_vanilla;
    c->char_id = (desc->bound_vanilla >= 0) ? desc->bound_vanilla : (prev_id > g_characters_max ? prev_id : (g_characters_max + 1 + slot));
    c->sfx_id = CB_SFX_ID_BASE + slot;
    copy_str(c->name, sizeof(c->name), (desc->name && desc->name[0]) ? desc->name : "Custom");
    copy_str(c->guid, sizeof(c->guid), desc->guid);
    copy_str(c->bundle_path, sizeof(c->bundle_path), desc->bundle_path);
    copy_str(c->prefab_name, sizeof(c->prefab_name), desc->prefab_name);
    copy_str(c->graffiti_title, sizeof(c->graffiti_title), desc->graffiti_title);
    copy_str(c->graffiti_artist, sizeof(c->graffiti_artist), desc->graffiti_artist);
    c->can_blink = desc->can_blink ? 1 : 0;
    c->is_girl = desc->is_girl ? 1 : 0;
    c->freestyle_anim = (desc->freestyle_anim >= 0 && desc->freestyle_anim < g_characters_max) ? desc->freestyle_anim : 3;
    c->bounce_anim = (desc->bounce_anim >= 0 && desc->bounce_anim < g_characters_max) ? desc->bounce_anim : 3;
    c->move_style = (desc->move_style >= 0 && desc->move_style <= 4) ? desc->move_style : 2;
    c->cypher_enabled = desc->cypher_enabled ? 1 : 0;
    c->has_graffiti = desc->has_graffiti ? 1 : 0;
    c->has_voices = desc->has_voices ? 1 : 0;
    c->ab_gc = pab; c->prefab_go_gc = ppf; c->visual_go_gc = pvis; c->graf_art_gc = pgr; c->sfx_col_gc = psx;
    pthread_mutex_unlock(&g_db_lock);
    return c;
}

const CbCharacter* cb_db_get_by_char(int32_t char_id) {
    const CbCharacter* res = NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < CB_MAX_CHARS; i++) if (g_chars[i].active && g_chars[i].char_id == char_id) { res = &g_chars[i]; break; }
    if (!res && char_id >= 0 && char_id <= g_characters_max)
        for (int i = 0; i < CB_MAX_CHARS; i++) if (g_chars[i].active && g_chars[i].bound_vanilla == char_id) { res = &g_chars[i]; break; }
    pthread_mutex_unlock(&g_db_lock);
    return res;
}

const CbCharacter* cb_db_get_by_vanilla(int32_t v) {
    if (v < 0) return NULL;
    const CbCharacter* res = NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < CB_MAX_CHARS; i++) if (g_chars[i].active && g_chars[i].bound_vanilla == v) { res = &g_chars[i]; break; }
    pthread_mutex_unlock(&g_db_lock);
    return res;
}

const CbCharacter* cb_db_get_by_sfx(int32_t sfx_id) {
    if (sfx_id < CB_SFX_ID_BASE) return NULL;
    const CbCharacter* res = NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < CB_MAX_CHARS; i++) if (g_chars[i].active && g_chars[i].sfx_id == sfx_id) { res = &g_chars[i]; break; }
    pthread_mutex_unlock(&g_db_lock);
    return res;
}

const CbCharacter* cb_db_get_by_graf_title(const char* title) {
    if (!title || !title[0]) return NULL;
    const CbCharacter* res = NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < CB_MAX_CHARS; i++)
        if (g_chars[i].active && g_chars[i].has_graffiti && g_chars[i].graffiti_title[0] && strcasecmp(g_chars[i].graffiti_title, title) == 0)
            { res = &g_chars[i]; break; }
    pthread_mutex_unlock(&g_db_lock);
    return res;
}

const CbCharacter* cb_db_get_by_index(int idx) {
    if (idx < 0 || idx >= CB_MAX_CHARS) return NULL;
    const CbCharacter* res = NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0, n = 0; i < CB_MAX_CHARS; i++) {
        if (!g_chars[i].active) continue;
        if (n++ == idx) { res = &g_chars[i]; break; }
    }
    pthread_mutex_unlock(&g_db_lock);
    return res;
}

void cb_db_clear_vanilla_binding(int32_t v) {
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < CB_MAX_CHARS; i++) {
        if (g_chars[i].active && g_chars[i].bound_vanilla == v) {
            g_chars[i].active = 0; g_chars[i].loaded = 0;
            g_chars[i].prefab_go = NULL; g_chars[i].visual_go = NULL;
            g_chars[i].graf_art = NULL; g_chars[i].sfx_col = NULL;
        }
    }
    pthread_mutex_unlock(&g_db_lock);
}

void cb_db_clear_all(void) {
    pthread_mutex_lock(&g_db_lock);
    memset(g_chars, 0, sizeof(g_chars));
    pthread_mutex_unlock(&g_db_lock);
}
