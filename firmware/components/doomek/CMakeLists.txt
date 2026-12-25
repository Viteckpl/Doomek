idf_component_register(SRCS grid.c runner.c combat.c bot.c INCLUDE_DIRS include PRIV_INCLUDE_DIRS . REQUIRES prboom esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -fwrapv -fno-strict-aliasing)
