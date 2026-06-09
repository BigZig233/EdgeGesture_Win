#pragma once

#include <map>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace edge::json {

class Value {
public:
    using Object = std::map<std::string, Value>;
    using Array = std::vector<Value>;
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, Object, Array>;

    Value() : value_(nullptr) {}
    explicit Value(Storage value) : value_(std::move(value)) {}

    bool IsBool() const { return std::holds_alternative<bool>(value_); }
    bool IsNumber() const { return std::holds_alternative<double>(value_); }
    bool IsString() const { return std::holds_alternative<std::string>(value_); }
    bool IsObject() const { return std::holds_alternative<Object>(value_); }
    bool IsArray() const { return std::holds_alternative<Array>(value_); }

    bool AsBool() const { return std::get<bool>(value_); }
    double AsNumber() const { return std::get<double>(value_); }
    const std::string& AsString() const { return std::get<std::string>(value_); }
    const Object& AsObject() const { return std::get<Object>(value_); }
    const Array& AsArray() const { return std::get<Array>(value_); }

private:
    Storage value_;
};

class ParseError : public std::runtime_error {
public:
    ParseError(std::size_t offset, const std::string& message);
    std::size_t offset() const { return offset_; }

private:
    std::size_t offset_;
};

Value Parse(const std::string& text);

}  // namespace edge::json
