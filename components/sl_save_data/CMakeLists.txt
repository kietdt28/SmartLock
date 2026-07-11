idf_component_register(
    SRCS "./src/sl_db_modules.c" "./src/sl_nvs.c" "./src/sl_userdb.c" 
    INCLUDE_DIRS "./include"
    REQUIRES log nvs_flash
)