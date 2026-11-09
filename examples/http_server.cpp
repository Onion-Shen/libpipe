#include "HTTPServer.h"

#include <cstdint>
#include <cstdlib>
#include <string>

int main(int argc, char **argv)
{
    std::uint16_t port = 8080;
    if (argc > 1)
    {
        port = static_cast<std::uint16_t>(std::strtoul(argv[1], nullptr, 10));
    }

    net::ServerOptions options;
    options.bindAddress = "0.0.0.0";

    HTTPServer server(port, options);
    server.loop([](HTTPRequest &request, HTTPResponse &response) {
        response.setContentType("text/plain; charset=utf-8");
        response.setBody("hello from libpipe\n" + request.method + " " + request.path + "\n");
    });
    return 0;
}
