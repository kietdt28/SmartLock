#pragma once
#include "sl_types.h"


sl_err_t sl_settings_init(void);
sl_err_t sl_sysstate_init(void);
sl_err_t sl_auditlog_init(void);

const sl_settings_t* sl_settings_get(void);
sl_err_t sl_settings_save(const sl_settings_t *s);
sl_err_t sl_settings_reset_default(void);
sl_err_t sl_auditlog_append(sl_audit_event_t event, uint8_t user_id,
                              uint8_t extra, uint32_t timestamp);
sl_err_t sl_auditlog_read_recent(sl_audit_entry_t *out_arr,
                                  uint8_t n, uint8_t *out_count);
sl_err_t sl_auditlog_read_all(sl_audit_entry_t *out_arr,
                               uint8_t *out_count);
uint8_t sl_auditlog_count(void);
sl_err_t sl_sysstate_load(sl_sysstate_t *out);
sl_err_t sl_sysstate_save(const sl_sysstate_t *s);