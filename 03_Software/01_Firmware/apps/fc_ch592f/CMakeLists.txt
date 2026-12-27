option(C2_FC_ENABLE_ELRS "Allow CRSF to take over the Studio UART" OFF)

add_c2_firmware(c2_fc_ch592f
    SOURCES
        ${CMAKE_SOURCE_DIR}/bsp/board_fc_v2/hal_motor_fc.c
        ${CMAKE_SOURCE_DIR}/bsp/board_fc_v2/hal_ws2812_fc.c
        ${CMAKE_SOURCE_DIR}/bsp/board_fc_v2/hal_fc_periph.c
        fc_config.c
        imu/bmi270.c
        imu/imu_manager.c
        ahrs/mahony_ahrs.c
        control/flight_ctrl.c
        link/rx_manager.c
        led/ws2812_effects.c
        state/fc_state.c
        main.c
    INCLUDES
        ${CMAKE_SOURCE_DIR}/bsp/board_fc_v2
        ${CMAKE_CURRENT_SOURCE_DIR}
    DEFINES
        C2_TARGET_FC=1
        C2_FC_ENABLE_ELRS=$<BOOL:${C2_FC_ENABLE_ELRS}>
)

# Enable float formatting/parsing in newlib-nano for WebSerial JSON telemetry & CLI
target_link_options(c2_fc_ch592f PRIVATE -Wl,-u,_printf_float -Wl,-u,_scanf_float)
