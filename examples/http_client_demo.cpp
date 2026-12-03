#include "Csv.h"
#include "FormUrlEncoded.h"
#include "HTTPClient.h"
#include "JSObject.h"
#include "JSONParser.h"
#include "MediaType.h"
#include "UtilDef.h"

#include <cstdio>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace
{
void printRow(const std::vector<std::string> &row)
{
    for (std::size_t index = 0; index < row.size(); ++index)
    {
        std::printf("%s%s", index == 0 ? "" : " | ", row[index].c_str());
    }
    std::printf("\n");
}
} // namespace

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s <url> [accept]\n", argv[0]);
        return 1;
    }

    HTTPClient client(argv[1]);
    if (argc > 2)
    {
        client.setRequestHeader("Accept", argv[2]);
    }
    auto response = client.request();
    if (response == nullptr)
    {
        std::fprintf(stderr, "request failed: %s\n", client.lastError().c_str());
        return 1;
    }

    std::printf("HTTP %d %s\n", response->statusCode, response->reason.c_str());

    const std::string *contentType = response->headerValue("Content-Type");
    mime::MediaType media;
    std::string error;
    if (contentType == nullptr || !mime::parseMediaType(*contentType, media, &error))
    {
        std::printf("unparsed content type, raw body:\n%s\n", response->body.c_str());
        return 0;
    }
    std::printf("Content-Type: %s\n", mime::formatMediaType(media).c_str());

    if (media.type == "application" && media.subtype == "json")
    {
        try
        {
            std::vector<Util::byte> bytes(response->body.begin(), response->body.end());
            JSONParser parser(std::move(bytes));
            auto object = parser.tokenToJSObject();
            std::printf("%s\n", object == nullptr ? "null" : object->toString().c_str());
        }
        catch (const std::exception &exception)
        {
            std::fprintf(stderr, "invalid JSON: %s\n", exception.what());
            return 2;
        }
        return 0;
    }

    if (media.type == "text" && media.subtype == "csv")
    {
        std::vector<std::vector<std::string>> rows;
        if (!csv::parse(response->body, rows, &error))
        {
            std::fprintf(stderr, "invalid CSV: %s\n", error.c_str());
            return 2;
        }
        for (const auto &row : rows)
        {
            printRow(row);
        }
        return 0;
    }

    if (media.type == "application" && media.subtype == "x-www-form-urlencoded")
    {
        std::vector<wwwform::Field> fields;
        if (!wwwform::parse(response->body, fields, &error))
        {
            std::fprintf(stderr, "invalid form body: %s\n", error.c_str());
            return 2;
        }
        for (const auto &field : fields)
        {
            std::printf("%s=%s\n", field.name.c_str(), field.value.c_str());
        }
        return 0;
    }

    std::printf("%s\n", response->body.c_str());
    return 0;
}
