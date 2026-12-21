#ifndef BRC_CB_DATABASE_H
#define BRC_CB_DATABASE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CB_MAX_CHARS 64
#define CB_SFX_ID_BASE 10000

typedef struct {
    int32_t active, char_id, bound_vanilla, sfx_id;
    char name[128], guid[64], bundle_path[512], prefab_name[256];
    char graffiti_title[128], graffiti_artist[128], outfit_names[4][64];
    int32_t can_blink, is_girl, freestyle_anim, bounce_anim, move_style;
    int32_t cypher_enabled, has_graffiti, has_voices, loaded;
    void *prefab_go, *visual_go, *graf_art, *sfx_col;
    uint32_t ab_gc, prefab_go_gc, visual_go_gc, graf_art_gc, sfx_col_gc;
} CbCharacter;

typedef struct {
    const char *name, *guid, *bundle_path, *prefab_name;
    const char *graffiti_title, *graffiti_artist;
    int32_t bound_vanilla, can_blink, is_girl, freestyle_anim, bounce_anim;
    int32_t move_style, cypher_enabled, has_graffiti, has_voices;
} CbCharDesc;

void cb_db_init(int32_t characters_max);
int32_t cb_db_characters_max(void);
int cb_db_count(void);
CbCharacter* cb_db_register(const CbCharDesc* desc);
const CbCharacter* cb_db_get_by_char(int32_t char_id);
const CbCharacter* cb_db_get_by_vanilla(int32_t vanilla_char_id);
const CbCharacter* cb_db_get_by_sfx(int32_t sfx_id);
const CbCharacter* cb_db_get_by_graf_title(const char* title);
const CbCharacter* cb_db_get_by_index(int idx);
void cb_db_clear_vanilla_binding(int32_t vanilla_char_id);
void cb_db_clear_all(void);

#ifdef __cplusplus
}
#endif

#endif
