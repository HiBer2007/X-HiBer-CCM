# -----------------------------------------------------------------------------
# X-HiBer-CCM —— STM32 CCM 高速内存驱动与分配器
#
# 依赖：X-HiBer-OS（核心 + OS 子系统）
# 用法：
#   add_subdirectory(submodules/X-HiBer-OS)
#   add_subdirectory(submodules/X-HiBer-CCM)
#   target_link_libraries(app PRIVATE xhiber_ccm)
# -----------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.20)

project(X-HiBer-CCM VERSION 0.1.0 LANGUAGES C CXX ASM)

set(XH_CCM_LIB_TYPE "STATIC" CACHE STRING "xhiber_ccm library type: STATIC or OBJECT")
set_property(CACHE XH_CCM_LIB_TYPE PROPERTY STRINGS STATIC OBJECT)

# HAL 版本：1 = STM32Cube HAL（现役），2 = 下一代 HAL（预留，暂不可用）
set(XH_HAL_VERSION "1" CACHE STRING "STM32 HAL version: 1 or 2")
set_property(CACHE XH_HAL_VERSION PROPERTY STRINGS 1 2)

if(NOT XH_CCM_LIB_TYPE MATCHES "^(STATIC|OBJECT)$")
    message(FATAL_ERROR "X-HiBer-CCM: XH_CCM_LIB_TYPE must be STATIC or OBJECT")
endif()

if(NOT XH_HAL_VERSION STREQUAL "1" AND NOT XH_HAL_VERSION STREQUAL "2")
    message(FATAL_ERROR "X-HiBer-CCM: XH_HAL_VERSION must be 1 or 2")
endif()

add_library(xhiber_ccm ${XH_CCM_LIB_TYPE}
    ${CMAKE_CURRENT_SOURCE_DIR}/src/module/xh_ccm.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/module/xh_ccm_tlsf.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/bsp/hal${XH_HAL_VERSION}/xh_ccm_bsp.cpp
)

add_library(XH::ccm ALIAS xhiber_ccm)

target_include_directories(xhiber_ccm PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_include_directories(xhiber_ccm PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/bsp
)

target_link_libraries(xhiber_ccm PUBLIC xhiber_os)
# 若宿主工程提供 stm32cubemx 接口目标（STM32CubeMX 生成的工程），
# 自动继承其包含路径与编译宏（FreeRTOS / CMSIS / HAL 头文件）。
# 同时编入启动级 ASM 助手（CCM 指令段搬运，无 libc 依赖）。
if(TARGET stm32cubemx)
    target_link_libraries(xhiber_ccm PRIVATE stm32cubemx)
    if(XH_HAL_VERSION STREQUAL "1")
        target_sources(xhiber_ccm PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/bsp/hal1/xh_ccm_init.s
        )
    endif()
    # CMAKE_CURRENT_SOURCE_DIR is this library's own source dir, resolved by
    # CMake at configure time -- not a hardcoded path. Add it to the linker
    # search path so the project .ld's `INCLUDE "xh_ccm_stm32f4.ldi"` resolves.
    message(STATUS "X-HiBer-CCM: MCU project detected -- linker fragment: "
                   "ld/xh_ccm_stm32f4.ldi (INCLUDE it from the project .ld, "
                   "add -L${CMAKE_CURRENT_SOURCE_DIR}/ld to link options)")
endif()

set_target_properties(xhiber_ccm PROPERTIES
    C_STANDARD 23
    C_STANDARD_REQUIRED ON
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE OFF
)

target_compile_definitions(xhiber_ccm PUBLIC
    XH_HAL_VERSION=${XH_HAL_VERSION}
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(xhiber_ccm PRIVATE -Wall -Wextra)
endif()
