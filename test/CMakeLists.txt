include(FetchContent)

find_package(GTest CONFIG QUIET)

if(NOT TARGET GTest::gtest_main)
    FetchContent_Declare(
        googletest
        URL https://codeload.github.com/google/googletest/tar.gz/refs/tags/v1.15.2
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
endif()

add_executable(libpipe_tests
    test_strings.cpp
    test_url.cpp
    test_crypto.cpp
    test_json.cpp
    test_xml.cpp
    test_http.cpp
    test_websocket.cpp
    test_net.cpp
    test_util.cpp
    test_integration.cpp)

target_link_libraries(libpipe_tests PRIVATE libpipe::libpipe GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(libpipe_tests)
