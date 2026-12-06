#include "net/json_lite.h"

#include <cctype>
#include <cstdlib>

namespace json {
namespace {

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    bool parse(Object& out, std::string& error)
    {
        skipSpace();
        if (!expect('{', error)) {
            return false;
        }
        skipSpace();
        if (peek() == '}') {
            ++pos_;
            return finish(error);
        }
        while (true) {
            skipSpace();
            std::string key;
            if (!parseString(key, error)) {
                return false;
            }
            skipSpace();
            if (!expect(':', error)) {
                return false;
            }
            skipSpace();
            Value value;
            if (!parseValue(value, error)) {
                return false;
            }
            out[key] = value;
            skipSpace();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                return finish(error);
            }
            error = "expected ',' or '}'";
            return false;
        }
    }

private:
    char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }

    void skipSpace()
    {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) {
            ++pos_;
        }
    }

    bool expect(char c, std::string& error)
    {
        if (peek() != c) {
            error = std::string("expected '") + c + "'";
            return false;
        }
        ++pos_;
        return true;
    }

    bool finish(std::string& error)
    {
        skipSpace();
        if (pos_ != text_.size()) {
            error = "unexpected text after the object";
            return false;
        }
        return true;
    }

    bool matchWord(const char* word)
    {
        std::size_t length = 0;
        while (word[length] != '\0') {
            ++length;
        }
        if (text_.compare(pos_, length, word) == 0) {
            pos_ += length;
            return true;
        }
        return false;
    }

    bool parseValue(Value& value, std::string& error)
    {
        const char c = peek();
        if (c == '"') {
            value.type = Value::Type::String;
            return parseString(value.text, error);
        }
        if (c == '{' || c == '[') {
            error = "nested values are not supported";
            return false;
        }
        if (matchWord("true")) {
            value.type = Value::Type::Bool;
            value.boolean = true;
            return true;
        }
        if (matchWord("false")) {
            value.type = Value::Type::Bool;
            value.boolean = false;
            return true;
        }
        if (matchWord("null")) {
            value.type = Value::Type::Null;
            return true;
        }
        const std::size_t start = pos_;
        while (pos_ < text_.size() &&
               (std::isdigit(static_cast<unsigned char>(text_[pos_])) || text_[pos_] == '-' ||
                text_[pos_] == '+' || text_[pos_] == '.' || text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
        }
        if (pos_ == start) {
            error = "unexpected character in a value";
            return false;
        }
        const std::string number = text_.substr(start, pos_ - start);
        char* end = nullptr;
        value.number = std::strtod(number.c_str(), &end);
        if (end == nullptr || *end != '\0') {
            error = "bad number";
            return false;
        }
        value.type = Value::Type::Number;
        return true;
    }

    static void appendUtf8(std::string& out, unsigned code)
    {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    bool parseString(std::string& out, std::string& error)
    {
        if (!expect('"', error)) {
            return false;
        }
        out.clear();
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= text_.size()) {
                break;
            }
            const char escape = text_[pos_++];
            switch (escape) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                if (pos_ + 4 > text_.size()) {
                    error = "bad \\u escape";
                    return false;
                }
                unsigned code = 0;
                for (int i = 0; i < 4; ++i) {
                    const char h = text_[pos_++];
                    code <<= 4;
                    if (h >= '0' && h <= '9') {
                        code |= static_cast<unsigned>(h - '0');
                    } else if (h >= 'a' && h <= 'f') {
                        code |= static_cast<unsigned>(h - 'a' + 10);
                    } else if (h >= 'A' && h <= 'F') {
                        code |= static_cast<unsigned>(h - 'A' + 10);
                    } else {
                        error = "bad \\u escape";
                        return false;
                    }
                }
                if (code >= 0xD800 && code <= 0xDFFF) {
                    code = '?';   // surrogate pairs are not supported
                }
                appendUtf8(out, code);
                break;
            }
            default:
                error = "bad escape in a string";
                return false;
            }
        }
        error = "unterminated string";
        return false;
    }

    const std::string& text_;
    std::size_t pos_ = 0;
};

}  // namespace

bool parseObject(const std::string& line, Object& out, std::string& error)
{
    out.clear();
    Parser parser(line);
    return parser.parse(out, error);
}

bool getString(const Object& object, const std::string& key, std::string& out)
{
    const auto found = object.find(key);
    if (found == object.end() || found->second.type != Value::Type::String) {
        return false;
    }
    out = found->second.text;
    return true;
}

bool getNumber(const Object& object, const std::string& key, double& out)
{
    const auto found = object.find(key);
    if (found == object.end() || found->second.type != Value::Type::Number) {
        return false;
    }
    out = found->second.number;
    return true;
}

bool getBool(const Object& object, const std::string& key, bool& out)
{
    const auto found = object.find(key);
    if (found == object.end() || found->second.type != Value::Type::Bool) {
        return false;
    }
    out = found->second.boolean;
    return true;
}

std::string escape(const std::string& text)
{
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out += '?';
            } else {
                out += c;
            }
        }
    }
    return out;
}

void Writer::key(const std::string& name)
{
    if (!body_.empty()) {
        body_ += ',';
    }
    body_ += '"' + escape(name) + "\":";
}

Writer& Writer::add(const std::string& name, const std::string& value)
{
    key(name);
    body_ += '"' + escape(value) + '"';
    return *this;
}

Writer& Writer::add(const std::string& name, const char* value)
{
    return add(name, std::string(value));
}

Writer& Writer::add(const std::string& name, long long value)
{
    key(name);
    body_ += std::to_string(value);
    return *this;
}

Writer& Writer::add(const std::string& name, int value)
{
    return add(name, static_cast<long long>(value));
}

Writer& Writer::add(const std::string& name, bool value)
{
    key(name);
    body_ += value ? "true" : "false";
    return *this;
}

std::string Writer::str() const
{
    return "{" + body_ + "}";
}

}  // namespace json
