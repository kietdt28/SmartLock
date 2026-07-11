#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UI_W   240
#define UI_H   320

typedef enum {
    SCREEN_HOME = 0,
    SCREEN_ADMIN_PIN,
    SCREEN_SETTINGS,
    SCREEN_MEMBER_INFO,
    SCREEN_MEMBER_DETAIL,                           
    SCREEN_ADD_MEMBER,
    SCREEN_ACCESS_LOG,
    SCREEN_NETWORK,
    SCREEN_LOCK_SETTINGS,
    SCREEN_SET_PIN,
    sSCREEN_SET_PIN,
    SCREEN_IRIS_TEST, 
} screen_id_t;

#define UI_MAX_FP 3 

typedef enum { UI_ROLE_MEMBER = 0, UI_ROLE_ADMIN } ui_role_t;


typedef struct {
    char      name[32];
    ui_role_t role;
    bool      has_fp;
    int       fp_count;
    int       fp_slots[UI_MAX_FP];       
    bool      has_card;   char card_uid[24];   
    bool      has_pin;
    bool      has_iris;
    unsigned  access_count;
    unsigned  last_access;                     
} ui_member_t;


void      ui_init(void);                       
void      ui_hooks_init(void);                
void      ui_nav_to(screen_id_t id, lv_scr_load_anim_t anim);
lv_obj_t *ui_camera_view(void);
void      ui_show_doorbell(void);
void      ui_notify_lock_state(bool locked);
void      ui_notify_enroll_progress(const char *msg);   
void      ui_notify_enroll_result(bool ok, const char *msg);


void      ui_hooks_set_link_state(bool ble_connected, bool wifi_connected);


void  ui_hook_get_datetime(char *time_buf, size_t time_len,
                           char *date_buf, size_t date_len);
bool  ui_hook_wifi_connected(void);
bool  ui_hook_ble_connected(void);

bool  ui_hook_is_locked(void);
void  ui_hook_unlock_now(void);
void  ui_hook_lock_now(void);



bool  ui_hook_check_admin_pin(const char *pin);   
void  ui_hook_set_admin_pin(const char *pin);      

 
int         ui_hook_member_count(void);
const char *ui_hook_member_name(int idx);          
const char *ui_hook_member_info(int idx);         
int         ui_hook_member_id(int idx);            
int         ui_hook_member_add(const char *name, ui_role_t role); 
bool        ui_hook_member_delete(int id);
void        ui_hook_member_set_pin(int id, const char *pin);
 
bool        ui_hook_member_get(int id, ui_member_t *out);
void        ui_hook_member_remove_fingerprint(int id);
void        ui_hook_member_remove_fingerprint_slot(int id, int slot);
void        ui_hook_member_remove_card(int id);
void        ui_hook_member_remove_pin(int id);
void        ui_hook_member_remove_iris(int id);

 
void        ui_hook_enroll_fingerprint(int user_id);
void        ui_hook_enroll_card(int user_id);

 
int         ui_hook_log_count(void);
const char *ui_hook_log_text(int idx);
 
void  ui_hook_wifi_scan(void);
void  ui_hook_ble_enable(bool en);

 
int   ui_hook_get_autolock(void);
void  ui_hook_set_autolock(int seconds);

 
bool  ui_hook_reset_system(void);
void indoor_display_show_iris_result(const char *title,
                                         float score, bool match,
                                          float threshold);
#ifdef __cplusplus
}
#endif