#ifndef HTTP_RESPONSE_H
#define HTTP_RESPONSE_H

#include <map>
#include <ostream>
#include <string>
#include <string_view>

class HTTPResponse
{
  public:
    HTTPResponse() = default;
    ~HTTPResponse() = default;

    void initParameter();

    std::string toResponseMessage(bool suppressBody = false) const;

    void addResponseHead(std::string key, std::string value);
    void setResponseLine(std::string version, int statusCode, std::string reason = {});
    void setBody(std::string_view data);
    void setContentType(std::string_view contentType);

    const std::string *headerValue(std::string_view name) const;
    bool hasHeader(std::string_view name) const;
    std::string bodyString() const;

  public:
    std::string version = "HTTP/1.1";
    int statusCode = 200;
    std::string reason;
    std::map<std::string, std::string> header;
    std::string body;
};

std::ostream &operator<<(std::ostream &os, const HTTPResponse &response);
std::ostream &operator<<(std::ostream &os, const HTTPResponse *response);

#endif
