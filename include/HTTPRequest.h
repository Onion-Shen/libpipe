#ifndef HTTP_REQUEST_H
#define HTTP_REQUEST_H

#include <map>
#include <ostream>
#include <string>
#include <string_view>

class HTTPRequest
{
  public:
    HTTPRequest() = default;
    ~HTTPRequest() = default;

    void initParameter();

    std::string toRequestMessage() const;
    void addRequestHeader(std::string key, std::string value);
    void setRequestLine(std::string method, std::string path, std::string version);
    void setBody(std::string_view data);

    const std::string *headerValue(std::string_view name) const;
    bool hasHeader(std::string_view name) const;
    std::string bodyString() const;

  public:
    std::string method;
    std::string path;
    std::string version;

    std::map<std::string, std::string> header;

    std::string body;
};

std::ostream &operator<<(std::ostream &os, const HTTPRequest &request);
std::ostream &operator<<(std::ostream &os, const HTTPRequest *request);

#endif
