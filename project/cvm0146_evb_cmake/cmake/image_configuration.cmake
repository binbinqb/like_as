set(LIKEAS_APP_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/app.conf" CACHE FILEPATH "App and AppB Kconfig input")
set(LIKEAS_BOOT_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/boot.conf" CACHE FILEPATH "Boot Kconfig input")
set(LIKEAS_APP_CONFIG_FRAGMENT "" CACHE FILEPATH "Overrides for the App and AppB Kconfig input")
if(LIKEAS_IMAGE STREQUAL "Boot")
    set(image_config "${LIKEAS_BOOT_CONFIG}")
else()
    set(image_config "${LIKEAS_APP_CONFIG}")
endif()
get_filename_component(image_config "${image_config}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(kconfig_args --config "${image_config}")
set(kconfig_inputs "${image_config}")
if(LIKEAS_APP_CONFIG_FRAGMENT AND NOT LIKEAS_IMAGE STREQUAL "Boot")
    get_filename_component(fragment "${LIKEAS_APP_CONFIG_FRAGMENT}" ABSOLUTE
        BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    list(APPEND kconfig_args --fragment "${fragment}")
    list(APPEND kconfig_inputs "${fragment}")
endif()
set(KCONFIG_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kconfig")
set(bridge "${REPO_ROOT}/tools/menuconfig/kconfig_bridge.py")
file(GLOB_RECURSE module_kconfigs CONFIGURE_DEPENDS "${REPO_ROOT}/src/*Kconfig*")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${REPO_ROOT}/Kconfig" ${module_kconfigs} ${kconfig_inputs} "${bridge}")
execute_process(
    COMMAND "${Python3_EXECUTABLE}" -B "${bridge}" generate
        ${kconfig_args} --output-dir "${KCONFIG_OUTPUT}/resolved"
    WORKING_DIRECTORY "${REPO_ROOT}"
    COMMAND_ERROR_IS_FATAL ANY)
foreach(output IN ITEMS autoconf.h modules.env)
    configure_file("${KCONFIG_OUTPUT}/resolved/${output}" "${KCONFIG_OUTPUT}/${output}" COPYONLY)
endforeach()
file(STRINGS "${KCONFIG_OUTPUT}/modules.env" kconfig_entries)
foreach(entry IN LISTS kconfig_entries)
    if(entry MATCHES "^LIKEAS_(PLATFORM|MODULES|FEATURES)=(.*)$")
        string(REPLACE "," ";" "LIKEAS_${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
    endif()
endforeach()
if(NOT LIKEAS_PLATFORM STREQUAL "cvm0146")
    message(FATAL_ERROR "${LIKEAS_IMAGE} requires CONFIG_PLATFORM_CVM0146=y")
endif()
# These capabilities are called by the existing App runtime or its configuration tables.
set(required_features can gpio storage flash update)
if(LIKEAS_IMAGE STREQUAL "Boot")
    foreach(feature IN LISTS LIKEAS_FEATURES)
        if(NOT feature IN_LIST required_features)
            string(TOUPPER "${feature}" symbol)
            message(FATAL_ERROR "Boot does not provide CONFIG_FEATURE_${symbol}")
        endif()
    endforeach()
    set(boot_modules CAN DIO PORT NVM MEMENGINE CANIF CANTP PDUR DCM DET)
    foreach(module IN LISTS LIKEAS_MODULES)
        if(NOT module IN_LIST boot_modules)
            message(FATAL_ERROR "Boot does not provide CONFIG_MODULE_${module}")
        endif()
    endforeach()
else()
    list(APPEND required_features adc_pwm io timer)
endif()
foreach(feature IN LISTS required_features)
    if(NOT feature IN_LIST LIKEAS_FEATURES)
        string(TOUPPER "${feature}" symbol)
        message(FATAL_ERROR "${LIKEAS_IMAGE} requires CONFIG_FEATURE_${symbol}=y")
    endif()
endforeach()

set(board_json "${APP_PROJECT}/config/Board/Board.json")
file(GLOB_RECURSE generator_inputs CONFIGURE_DEPENDS
    "${REPO_ROOT}/tools/generator/*.py" "${REPO_ROOT}/tools/generator/templates/*")
set(generator "${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_app_config.py")
set(BOARD_GEN "${CMAKE_CURRENT_BINARY_DIR}/generated/Board/GEN")
set(BOARD_C_SOURCES "${BOARD_GEN}/Board_Cfg.c" "${BOARD_GEN}/IoHwAb_Cfg.c" "${BOARD_GEN}/Mux_Cfg.c")
set(board_outputs ${BOARD_C_SOURCES}
    "${BOARD_GEN}/Board_Cfg.h" "${BOARD_GEN}/IoHwAb_Cfg.h" "${BOARD_GEN}/Mux_Cfg.h"
    "${BOARD_GEN}/Rte_Ports.h" "${BOARD_GEN}/Rte_Schedule.h")

add_custom_command(OUTPUT ${board_outputs}
    COMMAND "${Python3_EXECUTABLE}" -B "${generator}" "${REPO_ROOT}/tools" Board
        "${board_json}" "${BOARD_GEN}/.."
    DEPENDS "${board_json}" "${generator}" ${generator_inputs}
    VERBATIM)
if("SHELL" IN_LIST LIKEAS_MODULES)
    set(shell_json "${APP_DIR}/config/Shell/Shell.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shell_json}")
    file(READ "${shell_json}" shell_config)
    string(JSON command_count ERROR_VARIABLE command_error LENGTH "${shell_config}" disabledCmds)
    if(NOT command_error STREQUAL "NOTFOUND")
        message(FATAL_ERROR "Invalid Shell.json disabledCmds: ${command_error}")
    endif()
    set(SHELL_COMMAND_DEFINES)
    if(command_count GREATER 0)
        math(EXPR command_last "${command_count} - 1")
        foreach(index RANGE ${command_last})
            string(JSON command_name GET "${shell_config}" disabledCmds ${index})
            if(NOT command_name MATCHES "^[a-zA-Z0-9_]+$")
                message(FATAL_ERROR "Invalid Shell.json command name: ${command_name}")
            endif()
            string(TOUPPER "${command_name}" command_name)
            list(APPEND SHELL_COMMAND_DEFINES "SH_DISABLE_CMD_${command_name}")
        endforeach()
    endif()

    set(SHELL_GEN "${CMAKE_CURRENT_BINARY_DIR}/generated/Shell/GEN")
    set(SHELL_C_SOURCE "${SHELL_GEN}/Shell_Cfg.c")
    set(shell_outputs "${SHELL_C_SOURCE}" "${SHELL_GEN}/Shell_Cfg.h")
    add_custom_command(OUTPUT ${shell_outputs}
        COMMAND "${Python3_EXECUTABLE}" -B "${generator}" "${REPO_ROOT}/tools" Shell
            "${shell_json}" "${SHELL_GEN}/.."
        DEPENDS "${shell_json}" "${generator}" ${generator_inputs}
        VERBATIM)
endif()

# The existing synchronizer owns the tracked communication files and its lock.
# Ninja owns only this stamp, so cleaning does not remove tracked configuration.
set(communication_dir "${APP_PROJECT}/config")
file(GLOB communication_dbcs CONFIGURE_DEPENDS "${communication_dir}/dbc/*.dbc")
set(communication_inputs
    ${communication_dbcs}
    "${communication_dir}/Can/Can.json" "${communication_dir}/CanIf/CanIf.json"
    "${communication_dir}/PduR/PduR.json" "${communication_dir}/Com/Com.json")
foreach(file IN ITEMS Can_Cfg.c CanIf_Cfg.c CanIf_Cfg.h PduR_Cfg.c PduR_Cfg.h Com_Cfg.c Com_Cfg.h)
    list(APPEND communication_inputs "${communication_dir}/${file}")
endforeach()
set(COMMUNICATION_STAMP "${CMAKE_CURRENT_BINARY_DIR}/generated/communication.stamp")
add_custom_command(OUTPUT "${COMMUNICATION_STAMP}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND "${CMAKE_COMMAND}" -E env
        --unset=LIKEAS_CFG_DIR "LIKEAS_PROJECT=cvm0146_evb"
        "LIKEAS_GEN_DB=${CMAKE_CURRENT_BINARY_DIR}/generated/communication.gendb"
        "${Python3_EXECUTABLE}" -B "${REPO_ROOT}/tools/config.py" sync
    COMMAND "${CMAKE_COMMAND}" -E touch "${COMMUNICATION_STAMP}"
    DEPENDS ${communication_inputs} ${generator_inputs}
        "${REPO_ROOT}/tools/config.py" "${REPO_ROOT}/tools/gen_gate.py"
        "${REPO_ROOT}/tools/sync_can.py" "${REPO_ROOT}/tools/sync_canif.py"
        "${REPO_ROOT}/tools/sync_pdur.py" "${REPO_ROOT}/tools/can_table_check.py"
        "${REPO_ROOT}/tools/a4_gen_check.py"
    WORKING_DIRECTORY "${REPO_ROOT}"
    VERBATIM)

add_custom_target(firmware_configuration DEPENDS
    ${board_outputs} ${shell_outputs} "${COMMUNICATION_STAMP}")
if(NOT LIKEAS_IMAGE STREQUAL "Boot")
    add_custom_target(app_configuration)
    add_dependencies(app_configuration firmware_configuration)
endif()
