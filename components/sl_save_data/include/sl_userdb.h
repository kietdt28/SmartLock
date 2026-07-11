#pragma once
#include "sl_types.h"


sl_err_t sl_userdb_init(void);

sl_err_t sl_userdb_add(sl_user_t *user);
sl_err_t sl_userdb_delete(uint8_t id);
sl_err_t sl_userdb_update(const sl_user_t *user);

sl_err_t sl_userdb_find_by_id(uint8_t id, sl_user_t *out);
sl_err_t sl_userdb_find_by_fp(uint16_t fp_slot_id, sl_user_t *out);
sl_err_t sl_userdb_find_by_rfid(const uint8_t *uid, uint8_t uid_len,
                                 sl_user_t *out);
sl_err_t sl_userdb_find_by_pin(const uint8_t *pin_hash, sl_user_t *out);

uint8_t  sl_userdb_count(void);
bool     sl_userdb_is_full(void);
bool     sl_userdb_has_admin(void);

sl_err_t sl_userdb_get_all(sl_user_t *out_arr, uint8_t *out_count);
sl_err_t sl_userdb_record_access(uint8_t id, bool success,
                                  uint32_t timestamp);
void sl_userdb_dump(void);
