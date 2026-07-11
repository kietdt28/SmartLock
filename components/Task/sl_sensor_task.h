#pragma once
#include "sl_types.h"
#include "sl_pin.h"
#include "sl_as608.h"
#include "sl_pn532.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"


extern SemaphoreHandle_t g_db_mutex;
#define DB_LOCK()   xSemaphoreTake(g_db_mutex, pdMS_TO_TICKS(1000))
#define DB_UNLOCK() xSemaphoreGive(g_db_mutex)

esp_err_t sl_sensor_system_init(QueueHandle_t hsm_queue);

void sl_sensor_tasks_start(QueueHandle_t hsm_queue);
void sl_sensor_pause_auth(bool pause);


sl_err_t sl_cred_change_pin(uint8_t user_id, uint32_t timeout_ms);
sl_err_t sl_cred_change_fp(uint8_t user_id);
sl_err_t sl_cred_change_rfid(uint8_t user_id, uint32_t timeout_ms);
sl_err_t sl_cred_remove_all(uint8_t user_id);
bool sl_sensor_reinit_peripherals(void);