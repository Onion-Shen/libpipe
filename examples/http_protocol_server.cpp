#include "Csv.h"
#include "FormUrlEncoded.h"
#include "HTTPServer.h"
#include "JSObject.h"
#include "MediaType.h"
#include "net/Log.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
bool wantsJson(const HTTPRequest &request)
{
    const std::string *accept = request.headerValue("Accept");
    mime::MediaType media;
    return accept != nullptr && mime::parseMediaType(*accept, media) && media.type == "application" &&
           media.subtype == "json";
}

void setMediaType(HTTPResponse &response, std::string type, std::string subtype)
{
    mime::MediaType media{std::move(type), std::move(subtype), {{"charset", "utf-8"}}};
    response.setContentType(mime::formatMediaType(media));
}

std::string jsonSummary(const std::vector<std::vector<std::string>> &rows)
{
    std::size_t columns = 0;
    for (const auto &row : rows)
    {
        columns = std::max(columns, row.size());
    }

    auto summary = std::make_shared<JSMap>();
    summary->setObjectAndKey("rows", std::make_shared<JSNumber>(static_cast<std::int64_t>(rows.size())));
    summary->setObjectAndKey("columns", std::make_shared<JSNumber>(static_cast<std::int64_t>(columns)));
    return summary->toString();
}

void badRequest(HTTPResponse &response, int statusCode, const std::string &message)
{
    response.setResponseLine("HTTP/1.1", statusCode);
    response.setContentType("text/plain; charset=utf-8");
    response.setBody(message);
}
} // namespace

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
    net::log(net::LogLevel::Info, "protocol server listening on http://127.0.0.1:" + std::to_string(port));

    server.loop([](HTTPRequest &request, HTTPResponse &response) {
        std::string error;

        if (request.method == "POST" && request.path == "/submit")
        {
            const std::string *contentType = request.headerValue("Content-Type");
            mime::MediaType media;
            if (contentType == nullptr || !mime::parseMediaType(*contentType, media, &error) ||
                media.type != "application" || media.subtype != "x-www-form-urlencoded")
            {
                badRequest(response, 415, "expected application/x-www-form-urlencoded");
                return;
            }

            std::vector<wwwform::Field> fields;
            if (!wwwform::parse(request.body, fields, &error))
            {
                badRequest(response, 400, error);
                return;
            }

            std::vector<std::vector<std::string>> rows{{"name", "value"}};
            for (const auto &field : fields)
            {
                rows.push_back({field.name, field.value});
            }
            setMediaType(response, "text", "csv");
            response.setBody(csv::format(rows));
            net::log(net::LogLevel::Info, "parsed " + std::to_string(fields.size()) + " form fields");
            return;
        }

        if (request.method == "POST" && request.path == "/import")
        {
            const std::string *contentType = request.headerValue("Content-Type");
            mime::MediaType media;
            if (contentType == nullptr || !mime::parseMediaType(*contentType, media, &error) || media.subtype != "csv")
            {
                badRequest(response, 415, "expected a text/csv body");
                return;
            }

            std::vector<std::vector<std::string>> rows;
            if (!csv::parse(request.body, rows, &error))
            {
                badRequest(response, 400, error);
                return;
            }

            setMediaType(response, "application", "json");
            response.setBody(jsonSummary(rows));
            return;
        }

        if (request.method == "GET" && request.path == "/report")
        {
            std::vector<std::vector<std::string>> rows{
                {"host", "status"}, {"edge-1", "ok"}, {"edge-2", "degraded"}};
            if (wantsJson(request))
            {
                setMediaType(response, "application", "json");
                response.setBody(jsonSummary(rows));
            }
            else
            {
                setMediaType(response, "text", "csv");
                response.setBody(csv::format(rows));
            }
            return;
        }

        badRequest(response, 404, "not found");
    });
    return 0;
}
