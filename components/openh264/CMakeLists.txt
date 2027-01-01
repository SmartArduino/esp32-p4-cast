# Decoder part of OpenH264 2.7.0 (BSD-2-Clause), see README.md.
file(GLOB sources "codec/common/src/*.cpp" "codec/decoder/core/src/*.cpp" "codec/decoder/plus/src/*.cpp")
idf_component_register(SRCS h264_full.cpp pie/video_pie.S ${sources}
                       INCLUDE_DIRS .
                       PRIV_INCLUDE_DIRS codec/api codec/api/wels codec/common/inc codec/decoder/core/inc codec/decoder/plus/inc
                       PRIV_REQUIRES pthread)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3 -fno-strict-aliasing -Wno-error -w
                       $<$<COMPILE_LANGUAGE:CXX>:-include${CMAKE_CURRENT_LIST_DIR}/own_names.h>)
target_compile_definitions(${COMPONENT_LIB} PRIVATE WELS_DECODER_ONLY=1)
