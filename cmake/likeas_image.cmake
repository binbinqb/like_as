# 固件镜像机制：Kconfig 求值、板级/Shell 生成、通信同步、目标创建与链接。
#
# 工程（app / boot）只声明"编什么"：源文件、槽位、链接脚本、配置输入。
# "怎么编"——编译选项、链接选项、产物命名、s19 生成——全部在本文件里，
# 改一次对所有工程生效，不会出现两份逐字相同却各自演化的段落。
#
# 调用顺序：
#   1. likeas_kconfig(...)        功能开关 → autoconf.h / modules.env
#   2. likeas_configuration(...)  板级与 Shell 生成 + 通信同步 → firmware_configuration
#   3. likeas_image_begin(...)    创建可执行目标、统一编译选项
#   4. （工程在此加源文件、包含目录、模块）
#   5. likeas_image_end(...)      编译宏、链接选项、map、s19
include_guard(GLOBAL)

include("${REPO_ROOT}/src/infras/cmake/image_module.cmake")

# ---------------------------------------------------------------------------
# likeas_kconfig(IMAGE <名> CONFIG <路径> [FRAGMENT <路径>] [PLATFORM <名>]
#                [REQUIRE_FEATURES ...] [ALLOWED_FEATURES ...] [ALLOWED_MODULES ...])
#
# 输出（PARENT_SCOPE）：KCONFIG_OUTPUT、LIKEAS_PLATFORM、LIKEAS_MODULES、LIKEAS_FEATURES
# ---------------------------------------------------------------------------
function(likeas_kconfig)
	cmake_parse_arguments(K ""
		"IMAGE;CONFIG;FRAGMENT;PLATFORM"
		"REQUIRE_FEATURES;ALLOWED_FEATURES;ALLOWED_MODULES"
		${ARGN})
	if(NOT K_CONFIG)
		message(FATAL_ERROR "likeas_kconfig: 缺少 CONFIG <Kconfig 输入文件>")
	endif()

	set(kconfig_args --config "${K_CONFIG}")
	set(kconfig_inputs "${K_CONFIG}")
	if(K_FRAGMENT)
		list(APPEND kconfig_args --fragment "${K_FRAGMENT}")
		list(APPEND kconfig_inputs "${K_FRAGMENT}")
	endif()

	set(output "${CMAKE_CURRENT_BINARY_DIR}/kconfig")
	set(bridge "${REPO_ROOT}/tools/build/kconfig_bridge.py")
	file(GLOB_RECURSE module_kconfigs CONFIGURE_DEPENDS "${REPO_ROOT}/src/*Kconfig*")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
		"${REPO_ROOT}/Kconfig" ${module_kconfigs} ${kconfig_inputs} "${bridge}")
	execute_process(
		COMMAND "${Python3_EXECUTABLE}" -B "${bridge}" generate
			${kconfig_args} --output-dir "${output}/resolved"
		WORKING_DIRECTORY "${REPO_ROOT}"
		COMMAND_ERROR_IS_FATAL ANY)
	foreach(name IN ITEMS autoconf.h modules.env)
		configure_file("${output}/resolved/${name}" "${output}/${name}" COPYONLY)
	endforeach()

	file(STRINGS "${output}/modules.env" kconfig_entries)
	set(platform "")
	set(modules "")
	set(features "")
	foreach(entry IN LISTS kconfig_entries)
		if(entry MATCHES "^LIKEAS_PLATFORM=(.*)$")
			set(platform "${CMAKE_MATCH_1}")
		elseif(entry MATCHES "^LIKEAS_MODULES=(.*)$")
			set(modules "${CMAKE_MATCH_1}")
		elseif(entry MATCHES "^LIKEAS_FEATURES=(.*)$")
			set(features "${CMAKE_MATCH_1}")
		endif()
	endforeach()
	string(REPLACE "," ";" modules "${modules}")
	string(REPLACE "," ";" features "${features}")

	if(K_PLATFORM AND NOT platform STREQUAL K_PLATFORM)
		message(FATAL_ERROR "${K_IMAGE} requires CONFIG_PLATFORM_${K_PLATFORM}=y")
	endif()
	foreach(feature IN LISTS K_REQUIRE_FEATURES)
		if(NOT feature IN_LIST features)
			string(TOUPPER "${feature}" symbol)
			message(FATAL_ERROR "${K_IMAGE} requires CONFIG_FEATURE_${symbol}=y")
		endif()
	endforeach()
	# 配置里出现但不在白名单内的功能/模块，说明工程与配置不匹配。
	foreach(feature IN LISTS features)
		if(K_ALLOWED_FEATURES AND NOT feature IN_LIST K_ALLOWED_FEATURES)
			string(TOUPPER "${feature}" symbol)
			message(FATAL_ERROR "${K_IMAGE} does not provide CONFIG_FEATURE_${symbol}")
		endif()
	endforeach()
	foreach(module IN LISTS modules)
		if(K_ALLOWED_MODULES AND NOT module IN_LIST K_ALLOWED_MODULES)
			message(FATAL_ERROR "${K_IMAGE} does not provide CONFIG_MODULE_${module}")
		endif()
	endforeach()

	set(KCONFIG_OUTPUT "${output}" PARENT_SCOPE)
	set(LIKEAS_PLATFORM "${platform}" PARENT_SCOPE)
	set(LIKEAS_MODULES "${modules}" PARENT_SCOPE)
	set(LIKEAS_FEATURES "${features}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# likeas_configuration(<项目目录> [SHELL_JSON <路径>])
#
# 产出 firmware_configuration 目标；输出（PARENT_SCOPE）：
#   BOARD_GEN、BOARD_C_SOURCES、SHELL_GEN、SHELL_C_SOURCE、SHELL_COMMAND_DEFINES
# ---------------------------------------------------------------------------
function(likeas_configuration project_dir)
	cmake_parse_arguments(C "" "SHELL_JSON" "" ${ARGN})

	set(generator "${REPO_ROOT}/tools/build/generate_config.py")
	file(GLOB_RECURSE generator_inputs CONFIGURE_DEPENDS
		"${REPO_ROOT}/tools/generator/*.py" "${REPO_ROOT}/tools/generator/templates/*")

	set(board_json "${project_dir}/config/Board/Board.json")
	set(board_gen "${CMAKE_CURRENT_BINARY_DIR}/generated/Board/GEN")
	set(board_sources
		"${board_gen}/Board_Cfg.c" "${board_gen}/IoHwAb_Cfg.c" "${board_gen}/Mux_Cfg.c")
	set(board_outputs ${board_sources}
		"${board_gen}/Board_Cfg.h" "${board_gen}/IoHwAb_Cfg.h" "${board_gen}/Mux_Cfg.h"
		"${board_gen}/Rte_Ports.h" "${board_gen}/Rte_Schedule.h")
	add_custom_command(OUTPUT ${board_outputs}
		COMMAND "${Python3_EXECUTABLE}" -B "${generator}" "${REPO_ROOT}/tools" Board
			"${board_json}" "${board_gen}/.."
		DEPENDS "${board_json}" "${generator}" ${generator_inputs}
		VERBATIM)

	set(shell_gen "")
	set(shell_sources "")
	set(shell_defines "")
	if(C_SHELL_JSON AND "SHELL" IN_LIST LIKEAS_MODULES)
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${C_SHELL_JSON}")
		file(READ "${C_SHELL_JSON}" shell_config)
		string(JSON command_count ERROR_VARIABLE command_error LENGTH "${shell_config}" disabledCmds)
		if(NOT command_error STREQUAL "NOTFOUND")
			message(FATAL_ERROR "Invalid Shell.json disabledCmds: ${command_error}")
		endif()
		if(command_count GREATER 0)
			math(EXPR command_last "${command_count} - 1")
			foreach(index RANGE ${command_last})
				string(JSON command_name GET "${shell_config}" disabledCmds ${index})
				if(NOT command_name MATCHES "^[a-zA-Z0-9_]+$")
					message(FATAL_ERROR "Invalid Shell.json command name: ${command_name}")
				endif()
				string(TOUPPER "${command_name}" command_name)
				list(APPEND shell_defines "SH_DISABLE_CMD_${command_name}")
			endforeach()
		endif()
		set(shell_gen "${CMAKE_CURRENT_BINARY_DIR}/generated/Shell/GEN")
		set(shell_sources "${shell_gen}/Shell_Cfg.c")
		add_custom_command(OUTPUT ${shell_sources} "${shell_gen}/Shell_Cfg.h"
			COMMAND "${Python3_EXECUTABLE}" -B "${generator}" "${REPO_ROOT}/tools" Shell
				"${C_SHELL_JSON}" "${shell_gen}/.."
			DEPENDS "${C_SHELL_JSON}" "${generator}" ${generator_inputs}
			VERBATIM)
	endif()

	# 通信参数同步仍由 tools/config/config.py 持有锁与入库产物，Ninja 只认这个 stamp。
	set(communication_dir "${project_dir}/config")
	file(GLOB communication_dbcs CONFIGURE_DEPENDS "${communication_dir}/dbc/*.dbc")
	set(communication_inputs
		${communication_dbcs}
		"${communication_dir}/Can/Can.json" "${communication_dir}/CanIf/CanIf.json"
		"${communication_dir}/PduR/PduR.json" "${communication_dir}/Com/Com.json")
	foreach(file IN ITEMS Can_Cfg.c CanIf_Cfg.c CanIf_Cfg.h PduR_Cfg.c PduR_Cfg.h Com_Cfg.c Com_Cfg.h)
		list(APPEND communication_inputs "${communication_dir}/${file}")
	endforeach()
	set(communication_stamp "${CMAKE_CURRENT_BINARY_DIR}/generated/communication.stamp")
	add_custom_command(OUTPUT "${communication_stamp}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
		COMMAND "${CMAKE_COMMAND}" -E env
			--unset=LIKEAS_CFG_DIR "LIKEAS_PROJECT=cvm0146_evb"
			"LIKEAS_GEN_DB=${CMAKE_CURRENT_BINARY_DIR}/generated/communication.gendb"
			"${Python3_EXECUTABLE}" -B "${REPO_ROOT}/tools/config/config.py" sync
		COMMAND "${CMAKE_COMMAND}" -E touch "${communication_stamp}"
		DEPENDS ${communication_inputs} ${generator_inputs}
			"${REPO_ROOT}/tools/config/config.py" "${REPO_ROOT}/tools/config/gen_gate.py"
			"${REPO_ROOT}/tools/config/sync_can.py" "${REPO_ROOT}/tools/config/sync_canif.py"
			"${REPO_ROOT}/tools/config/sync_pdur.py" "${REPO_ROOT}/tools/config/can_table_check.py"
			"${REPO_ROOT}/tools/checks/a4_gen_check.py"
		WORKING_DIRECTORY "${REPO_ROOT}"
		VERBATIM)
	add_custom_target(firmware_configuration DEPENDS
		${board_outputs} ${shell_sources} "${communication_stamp}")

	set(LIKEAS_IMAGE_CONFIG_DEPENDS "${communication_stamp}" PARENT_SCOPE)
	set(BOARD_GEN "${board_gen}" PARENT_SCOPE)
	set(BOARD_C_SOURCES "${board_sources}" PARENT_SCOPE)
	set(SHELL_GEN "${shell_gen}" PARENT_SCOPE)
	set(SHELL_C_SOURCE "${shell_sources}" PARENT_SCOPE)
	set(SHELL_COMMAND_DEFINES "${shell_defines}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# likeas_image_begin(<目标> LINKER <链接脚本> C_FLAGS "<C 编译选项>")
#   OPTIMIZE 的位置由 C_FLAGS 决定：boot 把 -Os 放在同一串里，保持原样传入。
# ---------------------------------------------------------------------------
function(likeas_image_begin target)
	cmake_parse_arguments(B "" "LINKER" "C_FLAGS" ${ARGN})
	if(NOT B_LINKER)
		message(FATAL_ERROR "likeas_image_begin(${target}): 需要 LINKER <链接脚本>")
	endif()
	get_filename_component(linker "${B_LINKER}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

	add_executable(${target})
	set_target_properties(${target} PROPERTIES SUFFIX ".exe")
	# 每个 C 选项单独包一层 genex：把它整串塞进一个 genex 时 CMake 不会按
	# 分号拆成多个编译参数，-ffunction-sections 会静默丢失，进而让
	# --gc-sections 退化成整目标粒度、暴露未使用的未定义符号。
	set(c_options)
	foreach(flag IN LISTS B_C_FLAGS)
		list(APPEND c_options "$<$<COMPILE_LANGUAGE:C>:${flag}>")
	endforeach()
	target_compile_options(${target} PRIVATE
		-mthumb -mcpu=cortex-m4
		${c_options}
		"$<$<COMPILE_LANGUAGE:C>:SHELL:-include \"${KCONFIG_OUTPUT}/autoconf.h\">")
	add_dependencies(${target} firmware_configuration)

	set(LIKEAS_IMAGE_TARGET "${target}" PARENT_SCOPE)
	set(LIKEAS_IMAGE_LINKER "${linker}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# likeas_image_end(<目标> [DEFINES ...])
# 产物统一落在 <构建目录>/firmware/<目标>.{exe,s19,map}
# ---------------------------------------------------------------------------
function(likeas_image_end target)
	cmake_parse_arguments(E "" "" "DEFINES" ${ARGN})
	if(E_DEFINES)
		target_compile_definitions(${target} PRIVATE ${E_DEFINES})
	endif()

	set(image_output "${CMAKE_CURRENT_BINARY_DIR}/firmware/${target}")
	set_target_properties(${target} PROPERTIES
		RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/firmware")
	set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${LIKEAS_IMAGE_LINKER}")
	target_link_options(${target} PRIVATE
		-mthumb -mcpu=cortex-m4 -nostartfiles -specs=nosys.specs
		"-T${LIKEAS_IMAGE_LINKER}" -Wl,--gc-sections "-Wl,-Map=${image_output}.map")
	add_custom_command(TARGET ${target} POST_BUILD
		BYPRODUCTS "${image_output}.map"
		COMMAND "${CMAKE_COMMAND}" -E true
		VERBATIM)
	add_custom_command(OUTPUT "${image_output}.s19"
		COMMAND "${CMAKE_OBJCOPY}" -O srec --srec-forceS3 --srec-len 32
			"$<TARGET_FILE:${target}>" "${image_output}.s19"
		DEPENDS ${target}
		VERBATIM)
	add_custom_target(${target}Image ALL DEPENDS "${image_output}.s19")
endfunction()
