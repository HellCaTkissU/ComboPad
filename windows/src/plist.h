#pragma once
// Минимальный XML plist: ровно столько, сколько нужно для службы Apple Mobile Device.

#include <cstdint>
#include <string>
#include <vector>

namespace plist {

struct Value {
    enum class Type { None, Dict, Array, String, Integer, Real, Bool, Data, Date };
    Type type = Type::None;
    std::string str;          // String, Data (base64 как есть), Date
    int64_t integer = 0;
    double real = 0;
    bool boolean = false;
    std::vector<Value> array;
    std::vector<std::string> keys;    // Dict: ключи
    std::vector<Value> values;        // Dict: значения (тот же порядок)

    const Value* get(const std::string& key) const;
    int64_t asInt(int64_t def = 0) const;
    std::string asString() const;
};

bool parseXml(const std::string& xml, Value& out, std::string& err);

class DictWriter {
public:
    DictWriter& str(const std::string& key, const std::string& value);
    DictWriter& integer(const std::string& key, int64_t value);
    std::string finish() const;

private:
    std::string body_;
};

std::string escape(const std::string& s);

}  // namespace plist
