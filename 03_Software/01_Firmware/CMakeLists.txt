cmake_minimum_required(VERSION 3.20)
project(C2_CH592_Firmware C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------------------------
# Detect GCC version & WCH-Interrupt-fast support automatically
# ---------------------------------------------------------------------------
if(CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL "12.0")
    set(CH592_MARCH "rv32imac_zicsr_zifencei")
else()
    set(CH592_MARCH "rv32imac")
endif()

# Probe whether this GCC supports WCH's proprietary interrupt("WCH-Interrupt-fast")
set(_WCH_FAST_TEST_SRC "${CMAKE_BINARY_DIR}/wch_fast_probe.c")
file(WRITE "${_WCH_FAST_TEST_SRC}"
    "__attribute__((interrupt(\"WCH-Interrupt-fast\"))) void probe_isr(void) {}\n"
)
execute_process(
    COMMAND "${CMAKE_C_COMPILER}" -march=${CH592_MARCH} -mabi=ilp32 -Werror -c "${_WCH_FAST_TEST_SRC}" -o "${CMAKE_BINARY_DIR}/wch_fast_probe.o"
    RESULT_VARIABLE _WCH_FAST_RC
    OUTPUT_QUIET ERROR_QUIET
)
if(_WCH_FAST_RC EQUAL 0)
    message(STATUS "Compiler supports WCH-Interrupt-fast (hardware stacking enabled)")
    set(CH592_INT_FLAGS "")
else()
    message(STATUS "Standard upstream RISC-V GCC detected -> enabling -DINT_SOFT (software ISR stacking)")
    set(CH592_INT_FLAGS "-DINT_SOFT")
endif()

# ---------------------------------------------------------------------------
# Paths to WCH CH592 EVT SDK
# ---------------------------------------------------------------------------
set(CH592_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ch59x_evt")
set(CH592_LD_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/bsp/ch592_core/ch592_flash.ld")

# Common compile & link flags matching LIBCH59xBLE.a (QingKe V4C RV32IMAC, no FPU)
set(CH592_COMMON_FLAGS
    -march=${CH592_MARCH}
    -mabi=ilp32
    -mcmodel=medany
    -msmall-data-limit=8
    -mno-save-restore
    -Os
    -g3
    -gdwarf-4
    -fmessage-length=0
    -fsigned-char
    -ffunction-sections
    -fdata-sections
    -fno-common
    -Wall
    -Wextra
    -Wno-unused-parameter
    -Wno-missing-field-initializers
    ${CH592_INT_FLAGS}
)

# Mandatory hardware-locked global definitions (NO DCDC inductor, NO 32.768kHz XTAL)
set(CH592_HW_DEFINES
    FREQ_SYS=60000000
    DCDC_ENABLE=0
    CLK_OSC32K=1
    HAL_KEY=0
    HAL_LED=0
    BLE_SNV=0
    BLE_MEMHEAP_SIZE=6144
    BLE_BUFF_MAX_LEN=64
    BLE_BUFF_NUM=4
    BLE_TX_NUM_EVENT=1
    BLE_TX_POWER=LL_TX_PWR_9_DBM
    PERIPHERAL_MAX_CONNECTION=1
    CENTRAL_MAX_CONNECTION=0
)

# ---------------------------------------------------------------------------
# WCH CH592 StdPeriph + BLE/RF HAL Interface Library
# ---------------------------------------------------------------------------
set(WCH_STDPERIPH_SRCS
    "${CH592_SDK_DIR}/SRC/RVMSIS/core_riscv.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_adc.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_clk.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_flash.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_gpio.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_pwm.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_pwr.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_spi0.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_sys.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_timer0.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_timer1.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_timer2.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_timer3.c"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/CH59x_uart1.c"
    "${CH592_SDK_DIR}/BLE/HAL/MCU.c"
    "${CH592_SDK_DIR}/BLE/HAL/RTC.c"
    "${CH592_SDK_DIR}/BLE/HAL/SLEEP.c"
)

add_library(ch592_sdk STATIC ${WCH_STDPERIPH_SRCS})
target_include_directories(ch592_sdk PUBLIC
    "${CH592_SDK_DIR}/SRC/RVMSIS"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/inc"
    "${CH592_SDK_DIR}/BLE/LIB"
    "${CH592_SDK_DIR}/BLE/HAL/include"
)
target_compile_options(ch592_sdk PRIVATE
    ${CH592_COMMON_FLAGS}
    -Wno-sign-compare
    -Wno-unused-variable
    -Wno-unused-but-set-variable
    -Wno-pointer-sign
    -Wno-implicit-function-declaration
    -Wno-parentheses
)
target_compile_definitions(ch592_sdk PUBLIC ${CH592_HW_DEFINES})
target_link_libraries(ch592_sdk PUBLIC
    "${CH592_SDK_DIR}/BLE/LIB/LIBCH59xBLE.a"
    "${CH592_SDK_DIR}/SRC/StdPeriphDriver/libISP592.a"
)

# ---------------------------------------------------------------------------
# Shared Common Library (Protocol, Fixed-Point Math, Filters, Scheduler, KV)
# ---------------------------------------------------------------------------
add_library(c2_common STATIC
    common/math/fp_math.c
    common/math/filter.c
    common/protocol/rf_protocol.c
    common/protocol/crsf_protocol.c
    common/protocol/msp_cli.c
    common/core/ringbuf.c
    common/core/scheduler.c
    common/core/kv_store.c
    bsp/ch592_core/ch592_core.c
)
target_include_directories(c2_common PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
    "${CMAKE_CURRENT_SOURCE_DIR}/bsp/ch592_core"
)
target_compile_options(c2_common PRIVATE ${CH592_COMMON_FLAGS})
target_link_libraries(c2_common PUBLIC ch592_sdk)

# ---------------------------------------------------------------------------
# Helper Macro to Define CH592 Firmware Target (.elf + .hex + .bin + size)
# ---------------------------------------------------------------------------
function(add_c2_firmware TARGET_NAME)
    cmake_parse_arguments(FW "" "" "SOURCES;INCLUDES;DEFINES" ${ARGN})

    add_executable(${TARGET_NAME}
        "${CMAKE_SOURCE_DIR}/bsp/ch592_core/startup_ch592_c2.S"
        "${CH592_SDK_DIR}/BLE/LIB/ble_task_scheduler.S"
        ${FW_SOURCES}
    )
    set_target_properties(${TARGET_NAME} PROPERTIES SUFFIX ".elf")
    target_include_directories(${TARGET_NAME} PRIVATE ${FW_INCLUDES})
    target_compile_definitions(${TARGET_NAME} PRIVATE ${FW_DEFINES})
    target_compile_options(${TARGET_NAME} PRIVATE ${CH592_COMMON_FLAGS})
    target_link_libraries(${TARGET_NAME} PRIVATE c2_common m)

    target_link_options(${TARGET_NAME} PRIVATE
        -march=${CH592_MARCH}
        -mabi=ilp32
        -mcmodel=medany
        -msmall-data-limit=8
        -mno-save-restore
        -nostartfiles
        -T "${CH592_LD_SCRIPT}"
        -Wl,-u,BB_IRQHandler
        -Wl,-u,LLE_IRQHandler
        -Wl,-u,RTC_IRQHandler
        -Wl,-u,Ecall_M_Mode_Handler
        -Wl,--gc-sections
        -Wl,--print-memory-usage
        -Wl,-Map=${CMAKE_BINARY_DIR}/${TARGET_NAME}.map
        --specs=nano.specs
        --specs=nosys.specs
    )

    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND "${CMAKE_OBJCOPY}" -O ihex --gap-fill=0x00 $<TARGET_FILE:${TARGET_NAME}> "${CMAKE_BINARY_DIR}/${TARGET_NAME}.hex"
        COMMAND "${CMAKE_OBJCOPY}" -O binary $<TARGET_FILE:${TARGET_NAME}> "${CMAKE_BINARY_DIR}/${TARGET_NAME}.bin"
        COMMAND "${CMAKE_SIZE}" --format=berkeley $<TARGET_FILE:${TARGET_NAME}>
        COMMENT "Generating ${TARGET_NAME}.hex / .bin and checking CH592 Flash/RAM usage"
    )
endfunction()

# ---------------------------------------------------------------------------
# Firmware Targets: Flight Controller (CH592F) & Remote Controller (CH592X)
# ---------------------------------------------------------------------------
add_subdirectory(apps/fc_ch592f)
add_subdirectory(apps/rc_ch592x)
