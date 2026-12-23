#ifndef BRC_CB_HOOKS_H
#define BRC_CB_HOOKS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const void* csharp_img;
    void* (*class_from_name)(const void* img, const char* ns, const char* name);
    void* (*class_get_method)(void* klass, const char* name, int args_count);
    void* (*class_get_methods)(void* klass, void** iter);
    const char* (*method_get_name)(void* method);
    uint32_t (*method_get_param_count)(void* method);
    void* (*class_get_field)(void* klass, const char* name);
    void (*field_get)(void* obj, void* field, void* out);
    void (*field_set)(void* obj, void* field, void* val);
    void (*field_static_get)(void* field, void* out);
    uint32_t (*method_get_flags)(void* method, uint32_t* iflags);
    void* (*string_new)(const char* str);
    void* (*runtime_invoke)(void* method, void* obj, void** params, void** exc);
    void* (*object_get_class)(void* obj);
    void (*il2cpp_str_to_utf8)(void* str, char* out, int cap);
    int (*is_unity_alive)(void* obj);
    void (*log_fn)(const char* tag, const char* fmt, ...);
    void *m_tf_get_lpos, *m_tf_set_lpos, *m_tf_get_lrot, *m_tf_set_lrot;
    void *m_tf_get_lscale, *m_tf_set_lscale, *m_tf_child_cnt, *m_tf_get_child;
    void *m_tf_get_fwd, *m_go_get_tf, *m_comp_get_go, *m_comp_get_tf;
    void *m_tf_get_pos, *m_tf_set_pos, *m_tf_set_rot, *m_quat_look_rot;
    void *m_uobj_get_name, *m_uobj_destroy1, *m_uobj_inst1;
    void *m_go_ctor1, *m_go_add_comp, *m_go_get_comp, *m_go_set_active, *m_go_get_comps_children;
    void *m_go_get_active_hier, *m_tf_set_parent;
    void *m_cv_init, *m_anim_set_root_mot, *m_anim_set_cull, *m_smr_set_offscr;
    void* (*object_new)(void* klass);
    void (*apply_cypher_mats_fn)(void* model_go, int32_t ch);
    void *k_gameobject, *t_cv, *t_animator, *t_skinned_rend, *t_csc, *t_playable_dir;
    void *f_cv_can_blink, *f_cv_footl, *f_cv_footr, *f_cv_msp, *f_pl_char, *f_pl_anim_ctrl, *f_pl_motor;
} CbHookEnv;

int cb_hooks_install(const CbHookEnv* env);
int cb_hooks_installed_count(void);
int cb_hooks_total_count(void);
void* cb_hooks_get_cached_gai(void);
void* cb_hooks_get_cached_sfx_lib(void);
int cb_hooks_is_in_cypher(void);

#ifdef __cplusplus
}
#endif

#endif
