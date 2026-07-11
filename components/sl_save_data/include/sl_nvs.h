#pragma once

#include "sl_types.h"
#include "nvs_flash.h"
#include "nvs.h"


sl_err_t sl_nvs_init(void);
sl_err_t sl_nvs_write_blob(const char *ns, const char *key,
                            const void *data, size_t size);

sl_err_t sl_nvs_read_blob(const char *ns, const char *key,
                           void *out, size_t size);
sl_err_t sl_nvs_write_u8(const char *ns, const char *key, uint8_t val);

sl_err_t sl_nvs_read_u8(const char *ns, const char *key, uint8_t *out);

sl_err_t sl_nvs_write_u32(const char *ns, const char *key, uint32_t val);

sl_err_t sl_nvs_read_u32(const char *ns, const char *key, uint32_t *out);
sl_err_t sl_nvs_erase_key(const char *ns, const char *key);
sl_err_t sl_nvs_erase_kedd(const char *ns, const char *key);

