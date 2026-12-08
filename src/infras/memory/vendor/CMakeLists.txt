likeas_bsw_module(MEMENGINE
    fee/fee.c fee/fee_initialization.c nvm/nvm.c
    nvm/nvm_block.c nvm/nvm_queue.c nvm/nvm_statemachine.c)
target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
