idf_component_register(
    SRCS         "main.cpp" "ui.cpp" "chess.cpp" "ai.cpp" "save.cpp"
    INCLUDE_DIRS "."
    REQUIRES     nvs_flash esp_timer app_update esp_partition esp_app_format
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
