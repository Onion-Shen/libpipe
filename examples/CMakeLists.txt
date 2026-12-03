add_executable(http_server http_server.cpp)
target_link_libraries(http_server PRIVATE libpipe::libpipe)

add_executable(ws_server ws_server.cpp)
target_link_libraries(ws_server PRIVATE libpipe::libpipe)

add_executable(reactor_demo reactor_demo.cpp)
target_link_libraries(reactor_demo PRIVATE libpipe::libpipe)

add_executable(http_protocol_server http_protocol_server.cpp)
target_link_libraries(http_protocol_server PRIVATE libpipe::libpipe)

add_executable(http_client_demo http_client_demo.cpp)
target_link_libraries(http_client_demo PRIVATE libpipe::libpipe)

add_executable(ntp_client ntp_client.cpp)
target_link_libraries(ntp_client PRIVATE libpipe::libpipe)

add_executable(mqtt_tcp_server mqtt_tcp_server.cpp)
target_link_libraries(mqtt_tcp_server PRIVATE libpipe::libpipe)

add_executable(syslog_demo syslog_demo.cpp)
target_link_libraries(syslog_demo PRIVATE libpipe::libpipe)
