#include "Json.h"

#include <charconv>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace edge::json {
namespace {

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    Value ParseDocument() {
        SkipWhitespaceAndComments();
        Value value = ParseValue();
        SkipWhitespaceAndComments();
        if (position_ != text_.size()) {
            Fail("unexpected trailing content");
        }
        return value;
    }

private:
    Value ParseValue() {
        if (position_ >= text_.size()) Fail("expected a value");
        switch (text_[position_]) {
            case '{': return ParseObject();
            case '[': return ParseArray();
            case '"': return Value(ParseString());
            case 't': ConsumeLiteral("true"); return Value(true);
            case 'f': ConsumeLiteral("false"); return Value(false);
            case 'n': ConsumeLiteral("null"); return Value();
            default: return Value(ParseNumber());
        }
    }

    Value ParseObject() {
        Consume('{');
        Value::Object object;
        SkipWhitespaceAndComments();
        if (TryConsume('}')) return Value(std::move(object));
        for (;;) {
            SkipWhitespaceAndComments();
            if (position_ >= text_.size() || text_[position_] != '"') {
                Fail("expected an object key");
            }
            std::string key = ParseString();
            SkipWhitespaceAndComments();
            Consume(':');
            SkipWhitespaceAndComments();
            object.insert_or_assign(std::move(key), ParseValue());
            SkipWhitespaceAndComments();
            if (TryConsume('}')) break;
            Consume(',');
        }
        return Value(std::move(object));
    }

    Value ParseArray() {
        Consume('[');
        Value::Array array;
        SkipWhitespaceAndComments();
        if (TryConsume(']')) return Value(std::move(array));
        for (;;) {
            SkipWhitespaceAndComments();
            array.push_back(ParseValue());
            SkipWhitespaceAndComments();
            if (TryConsume(']')) break;
            Consume(',');
        }
        return Value(std::move(array));
    }

    std::string ParseString() {
        Consume('"');
        std::string result;
        while (position_ < text_.size()) {
            const char ch = text_[position_++];
            if (ch == '"') return result;
            if (static_cast<unsigned char>(ch) < 0x20) Fail("control character in string");
            if (ch != '\\') {
                result.push_back(ch);
                continue;
            }
            if (position_ >= text_.size()) Fail("unterminated escape");
            const char escaped = text_[position_++];
            switch (escaped) {
                case '"': result.push_back('"'); break;
                case '\\': result.push_back('\\'); break;
                case '/': result.push_back('/'); break;
                case 'b': result.push_back('\b'); break;
                case 'f': result.push_back('\f'); break;
                case 'n': result.push_back('\n'); break;
                case 'r': result.push_back('\r'); break;
                case 't': result.push_back('\t'); break;
                case 'u': AppendUnicode(result); break;
                default: Fail("invalid escape");
            }
        }
        Fail("unterminated string");
    }

    void AppendUnicode(std::string& output) {
        if (position_ + 4 > text_.size()) Fail("incomplete unicode escape");
        unsigned codePoint = 0;
        for (int i = 0; i < 4; ++i) {
            const char ch = text_[position_++];
            codePoint <<= 4;
            if (ch >= '0' && ch <= '9') codePoint += ch - '0';
            else if (ch >= 'a' && ch <= 'f') codePoint += ch - 'a' + 10;
            else if (ch >= 'A' && ch <= 'F') codePoint += ch - 'A' + 10;
            else Fail("invalid unicode escape");
        }
        if (codePoint <= 0x7f) {
            output.push_back(static_cast<char>(codePoint));
        } else if (codePoint <= 0x7ff) {
            output.push_back(static_cast<char>(0xc0 | (codePoint >> 6)));
            output.push_back(static_cast<char>(0x80 | (codePoint & 0x3f)));
        } else {
            output.push_back(static_cast<char>(0xe0 | (codePoint >> 12)));
            output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3f)));
            output.push_back(static_cast<char>(0x80 | (codePoint & 0x3f)));
        }
    }

    double ParseNumber() {
        const std::size_t start = position_;
        if (TryConsume('-')) {}
        if (TryConsume('0')) {
        } else {
            if (!HasDigit()) Fail("invalid number");
            while (HasDigit()) ++position_;
        }
        if (TryConsume('.')) {
            if (!HasDigit()) Fail("invalid fraction");
            while (HasDigit()) ++position_;
        }
        if (position_ < text_.size() &&
            (text_[position_] == 'e' || text_[position_] == 'E')) {
            ++position_;
            if (position_ < text_.size() &&
                (text_[position_] == '+' || text_[position_] == '-')) {
                ++position_;
            }
            if (!HasDigit()) Fail("invalid exponent");
            while (HasDigit()) ++position_;
        }
        const std::string token = text_.substr(start, position_ - start);
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (!end || *end != '\0') Fail("invalid number");
        return value;
    }

    bool HasDigit() const {
        return position_ < text_.size() &&
               std::isdigit(static_cast<unsigned char>(text_[position_])) != 0;
    }

    void ConsumeLiteral(const char* literal) {
        while (*literal) {
            if (position_ >= text_.size() || text_[position_++] != *literal++) {
                Fail("invalid literal");
            }
        }
    }

    void Consume(char expected) {
        if (position_ >= text_.size() || text_[position_] != expected) {
            Fail(std::string("expected '") + expected + "'");
        }
        ++position_;
    }

    bool TryConsume(char expected) {
        if (position_ < text_.size() && text_[position_] == expected) {
            ++position_;
            return true;
        }
        return false;
    }

    void SkipWhitespaceAndComments() {
        for (;;) {
            while (position_ < text_.size() &&
                   std::isspace(static_cast<unsigned char>(text_[position_]))) {
                ++position_;
            }
            if (position_ + 1 >= text_.size() || text_[position_] != '/') return;

            if (text_[position_ + 1] == '/') {
                position_ += 2;
                while (position_ < text_.size() &&
                       text_[position_] != '\n' &&
                       text_[position_] != '\r') {
                    ++position_;
                }
                continue;
            }
            if (text_[position_ + 1] == '*') {
                position_ += 2;
                while (position_ + 1 < text_.size() &&
                       !(text_[position_] == '*' && text_[position_ + 1] == '/')) {
                    ++position_;
                }
                if (position_ + 1 >= text_.size()) {
                    Fail("unterminated block comment");
                }
                position_ += 2;
                continue;
            }
            return;
        }
    }

    [[noreturn]] void Fail(const std::string& message) const {
        throw ParseError(position_, message);
    }

    const std::string& text_;
    std::size_t position_ = 0;
};

}  // namespace

ParseError::ParseError(std::size_t offset, const std::string& message)
    : std::runtime_error(message), offset_(offset) {}

Value Parse(const std::string& text) {
    return Parser(text).ParseDocument();
}

}  // namespace edge::json
