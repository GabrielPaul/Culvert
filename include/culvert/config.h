#ifndef CULVERT_CONFIG_H
#define CULVERT_CONFIG_H

#include <stddef.h>

#include "culvert/status.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cv_config cv_config_t;

cv_status_t cv_config_open(const char *path, cv_config_t **out);
void        cv_config_close(cv_config_t *cfg);

const char *cv_config_get(const cv_config_t *cfg, const char *key,
                          const char *def);
cv_status_t cv_config_require(const cv_config_t *cfg, const char *key,
                              const char **out);
cv_status_t cv_config_get_int(const cv_config_t *cfg, const char *key,
                              int def, int *out);
cv_status_t cv_config_get_bool(const cv_config_t *cfg, const char *key,
                               int def, int *out);

const char *cv_config_dir(const cv_config_t *cfg);
cv_status_t cv_config_resolve(const cv_config_t *cfg, const char *path,
                              char *out, size_t cap);

int         cv_config_section_count(const cv_config_t *cfg, const char *section);
const char *cv_config_section_key(const cv_config_t *cfg, const char *section,
                                  int index);
const char *cv_config_section_value(const cv_config_t *cfg,
                                    const char *section, int index);

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_CONFIG_H */
