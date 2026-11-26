#pragma once
// Небольшой JSON: разбор сообщений окна и ответа GitHub, сборка состояния для окна.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Value> items;                           // массив
    std::vector<std::pair<std::string, Value>> fields;  // объект

    const Value& operator[](const char* key) const;  // нет поля — пустое значение
    const Value& at(size_t i) const;
    size_t size() const { return type == Type::Array ? items.size() : fields.size(); }

    std::string str(const std::string& def = {}) const { return type == Type::String ? s : def; }
    bool boolean(bool def = false) const { return type == Type::Bool ? b : def; }
    double num(double def = 0) const { return type == Type::Number ? n : def; }
    bool isNull() const { return type == Type::Null; }
};

bool parse(const std::string& text, Value& out);

std::string quote(const std::string& utf8);  // строка в кавычках, с экранированием

// Сборка объекта: Obj o; o.str("a", "x").num("n", 5).raw("sub", other.done());
class Obj {
public:
    Obj& str(const char* key, const std::string& utf8);
    Obj& num(const char* key, double v);
    Obj& num(const char* key, int64_t v);
    Obj& num(const char* key, int v) { return num(key, static_cast<int64_t>(v)); }
    Obj& num(const char* key, uint64_t v) { return num(key, static_cast<int64_t>(v)); }
    Obj& boolean(const char* key, bool v);
    Obj& raw(const char* key, const std::string& json);
    std::string done() const { return out_ + "}"; }

private:
    void key(const char* k);
    std::string out_ = "{";
};

class Arr {
public:
    Arr& raw(const std::string& json);
    std::string done() const { return out_ + "]"; }

private:
    std::string out_ = "[";
};

}  // namespace json
