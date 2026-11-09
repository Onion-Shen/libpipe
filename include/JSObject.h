#ifndef JS_OBJECT_H
#define JS_OBJECT_H

#include "JSONToken.h"

#include <cstdint>
#include <map>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

class JSObject
{
  public:
    explicit JSObject(TokenType type = TokenType::Null);
    virtual ~JSObject() = default;

    virtual std::string toString() const;
    TokenType objectType;
};

class JSNumber : public JSObject
{
  public:
    JSNumber(std::string_view text, TokenType type);
    explicit JSNumber(std::int64_t value);
    explicit JSNumber(double value);
    explicit JSNumber(bool value);

    std::int64_t integerValue() const;
    double floatValue() const;
    bool booleanValue() const;

    std::string toString() const override;

  private:
    union
    {
        std::int64_t intVal;
        double floatVal;
    } numberVal{};
};

class JSString : public JSObject
{
  public:
    explicit JSString(std::string value);

    const std::string &value() const noexcept { return value_; }
    std::string toString() const override;

    /// Escapes a string for JSON output, including the surrounding quotes.
    static std::string escape(std::string_view value);

  private:
    std::string value_;
};

class JSArray : public JSObject
{
  public:
    JSArray();

    void addObject(std::shared_ptr<JSObject> object);
    const std::vector<std::shared_ptr<JSObject>> &objects() const noexcept { return objects_; }
    bool empty() const noexcept { return objects_.empty(); }

    std::string toString() const override;

  private:
    std::vector<std::shared_ptr<JSObject>> objects_;
};

class JSMap : public JSObject
{
  public:
    JSMap();

    void setObjectAndKey(std::string key, std::shared_ptr<JSObject> value);
    std::shared_ptr<JSObject> objectForKey(std::string_view key) const;
    const std::map<std::string, std::shared_ptr<JSObject>> &entries() const noexcept { return entries_; }

    std::string toString() const override;

  private:
    std::map<std::string, std::shared_ptr<JSObject>> entries_;
};

std::ostream &operator<<(std::ostream &os, const JSObject &object);
std::ostream &operator<<(std::ostream &os, const JSObject *object);

#endif
