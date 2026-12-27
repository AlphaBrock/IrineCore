# =============================================================================
# IrineCore — tests/CMakeLists.txt
# Automated Unit, Integration, Networking & Compatibility Test Suite
# Links only irine_modules so tests build cleanly regardless of which modules
# are enabled or disabled via CMake.
# =============================================================================
set(_IRINE_TEST_SOURCES
    "TestMain.cpp"
    "unit/TestPlatformAndMath.cpp"
    "unit/TestActAndAiExtensions.cpp"
    "unit/TestBlowFixes.cpp"
    "integration/TestModuleFramework.cpp"
    "networking/TestWirePacketAbi.cpp"
    "compatibility/TestConfigAndCountryPurge.cpp"
)
if(IRINE_BUILD_TOOLS)
    list(APPEND _IRINE_TEST_SOURCES "unit/TestPakAndTools.cpp")
endif()

add_executable(irine_tests ${_IRINE_TEST_SOURCES})
target_include_directories(irine_tests PRIVATE ${IRINE_COMMON_INCLUDES})
target_compile_definitions(irine_tests PRIVATE
    UNICODE _UNICODE
    $<$<BOOL:${IRINE_BUILD_TOOLS}>:IRINE_HAS_TOOLS_TESTS>
    $<$<BOOL:${WIN32}>:_HAS_AUTO_PTR_ETC=1>
)
target_link_libraries(irine_tests PRIVATE
    irine_modules
    irine_platform
    irine_utility
    irine_etactioncorebase
    irine_etresmanager
    irine_etfilesystem
    dep_zlib
    dep_lua51
    $<$<BOOL:${IRINE_BUILD_TOOLS}>:irine_tool_common>
)
if(WIN32)
    target_link_libraries(irine_tests PRIVATE ws2_32 mswsock winmm)
elseif(UNIX)
    target_link_libraries(irine_tests PRIVATE pthread dl)
endif()
if(IRINE_BUILD_TOOLS)
    set_target_properties(irine_tests PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
    )
endif()
add_test(NAME IrineCoreTestSuite
    COMMAND irine_tests "${CMAKE_SOURCE_DIR}/apps/template/config" "${CMAKE_SOURCE_DIR}/modules"
)
