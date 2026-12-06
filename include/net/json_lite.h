#ifndef JSON_LITE_H
#define JSON_LITE_H

#include <map>
#include <string>

// Just enough JSON for the network protocol: one flat object per line,
// with string, number and boolean values. No nesting, no arrays.
namespace json {

struct Value {
    enum class Type { Null, Bool, Number, String };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string text;
};

using Object = std::map<std::string, Value>;

// Parses one flat JSON object. Returns false and sets `error` on any problem.
bool parseObject(const std::string& line, Object& out, std::string& error);

// Typed lookups. They return false when the key is missing or has another type.
bool getString(const Object& object, const std::string& key, std::string& out);
bool getNumber(const Object& object, const std::string& key, double& out);
bool getBool(const Object& object, const std::string& key, bool& out);

// Builds one flat object, for example {"type":"pong","t":5}.
class Writer {
public:
    Writer& add(const std::string& key, const std::string& value);
    Writer& add(const std::string& key, const char* value);
    Writer& add(const std::string& key, long long value);
    Writer& add(const std::string& key, int value);
    Writer& add(const std::string& key, bool value);
    std::string str() const;   // the object without a trailing newline

private:
    void key(const std::string& name);
    std::string body_;
};

std::string escape(const std::string& text);

}  // namespace json

#endif
