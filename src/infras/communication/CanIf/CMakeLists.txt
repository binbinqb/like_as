likeas_bsw_module(CANIF CanIf.c CanIf_Trcv.c)
# Boot uses the CanSM callback declaration with its own implementation.
set_property(SOURCE CanIf.c TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
    INCLUDE_DIRECTORIES "${BSW}/communication/CanSM/include")
