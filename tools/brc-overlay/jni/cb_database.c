#define _GNU_SOURCE
#include "cb_database.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static pthread_mutex_t g_db_lock = PTHREAD_MUTEX_INITIALIZER;
static CbCharacter g_chars[CB_MAX_CUSTOM_CHARS];
static int32_t g_char_count = 0;
static int32_t g_characters_max = 26;
static int32_t g_selected_outfit_char = -1;

static void copy_str(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, cap, "%s", src);
}

void cb_db_init(int32_t characters_max) {
    pthread_mutex_lock(&g_db_lock);
    if (characters_max > 0 && characters_max < 1000) {
        g_characters_max = characters_max;
    }
    pthread_mutex_unlock(&g_db_lock);
}

int32_t cb_db_characters_max(void) {
    pthread_mutex_lock(&g_db_lock);
    int32_t v = g_characters_max;
    pthread_mutex_unlock(&g_db_lock);
    return v;
}

int32_t cb_db_count(void) {
    pthread_mutex_lock(&g_db_lock);
    int32_t v = g_char_count;
    pthread_mutex_unlock(&g_db_lock);
    return v;
}

CbCharacter* cb_db_register(const CbCharDesc* desc) {
    if (!desc || !desc->bundle_path || !desc->bundle_path[0]) return NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < g_char_count; i++) {
        if (strcmp(g_chars[i].bundle_path, desc->bundle_path) == 0) {
            CbCharacter* c = &g_chars[i];
            c->bound_vanilla = desc->bound_vanilla;
            c->can_blink = desc->can_blink ? 1 : 0;
            c->freestyle_anim = desc->freestyle_anim;
            c->bounce_anim = desc->bounce_anim;
            c->move_style = desc->move_style;
            c->cypher_enabled = desc->cypher_enabled ? 1 : 0;
            if (desc->has_graffiti) c->has_graffiti = 1;
            if (desc->has_voices) c->has_voices = 1;
            if (desc->outfit_count > 0 && desc->outfit_count <= CB_MAX_OUTFITS) c->outfit_count = desc->outfit_count;
            c->active = 1;
            if (desc->name && desc->name[0]) copy_str(c->name, sizeof(c->name), desc->name);
            if (desc->prefab_name && desc->prefab_name[0]) copy_str(c->prefab_name, sizeof(c->prefab_name), desc->prefab_name);
            if (desc->graffiti_title && desc->graffiti_title[0]) copy_str(c->graffiti_title, sizeof(c->graffiti_title), desc->graffiti_title);
            if (desc->graffiti_artist && desc->graffiti_artist[0]) copy_str(c->graffiti_artist, sizeof(c->graffiti_artist), desc->graffiti_artist);
            for (int oi = 0; oi < CB_MAX_OUTFITS; oi++) {
                if (desc->outfit_names[oi] && desc->outfit_names[oi][0]) {
                    copy_str(c->outfit_names[oi], sizeof(c->outfit_names[oi]), desc->outfit_names[oi]);
                }
            }
            pthread_mutex_unlock(&g_db_lock);
            return c;
        }
    }
    if (g_char_count >= CB_MAX_CUSTOM_CHARS) {
        pthread_mutex_unlock(&g_db_lock);
        return NULL;
    }
    int slot = g_char_count++;
    CbCharacter* c = &g_chars[slot];
    memset(c, 0, sizeof(*c));
    c->char_id = g_characters_max + 1 + slot;
    c->sfx_id = 10000 + slot;
    c->bound_vanilla = desc->bound_vanilla;
    c->can_blink = desc->can_blink ? 1 : 0;
    c->freestyle_anim = desc->freestyle_anim;
    c->bounce_anim = desc->bounce_anim;
    c->move_style = desc->move_style;
    c->cypher_enabled = desc->cypher_enabled ? 1 : 0;
    c->has_graffiti = desc->has_graffiti ? 1 : 0;
    c->has_voices = desc->has_voices ? 1 : 0;
    c->outfit_count = (desc->outfit_count > 0 && desc->outfit_count <= CB_MAX_OUTFITS) ? desc->outfit_count : CB_MAX_OUTFITS;
    c->active = 1;
    copy_str(c->name, sizeof(c->name), (desc->name && desc->name[0]) ? desc->name : "Custom");
    copy_str(c->bundle_path, sizeof(c->bundle_path), desc->bundle_path);
    copy_str(c->prefab_name, sizeof(c->prefab_name), desc->prefab_name);
    copy_str(c->graffiti_title, sizeof(c->graffiti_title), desc->graffiti_title);
    copy_str(c->graffiti_artist, sizeof(c->graffiti_artist), desc->graffiti_artist);
    for (int oi = 0; oi < CB_MAX_OUTFITS; oi++) {
        if (desc->outfit_names[oi] && desc->outfit_names[oi][0]) {
            copy_str(c->outfit_names[oi], sizeof(c->outfit_names[oi]), desc->outfit_names[oi]);
        }
    }
    pthread_mutex_unlock(&g_db_lock);
    return c;
}

