#ifndef BRC_CB_DATABASE_H
#define BRC_CB_DATABASE_H

#include <stdint.h>

#define CB_MAX_CUSTOM_CHARS 64
#define CB_MAX_OUTFITS 4

typedef struct {
    int32_t char_id;          /* Standalone ID: Characters.MAX + 1 + slot */
    int32_t bound_vanilla;    /* Optional vanilla Characters ID to alias (-1 = none) */
    int32_t sfx_id;           /* Virtual SfxCollectionID (>= 10000) */
    int32_t move_style;       /* Default MoveStyle enum */
    int32_t freestyle_anim;   /* Vanilla Characters enum for freestyle */
    int32_t bounce_anim;      /* Vanilla Characters enum for idle bounce */
    int32_t can_blink;        /* 0 or 1 */
    int32_t cypher_enabled;   /* 1 = show in CharacterSelect circle */
    int32_t has_graffiti;
    int32_t has_voices;
    int32_t outfit_count;
    int32_t loaded;
    int32_t active;
    char name[64];
    char bundle_path[512];
    char prefab_name[256];
    char graffiti_title[128];
    char graffiti_artist[128];
    char outfit_names[CB_MAX_OUTFITS][64];
    void* prefab_go;
    void* visual_go;
    void* graf_art;
    void* sfx_col;
} CbCharacter;

typedef struct {
    const char* name;
    const char* bundle_path;
    const char* prefab_name;
    const char* graffiti_title;
    const char* graffiti_artist;
    const char* outfit_names[CB_MAX_OUTFITS];
    int32_t bound_vanilla;
    int32_t can_blink;
    int32_t freestyle_anim;
    int32_t bounce_anim;
    int32_t move_style;
    int32_t cypher_enabled;
    int32_t has_graffiti;
    int32_t has_voices;
    int32_t outfit_count;
} CbCharDesc;

void cb_db_init(int32_t characters_max);
int32_t cb_db_characters_max(void);
int32_t cb_db_count(void);
CbCharacter* cb_db_register(const CbCharDesc* desc);
CbCharacter* cb_db_get_by_char(int32_t char_id);
CbCharacter* cb_db_get_by_vanilla(int32_t vanilla_id);
CbCharacter* cb_db_get_by_path(const char* bundle_path);
CbCharacter* cb_db_get_by_sfx_id(int32_t sfx_id);
CbCharacter* cb_db_get_by_graffiti_title(const char* title);
CbCharacter* cb_db_get_by_index(int idx);
void cb_db_set_graffiti_obj(int32_t char_id, void* graf_art);
void cb_db_set_sfx_col(int32_t char_id, int32_t sfx_id, void* sfx_col);
const char* cb_db_get_outfit_name(int32_t char_id, int outfit_idx);
void cb_db_set_selected_outfit_char(int32_t char_id);
int32_t cb_db_get_selected_outfit_char(void);
void cb_db_clear_runtime_objs(void);
void cb_db_clear_all(void);

#endif
