cmake_minimum_required(VERSION 3.20)

project(libpipe
    VERSION 0.3.0
    DESCRIPTION "Cross-platform networking, HTTP and WebSocket library"
    LANGUAGES C CXX)

option(LIBPIPE_BUILD_SHARED "Build libpipe as a shared library" OFF)
option(LIBPIPE_BUILD_TESTS "Build unit and integration tests" ON)
option(LIBPIPE_BUILD_EXAMPLES "Build example programs" ON)
option(LIBPIPE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# Homebrew installs OpenSSL outside the default search paths.
if(APPLE AND NOT OPENSSL_ROOT_DIR)
    foreach(prefix
            /opt/homebrew/opt/openssl@3
            /usr/local/opt/openssl@3
            /opt/homebrew/opt/openssl
            /usr/local/opt/openssl)
        if(EXISTS "${prefix}")
            set(OPENSSL_ROOT_DIR "${prefix}")
            break()
        endif()
    endforeach()
endif()

find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)
find_package(Iconv)

if(LIBPIPE_BUILD_SHARED)
    set(LIBPIPE_LIBRARY_TYPE SHARED)
else()
    set(LIBPIPE_LIBRARY_TYPE STATIC)
endif()

add_library(libpipe ${LIBPIPE_LIBRARY_TYPE}
    src/base/U8String.cpp
    src/base/StringEncoder.cpp
    src/json/JSObject.cpp
    src/json/JSONLexer.cpp
    src/json/JSONParser.cpp
    src/json/JSONToken.cpp
    src/util/Crypto.cpp
    src/util/FileSystem.cpp
    src/util/LexerReader.cpp
    src/util/ZlibWrapper.cpp
    src/xml/XMLDocument.cpp
    src/xml/XMLLexer.cpp
    src/xml/XMLParser.cpp
    src/xml/XMLTok.cpp
    src/HTTPMsgParser/HTTPCommon.cpp
    src/HTTPMsgParser/HTTPRecvMsgParser.cpp
    src/HTTPMsgParser/HTTPReqMsgParser.cpp
    src/HTTPMsgParser/HTTPRequest.cpp
    src/HTTPMsgParser/HTTPResponse.cpp
    src/HTTP/HTTPClient.cpp
    src/HTTP/HTTPServer.cpp
    src/HTTP/URL.cpp
    src/WebSocket/WSServer.cpp
    src/WebSocket/WebSocketFrame.cpp
    src/net/AsyncTcpServer.cpp
    src/net/AsyncTcpServerCommon.cpp
    src/net/AsyncTcpServerWin.cpp
    src/net/BasicSocket.cpp
    src/net/BIOSocket.cpp
    src/net/EventPoller.cpp
    src/net/IocpProactor.cpp
    src/net/Log.cpp
    src/net/Platform.cpp
    src/net/SocketConfig.cpp
    src/net/TCPSocket.cpp
    src/net/UDPSocket.cpp)

add_library(libpipe::libpipe ALIAS libpipe)

target_include_directories(libpipe
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(libpipe
    PUBLIC
        OpenSSL::SSL
        OpenSSL::Crypto
        ZLIB::ZLIB
        Threads::Threads)

if(Iconv_FOUND)
    target_link_libraries(libpipe PUBLIC Iconv::Iconv)
endif()

if(WIN32)
    target_compile_definitions(libpipe
        PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX
        PRIVATE _WIN32_WINNT=0x0601)
    target_link_libraries(libpipe PUBLIC ws2_32 mswsock)
endif()

if(MSVC)
    target_compile_options(libpipe PRIVATE /W4 /permissive- /utf-8)
    if(LIBPIPE_WARNINGS_AS_ERRORS)
        target_compile_options(libpipe PRIVATE /WX)
    endif()
else()
    target_compile_options(libpipe PRIVATE -Wall -Wextra -Wpedantic)
    if(LIBPIPE_WARNINGS_AS_ERRORS)
        target_compile_options(libpipe PRIVATE -Werror)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS libpipe
    EXPORT libpipeTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT libpipeTargets
    NAMESPACE libpipe::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libpipe)

if(LIBPIPE_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(LIBPIPE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif()
