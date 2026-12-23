if(NOT DEFINED INPUT_PEM OR NOT DEFINED OUTPUT_C)
    message(FATAL_ERROR "embed_ca.cmake requires -DINPUT_PEM=... and -DOUTPUT_C=...")
endif()

file(READ "${INPUT_PEM}" _PEM_HEX HEX)
string(LENGTH "${_PEM_HEX}" _HEX_LEN)
math(EXPR _BYTE_LEN "${_HEX_LEN} / 2")

string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _BYTES "${_PEM_HEX}")

get_filename_component(_OUT_DIR "${OUTPUT_C}" DIRECTORY)
file(MAKE_DIRECTORY "${_OUT_DIR}")

file(WRITE "${OUTPUT_C}"
"#include <stddef.h>\n"
"const unsigned char ocapps_ca_bundle_pem[] = {\n"
"${_BYTES}0x00\n"
"};\n"
"const size_t ocapps_ca_bundle_pem_len = ${_BYTE_LEN}u;\n"
)
