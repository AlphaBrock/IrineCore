# =============================================================================
# IrineCore — src/cmake/CompilerFlags.cmake
# Cross-platform C/C++ compiler, linker, and ABI configuration (Windows & Linux)
# Supports 64-bit (x64) Servers on Windows/Linux and native x64 / Win32 Client & Launcher on Windows.
# =============================================================================
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)

set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(DEFINED IRINE_LEVEL_CAP)
    add_compile_definitions(IRINE_LEVEL_CAP=${IRINE_LEVEL_CAP} CAP_${IRINE_LEVEL_CAP}=1)
endif()

if(MSVC)
    add_compile_options(
        /MP
        /bigobj
        /EHa
        /Zc:wchar_t
        /Zc:forScope
        /Zc:strictStrings-
        /Zc:twoPhase-
        /wd4005 /wd4018 /wd4091 /wd4100 /wd4101 /wd4189 /wd4244 /wd4250 /wd4267
        /wd4302 /wd4311 /wd4312 /wd4477 /wd4482 /wd4800 /wd4819 /wd4838 /wd4996
        $<$<CONFIG:Release>:/O2>
        $<$<CONFIG:Release>:/Oi>
        $<$<CONFIG:Release>:/Ot>
        $<$<CONFIG:Release>:/GF>
        $<$<CONFIG:Release>:/Gy>
    )
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        add_compile_options($<$<CONFIG:Release>:/arch:SSE2>)
    endif()
    add_compile_definitions(
        WIN32
        _CRT_SECURE_NO_WARNINGS
        _CRT_NON_CONFORMING_SWPRINTFS
        _WINSOCK_DEPRECATED_NO_WARNINGS
        _SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS
    )
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        add_compile_definitions(WIN64 _WIN64)
        link_directories("${CMAKE_SOURCE_DIR}/common/VoiceChat/DolbyAxon/IceLib64")
    else()
        link_directories("${CMAKE_SOURCE_DIR}/common/VoiceChat/DolbyAxon/IceLib32")
    endif()

    function(irine_apply_client_optimizations target_name)
        get_target_property(_tgt_type "${target_name}" TYPE)
        if(IRINE_CLIENT_LTO)
            target_compile_options("${target_name}" PRIVATE $<$<CONFIG:Release>:/GL>)
        endif()
        if(_tgt_type STREQUAL "EXECUTABLE")
            target_link_options("${target_name}" PRIVATE
                /DYNAMICBASE
                /NXCOMPAT
                $<$<CONFIG:Release>:/OPT:REF>
                $<$<CONFIG:Release>:/OPT:ICF>
                $<$<CONFIG:Release>:/INCREMENTAL:NO>
            )
            if(CMAKE_SIZEOF_VOID_P EQUAL 8)
                target_link_options("${target_name}" PRIVATE /HIGHENTROPYVA)
            else()
                target_link_options("${target_name}" PRIVATE /LARGEADDRESSAWARE)
            endif()
            if(IRINE_CLIENT_LTO)
                target_link_options("${target_name}" PRIVATE $<$<CONFIG:Release>:/LTCG>)
            endif()
        elseif(_tgt_type STREQUAL "STATIC_LIBRARY" AND IRINE_CLIENT_LTO)
            set_property(TARGET "${target_name}" APPEND_STRING PROPERTY STATIC_LIBRARY_FLAGS_RELEASE " /LTCG")
        endif()
    endfunction()
elseif(UNIX)
    add_compile_options(
        -pipe
        -fshort-wchar
        -fno-delete-null-pointer-checks
        -U_FORTIFY_SOURCE
        -D_FORTIFY_SOURCE=0
        -pthread
        $<$<CONFIG:Release>:-ffunction-sections>
        $<$<CONFIG:Release>:-fdata-sections>
        -Wno-deprecated-declarations
        -Wno-unknown-pragmas
        -Wno-write-strings
        -Wno-multichar
        -Wno-switch
        -Wno-format-security
        -Wno-sign-compare
        -Wno-unused-variable
        -Wno-unused-but-set-variable
        "$<$<COMPILE_LANGUAGE:CXX>:-Wno-reorder>"
        "$<$<COMPILE_LANGUAGE:CXX>:-fpermissive>"
        "$<$<COMPILE_LANGUAGE:CXX>:-include;${CMAKE_SOURCE_DIR}/common/platform/linux/LinuxPrefix.h>"
    )
    # Work around GCC tree-ssa-loop-unswitch wrong-code bugs (PR 117100 / PR 109934,
    # e.g. Ubuntu 24.04 GCC 13.3.0 at -O3 miscompiling switch-in-loop in CDNMissionSystem).
    if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
        add_compile_options("$<$<COMPILE_LANGUAGE:C>:-fno-unswitch-loops>")
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-fno-unswitch-loops>")
    endif()
    add_link_options(
        -pthread
        $<$<CONFIG:Release>:-Wl,--gc-sections>
    )
    # Use ld.lld automatically on Linux when installed (much lower peak RAM and faster linking on 8 GB hosts)
    find_program(_IRINE_LLD_LINKER ld.lld)
    if(_IRINE_LLD_LINKER AND NOT CMAKE_EXE_LINKER_FLAGS MATCHES "-fuse-ld=")
        add_link_options(-fuse-ld=lld)
    endif()
    include_directories(SYSTEM "${CMAKE_SOURCE_DIR}/common/platform/linux/compat")
endif()
