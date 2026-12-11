#include "culvert/config.h"
#include "culvert/platform.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iniparser.h"

struct cv_config {
    dictionary *dict;
    char       *dir;
};

static char *dup_string(const char *s)
{
    size_t n;
    char *p;

    if (s == NULL) {
        return NULL;
    }
    n = strlen(s) + 1;
    p = (char *)malloc(n);
    if (p != NULL) {
        memcpy(p, s, n);
    }
    return p;
}

cv_status_t cv_config_open(const char *path, cv_config_t **out)
{
    cv_config_t *cfg;
    dictionary *dict;
    char dir[1024];

    if (path == NULL || out == NULL) {
        return CV_ERR_INVALID;
    }
    *out = NULL;
    dict = iniparser_load(path);
    if (dict == NULL) {
        return CV_ERR_CONFIG;
    }
    cfg = (cv_config_t *)calloc(1, sizeof(*cfg));
    if (cfg == NULL) {
        iniparser_freedict(dict);
        return CV_ERR_NOMEM;
    }
    cfg->dict = dict;
    if (cv_path_dir(path, dir, sizeof(dir)) != CV_OK) {
        strcpy(dir, ".");
    }
    cfg->dir = dup_string(dir);
    if (cfg->dir == NULL) {
        iniparser_freedict(dict);
        free(cfg);
        return CV_ERR_NOMEM;
    }
    *out = cfg;
    return CV_OK;
}

void cv_config_close(cv_config_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    if (cfg->dict != NULL) {
        iniparser_freedict(cfg->dict);
    }
    free(cfg->dir);
    free(cfg);
}

const char *cv_config_get(const cv_config_t *cfg, const char *key,
                          const char *def)
{
    if (cfg == NULL || key == NULL) {
        return def;
    }
    return iniparser_getstring(cfg->dict, key, def);
}

cv_status_t cv_config_require(const cv_config_t *cfg, const char *key,
                              const char **out)
{
    const char *value;

    if (cfg == NULL || key == NULL || out == NULL) {
        return CV_ERR_INVALID;
    }
    value = iniparser_getstring(cfg->dict, key, NULL);
    if (value == NULL || value[0] == '\0') {
        return CV_ERR_CONFIG;
    }
    *out = value;
    return CV_OK;
}

cv_status_t cv_config_get_int(const cv_config_t *cfg, const char *key,
                              int def, int *out)
{
    const char *value;
    char *end = NULL;
    long v;

    if (cfg == NULL || key == NULL || out == NULL) {
        return CV_ERR_INVALID;
    }
    value = iniparser_getstring(cfg->dict, key, NULL);
    if (value == NULL) {
        *out = def;
        return CV_OK;
    }
    errno = 0;
    v = strtol(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0' ||
        v < INT_MIN || v > INT_MAX) {
        return CV_ERR_INVALID;
    }
    *out = (int)v;
    return CV_OK;
}

static int bool_value(const char *s, int *out)
{
    if (strcmp(s, "1") == 0 || strcmp(s, "true") == 0 ||
        strcmp(s, "TRUE") == 0 || strcmp(s, "yes") == 0 ||
        strcmp(s, "YES") == 0 || strcmp(s, "on") == 0 ||
        strcmp(s, "ON") == 0) {
        *out = 1;
        return 1;
    }
    if (strcmp(s, "0") == 0 || strcmp(s, "false") == 0 ||
        strcmp(s, "FALSE") == 0 || strcmp(s, "no") == 0 ||
        strcmp(s, "NO") == 0 || strcmp(s, "off") == 0 ||
        strcmp(s, "OFF") == 0) {
        *out = 0;
        return 1;
    }
    return 0;
}

cv_status_t cv_config_get_bool(const cv_config_t *cfg, const char *key,
                               int def, int *out)
{
    const char *value;

    if (cfg == NULL || key == NULL || out == NULL) {
        return CV_ERR_INVALID;
    }
    value = iniparser_getstring(cfg->dict, key, NULL);
    if (value == NULL) {
        *out = def;
        return CV_OK;
    }
    if (!bool_value(value, out)) {
        return CV_ERR_INVALID;
    }
    return CV_OK;
}

const char *cv_config_dir(const cv_config_t *cfg)
{
    return cfg != NULL && cfg->dir != NULL ? cfg->dir : "";
}

cv_status_t cv_config_resolve(const cv_config_t *cfg, const char *path,
                              char *out, size_t cap)
{
    int n;

    if (cfg == NULL || path == NULL || out == NULL || cap == 0) {
        return CV_ERR_INVALID;
    }
    if (cv_path_is_abs(path)) {
        n = snprintf(out, cap, "%s", path);
    } else {
        return cv_path_join(cfg->dir, path, out, cap);
    }
    if (n < 0 || (size_t)n >= cap) {
        return CV_ERR_INVALID;
    }
    return CV_OK;
}

static int section_match(const char *key, const char *prefix, size_t plen)
{
    return key != NULL && strncmp(key, prefix, plen) == 0;
}

int cv_config_section_count(const cv_config_t *cfg, const char *section)
{
    char prefix[128];
    size_t plen;
    unsigned i;
    int count = 0;

    if (cfg == NULL || section == NULL) {
        return 0;
    }
    snprintf(prefix, sizeof(prefix), "%s:", section);
    plen = strlen(prefix);
    for (i = 0; i < cfg->dict->n; ++i) {
        if (section_match(cfg->dict->key[i], prefix, plen)) {
            ++count;
        }
    }
    return count;
}

const char *cv_config_section_key(const cv_config_t *cfg, const char *section,
                                  int index)
{
    char prefix[128];
    size_t plen;
    unsigned i;
    int count = 0;

    if (cfg == NULL || section == NULL || index < 0) {
        return NULL;
    }
    snprintf(prefix, sizeof(prefix), "%s:", section);
    plen = strlen(prefix);
    for (i = 0; i < cfg->dict->n; ++i) {
        if (!section_match(cfg->dict->key[i], prefix, plen)) {
            continue;
        }
        if (count == index) {
            return cfg->dict->key[i] + plen;
        }
        ++count;
    }
    return NULL;
}

const char *cv_config_section_value(const cv_config_t *cfg,
                                    const char *section, int index)
{
    char prefix[128];
    size_t plen;
    unsigned i;
    int count = 0;

    if (cfg == NULL || section == NULL || index < 0) {
        return NULL;
    }
    snprintf(prefix, sizeof(prefix), "%s:", section);
    plen = strlen(prefix);
    for (i = 0; i < cfg->dict->n; ++i) {
        if (!section_match(cfg->dict->key[i], prefix, plen)) {
            continue;
        }
        if (count == index) {
            return cfg->dict->val[i];
        }
        ++count;
    }
    return NULL;
}
