# Attach sources in declaration order to preserve the firmware link order.
function(likeas_image_sources)
    set(sources)
    foreach(source IN LISTS ARGN)
        get_filename_component(path "${source}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        list(APPEND sources "${path}")
    endforeach()
    target_sources(${LIKEAS_IMAGE_TARGET} PRIVATE ${sources})
    # 生成物的重新编译由文件时间戳负责；只有显式给了配置依赖（如生成目标）才挂
    # OBJECT_DEPENDS，否则空值会让整批源文件依赖一个不存在的目标。
    if(LIKEAS_IMAGE_CONFIG_DEPENDS)
        set_property(SOURCE ${sources} TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
            OBJECT_DEPENDS "${LIKEAS_IMAGE_CONFIG_DEPENDS}")
    endif()
endfunction()

function(likeas_image_module directory)
    # Configuration is supplied by the product. It may use this module's private types.
    set(module_config_sources ${ARGN})
    add_subdirectory("${BSW}/${directory}" "${CMAKE_CURRENT_BINARY_DIR}/obj/bsw/${directory}")
endfunction()

function(likeas_bsw_module symbol)
    if(NOT symbol IN_LIST LIKEAS_MODULES)
        message(FATAL_ERROR "Firmware target ${LIKEAS_IMAGE_TARGET} requires CONFIG_MODULE_${symbol}=y")
    endif()
    likeas_image_sources(${ARGN} ${module_config_sources})
    if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include")
        target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    endif()
    if(module_config_sources)
        set_property(SOURCE ${module_config_sources} TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
            INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endfunction()
