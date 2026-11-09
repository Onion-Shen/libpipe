#ifndef URL_H
#define URL_H

#include <map>
#include <ostream>
#include <string>
#include <string_view>

class URL
{
  public:
    explicit URL(std::string url);
    URL(const URL &) = default;
    URL &operator=(const URL &) = default;
    URL(URL &&) noexcept = default;
    URL &operator=(URL &&) noexcept = default;
    ~URL() = default;

    friend std::ostream &operator<<(std::ostream &os, const URL &url);
    friend std::ostream &operator<<(std::ostream &os, const URL *url);

    std::map<std::string, std::string> queryDic() const;

    bool isHTTPS() const noexcept { return scheme == "https"; }

    /// Value for the HTTP "Host" header, IPv6 literals bracketed,
    /// default ports omitted.
    std::string hostHeader() const;

    /// Origin-form request target: path plus "?query" when present.
    std::string requestTarget() const;

    /// Decodes %XX escapes and '+' as space.
    static std::string percentDecode(std::string_view text);

  public:
    std::string originalURL;
    std::string scheme;
    /// Host without IPv6 brackets.
    std::string host;
    int portNumber = -1;
    std::string path = "/";
    std::string query;

  private:
    void parseURLStr(const std::string &urlStr);
};

#endif