static CbCharacter* find_by_char_unlocked(int32_t char_id) {
    for (int i = 0; i < g_char_count; i++) {
        if (g_chars[i].active && g_chars[i].char_id == char_id) return &g_chars[i];
    }
    for (int i = 0; i < g_char_count; i++) {
        if (g_chars[i].active && g_chars[i].bound_vanilla >= 0 && g_chars[i].bound_vanilla == char_id) {
            return &g_chars[i];
        }
    }
    return NULL;
}

CbCharacter* cb_db_get_by_char(int32_t char_id) {
    pthread_mutex_lock(&g_db_lock);
    CbCharacter* r = find_by_char_unlocked(char_id);
    pthread_mutex_unlock(&g_db_lock);
    return r;
}

CbCharacter* cb_db_get_by_vanilla(int32_t vanilla_id) {
    if (vanilla_id < 0) return NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < g_char_count; i++) {
        if (g_chars[i].active && g_chars[i].bound_vanilla == vanilla_id) {
            pthread_mutex_unlock(&g_db_lock);
            return &g_chars[i];
        }
    }
    pthread_mutex_unlock(&g_db_lock);
    return NULL;
}

CbCharacter* cb_db_get_by_path(const char* bundle_path) {
    if (!bundle_path || !bundle_path[0]) return NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < g_char_count; i++) {
        if (g_chars[i].active && strcmp(g_chars[i].bundle_path, bundle_path) == 0) {
            pthread_mutex_unlock(&g_db_lock);
            return &g_chars[i];
        }
    }
    pthread_mutex_unlock(&g_db_lock);
    return NULL;
}

CbCharacter* cb_db_get_by_sfx_id(int32_t sfx_id) {
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < g_char_count; i++) {
        if (g_chars[i].active && g_chars[i].sfx_id == sfx_id) {
            pthread_mutex_unlock(&g_db_lock);
            return &g_chars[i];
        }
    }
    pthread_mutex_unlock(&g_db_lock);
    return NULL;
}

CbCharacter* cb_db_get_by_graffiti_title(const char* title) {
    if (!title || !title[0]) return NULL;
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < g_char_count; i++) {
        if (g_chars[i].active && g_chars[i].graffiti_title[0] &&
            strcasecmp(g_chars[i].graffiti_title, title) == 0) {
            pthread_mutex_unlock(&g_db_lock);
            return &g_chars[i];
        }
    }
    pthread_mutex_unlock(&g_db_lock);
    return NULL;
}

CbCharacter* cb_db_get_by_index(int idx) {
    pthread_mutex_lock(&g_db_lock);
    CbCharacter* r = (idx >= 0 && idx < g_char_count) ? &g_chars[idx] : NULL;
    pthread_mutex_unlock(&g_db_lock);
    return r;
}

void cb_db_set_graffiti_obj(int32_t char_id, void* graf_art) {
    pthread_mutex_lock(&g_db_lock);
    CbCharacter* c = find_by_char_unlocked(char_id);
    if (c) {
        c->graf_art = graf_art;
        if (graf_art) c->has_graffiti = 1;
    }
    pthread_mutex_unlock(&g_db_lock);
}

void cb_db_set_sfx_col(int32_t char_id, int32_t sfx_id, void* sfx_col) {
    pthread_mutex_lock(&g_db_lock);
    CbCharacter* c = find_by_char_unlocked(char_id);
    if (c) {
        if (sfx_id > 0) c->sfx_id = sfx_id;
        c->sfx_col = sfx_col;
        if (sfx_col) c->has_voices = 1;
    }
    pthread_mutex_unlock(&g_db_lock);
}

const char* cb_db_get_outfit_name(int32_t char_id, int outfit_idx) {
    if (outfit_idx < 0 || outfit_idx >= CB_MAX_OUTFITS) return NULL;
    pthread_mutex_lock(&g_db_lock);
    CbCharacter* c = find_by_char_unlocked(char_id);
    const char* r = (c && c->outfit_names[outfit_idx][0]) ? c->outfit_names[outfit_idx] : NULL;
    pthread_mutex_unlock(&g_db_lock);
    return r;
}

void cb_db_set_selected_outfit_char(int32_t char_id) {
    pthread_mutex_lock(&g_db_lock);
    g_selected_outfit_char = char_id;
    pthread_mutex_unlock(&g_db_lock);
}

int32_t cb_db_get_selected_outfit_char(void) {
    pthread_mutex_lock(&g_db_lock);
    int32_t v = g_selected_outfit_char;
    pthread_mutex_unlock(&g_db_lock);
    return v;
}

void cb_db_clear_runtime_objs(void) {
    pthread_mutex_lock(&g_db_lock);
    for (int i = 0; i < g_char_count; i++) {
        g_chars[i].loaded = 0;
        g_chars[i].prefab_go = NULL;
        g_chars[i].visual_go = NULL;
        g_chars[i].graf_art = NULL;
        g_chars[i].sfx_col = NULL;
    }
    g_selected_outfit_char = -1;
    pthread_mutex_unlock(&g_db_lock);
}

void cb_db_clear_all(void) {
    pthread_mutex_lock(&g_db_lock);
    memset(g_chars, 0, sizeof(g_chars));
    g_char_count = 0;
    g_selected_outfit_char = -1;
    pthread_mutex_unlock(&g_db_lock);
}
