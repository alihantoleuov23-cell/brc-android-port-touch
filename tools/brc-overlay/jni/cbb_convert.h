#ifndef BRC_CBB_CONVERT_H
#define BRC_CBB_CONVERT_H
#ifdef __cplusplus
extern "C" {
#endif
typedef void (*brc_diag_log_fn)(const char* tag, const char* msg);
void brc_cbb_set_diag_logger(brc_diag_log_fn fn);
int brc_convert_cbb_file(const char* in_path, const char* out_dir, char* err_buf, int err_cap);
int brc_repair_bundle_file(const char* bundle_path, char* info_buf, int info_cap);
#ifdef __cplusplus
}
#endif
#endif
