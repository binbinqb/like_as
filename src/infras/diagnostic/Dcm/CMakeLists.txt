likeas_bsw_module(DCM
    Dcm.c Dcm_Dsd.c
    Dcm_Dsl.c Dcm_Dsp.c)
# Dcm_Dsp includes the Dem types even when the image disables the module.
set_property(SOURCE Dcm_Dsp.c TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
    INCLUDE_DIRECTORIES "${BSW}/diagnostic/Dem/include")
