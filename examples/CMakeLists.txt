add_executable(http_server http_server.cpp)
target_link_libraries(http_server PRIVATE libpipe::libpipe)

add_executable(ws_server ws_server.cpp)
target_link_libraries(ws_server PRIVATE libpipe::libpipe)
