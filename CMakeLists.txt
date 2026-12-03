cmake_minimum_required(VERSION 3.23...4.0)

project(libpipe
    VERSION 0.3.0
    DESCRIPTION "Cross-platform networking, HTTP and WebSocket library"
    LANGUAGES C CXX)

option(LIBPIPE_BUILD_SHARED "Build libpipe as a shared library" OFF)
option(LIBPIPE_BUILD_TESTS "Build unit and integration tests" ON)
option(LIBPIPE_BUILD_EXAMPLES "Build example programs" ON)
option(LIBPIPE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(LIBPIPE_INSTALL "Generate install and package-config rules" ON)
option(LIBPIPE_WITH_ICONV "Use iconv for StringEncoder on POSIX (no effect on Windows)" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# Homebrew installs OpenSSL outside the default search paths. Never apply the
# host paths when cross-compiling for iOS.
if(APPLE AND NOT IOS AND NOT OPENSSL_ROOT_DIR)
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
if(LIBPIPE_WITH_ICONV)
    find_package(Iconv)
endif()

if(LIBPIPE_BUILD_SHARED)
    set(LIBPIPE_LIBRARY_TYPE SHARED)
    set(LIBPIPE_LIBRARY_KIND shared)
else()
    set(LIBPIPE_LIBRARY_TYPE STATIC)
    set(LIBPIPE_LIBRARY_KIND static)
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
    src/protocol/Csv.cpp
    src/protocol/DnsMessage.cpp
    src/protocol/FormUrlEncoded.cpp
    src/protocol/IrcMessage.cpp
    src/protocol/MediaType.cpp
    src/protocol/MqttPacket.cpp
    src/protocol/MultipartParser.cpp
    src/protocol/NtpPacket.cpp
    src/protocol/RespParser.cpp
    src/protocol/SyslogMessage.cpp
    src/protocol/TextLineParser.cpp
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
    src/net/Multiplexer.cpp
    src/net/Platform.cpp
    src/net/Reactor.cpp
    src/net/SocketConfig.cpp
    src/net/TCPSocket.cpp
    src/net/UDPSocket.cpp)

add_library(libpipe::libpipe ALIAS libpipe)

# The target is named libpipe, so the default artifact would be liblibpipe.a.
# Use "pipe" to produce libpipe.a / libpipe.so / pipe.lib, matching the
# pkg-config `-lpipe` entry and the installed package name.
set_target_properties(libpipe PROPERTIES OUTPUT_NAME pipe)

# Headers are exported as a file set so consumers and install rules stay in sync.
file(GLOB_RECURSE LIBPIPE_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")
target_sources(libpipe
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/include"
        FILES ${LIBPIPE_HEADERS})

target_compile_features(libpipe PUBLIC cxx_std_20)

target_link_libraries(libpipe
    PUBLIC
        OpenSSL::SSL
        OpenSSL::Crypto
        ZLIB::ZLIB
        Threads::Threads)

if(Iconv_FOUND)
    target_link_libraries(libpipe PUBLIC Iconv::Iconv)
    target_compile_definitions(libpipe PRIVATE LIBPIPE_HAVE_ICONV=1)
endif()

if(WIN32)
    target_compile_definitions(libpipe
        PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX
        PRIVATE _WIN32_WINNT=0x0601)
    target_link_libraries(libpipe PUBLIC ws2_32 mswsock)
    if(LIBPIPE_BUILD_SHARED)
        # No explicit __declspec(dllexport) annotations; let CMake export the API.
        set_target_properties(libpipe PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    endif()
endif()

if(LIBPIPE_BUILD_SHARED)
    set_target_properties(libpipe PROPERTIES
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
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

if(LIBPIPE_INSTALL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    install(TARGETS libpipe
        EXPORT libpipeTargets
        FILE_SET HEADERS DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

    install(EXPORT libpipeTargets
        NAMESPACE libpipe::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libpipe)

    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/libpipeConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/libpipeConfig.cmake"
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libpipe)

    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/libpipeConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)

    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/libpipeConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/libpipeConfigVersion.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libpipe)

    # pkg-config metadata for consumers that do not use CMake. The static
    # library has no link interface of its own, so system dependencies are
    # listed in Libs.private and picked up with `pkg-config --static`.
    if(WIN32)
        set(LIBPIPE_PC_LIBS_PRIVATE "-lssl -lcrypto -lz -lws2_32 -lmswsock")
    else()
        set(LIBPIPE_PC_LIBS_PRIVATE "-lssl -lcrypto -lz -pthread")
    endif()
    if(Iconv_FOUND)
        string(APPEND LIBPIPE_PC_LIBS_PRIVATE " -liconv")
    endif()
    # Make the .pc relocatable through ${pcfiledir} when the install layout is
    # relative, so extracting a prebuilt archive anywhere keeps working.
    if(NOT IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}" AND NOT IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
        file(RELATIVE_PATH LIBPIPE_PC_PREFIX
            "${CMAKE_INSTALL_FULL_LIBDIR}/pkgconfig" "${CMAKE_INSTALL_PREFIX}")
        set(LIBPIPE_PC_PREFIX "\${pcfiledir}/${LIBPIPE_PC_PREFIX}")
        set(LIBPIPE_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
        set(LIBPIPE_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
    else()
        set(LIBPIPE_PC_PREFIX "${CMAKE_INSTALL_PREFIX}")
        set(LIBPIPE_PC_LIBDIR "${CMAKE_INSTALL_FULL_LIBDIR}")
        set(LIBPIPE_PC_INCLUDEDIR "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
    endif()
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/libpipe.pc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/libpipe.pc"
        @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/libpipe.pc"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
        "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/libpipe)
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/docs/"
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/libpipe
        FILES_MATCHING PATTERN "*.md")
endif()

if(LIBPIPE_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(LIBPIPE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif()

# CPack produces two deliverables from the same tree:
#   - `cpack --config CPackSourceConfig.cmake` → source archive for building
#     from scratch;
#   - `cpack --config CPackConfig.cmake` → prebuilt library + headers + CMake
#     package config + pkg-config file (the install tree above).
if(LIBPIPE_INSTALL)
    set(CPACK_PACKAGE_NAME "libpipe")
    set(CPACK_PACKAGE_VENDOR "libpipe")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_CONTACT "libpipe maintainers")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
    set(CPACK_GENERATOR "TGZ;ZIP")
    set(CPACK_SOURCE_GENERATOR "TGZ;ZIP")

    if(CMAKE_BUILD_TYPE)
        set(LIBPIPE_PACKAGE_CONFIG "${CMAKE_BUILD_TYPE}")
    else()
        set(LIBPIPE_PACKAGE_CONFIG "MultiConfig")
    endif()

    # Debug and Release packages from separate build trees must not collide,
    # and static/shared variants are distinguished the same way.
    set(CPACK_PACKAGE_FILE_NAME
        "libpipe-${PROJECT_VERSION}-${LIBPIPE_PACKAGE_CONFIG}-${LIBPIPE_LIBRARY_KIND}-${CMAKE_SYSTEM_NAME}")
    set(CPACK_SOURCE_PACKAGE_FILE_NAME "libpipe-${PROJECT_VERSION}-src")
    set(CPACK_SOURCE_IGNORE_FILES
        "/build/;/.git/;/.vscode/;/.idea/;/\\.DS_Store$;~$")
    include(CPack)
endif()
