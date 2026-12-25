#pragma once
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <istream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

class FakeJson
{
private:
    using MapType = std::map<std::string, FakeJson>;
    using ArrayType = std::vector<FakeJson>;
    using variant = std::variant<std::nullptr_t, int64_t, double, bool, std::string, MapType, ArrayType>;
    variant value_;
    bool discarded_ = false;

    template <typename T>
    struct is_std_vector : std::false_type
    {
    };
    template <typename T, typename A>
    struct is_std_vector<std::vector<T, A>> : std::true_type
    {
    };
    template <typename T>
    struct is_std_array : std::false_type
    {
    };
    template <typename T, size_t N>
    struct is_std_array<std::array<T, N>> : std::true_type
    {
    };

    MapType& value_map()
    {
        if (!isMap())
        {
            value_ = MapType();
        }
        return std::get<MapType>(value_);
    }

    ArrayType& value_vector()
    {
        if (!isVector())
        {
            value_ = ArrayType();
        }
        return std::get<ArrayType>(value_);
    }

    enum
    {
        type_null,
        type_int,
        type_double,
        type_bool,
        type_string,
        type_map,
        type_vector
    };

    static void append_utf8(std::string& out, uint32_t cp)
    {
        if (cp <= 0x7Fu)
        {
            out.push_back(char(cp));
        }
        else if (cp <= 0x7FFu)
        {
            out.push_back(char(0xC0u | (cp >> 6)));
            out.push_back(char(0x80u | (cp & 0x3Fu)));
        }
        else if (cp <= 0xFFFFu)
        {
            out.push_back(char(0xE0u | (cp >> 12)));
            out.push_back(char(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(char(0x80u | (cp & 0x3Fu)));
        }
        else if (cp <= 0x10FFFFu)
        {
            out.push_back(char(0xF0u | (cp >> 18)));
            out.push_back(char(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(char(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(char(0x80u | (cp & 0x3Fu)));
        }
    }

    static std::string escape_string(const std::string& s)
    {
        std::string out;
        out.reserve(s.size() + 2);
        out.push_back('"');
        for (unsigned char c : s)
        {
            switch (c)
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u)
                {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", unsigned(c));
                    out += buf;
                }
                else
                {
                    out.push_back(char(c));
                }
                break;
            }
        }
        out.push_back('"');
        return out;
    }

    struct Parser
    {
        std::string_view input;
        size_t pos = 0;
        bool ok = true;

        void skip_ws()
        {
            while (pos < input.size())
            {
                const char c = input[pos];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                {
                    ++pos;
                }
                else
                {
                    break;
                }
            }
        }

        bool parse_hex4(uint32_t& out)
        {
            if (pos + 4 > input.size())
            {
                ok = false;
                return false;
            }
            out = 0;
            for (int i = 0; i < 4; ++i)
            {
                const char c = input[pos++];
                out <<= 4;
                if (c >= '0' && c <= '9') { out |= uint32_t(c - '0'); }
                else if (c >= 'a' && c <= 'f') { out |= uint32_t(c - 'a' + 10); }
                else if (c >= 'A' && c <= 'F') { out |= uint32_t(c - 'A' + 10); }
                else
                {
                    ok = false;
                    return false;
                }
            }
            return true;
        }

        std::string parse_string()
        {
            if (pos >= input.size() || (input[pos] != '"' && input[pos] != '\''))
            {
                ok = false;
                return {};
            }
            const char quote = input[pos++];
            std::string out;
            while (pos < input.size())
            {
                const char c = input[pos++];
                if (c == quote)
                {
                    return out;
                }
                if (c == '\\')
                {
                    if (pos >= input.size())
                    {
                        ok = false;
                        return {};
                    }
                    const char esc = input[pos++];
                    switch (esc)
                    {
                    case '"': out.push_back('"'); break;
                    case '\'': out.push_back('\''); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u':
                    {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) { return {}; }
                        if (cp >= 0xD800u && cp <= 0xDBFFu && pos + 2 <= input.size() && input[pos] == '\\' && input[pos + 1] == 'u')
                        {
                            pos += 2;
                            uint32_t low = 0;
                            if (!parse_hex4(low)) { return {}; }
                            if (low >= 0xDC00u && low <= 0xDFFFu)
                            {
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        out.push_back(esc);
                        break;
                    }
                }
                else
                {
                    out.push_back(c);
                }
            }
            ok = false;
            return {};
        }

        FakeJson parse_value()
        {
            skip_ws();
            if (pos >= input.size())
            {
                ok = false;
                return {};
            }
            const char c = input[pos];
            if (c == '{') { return parse_object(); }
            if (c == '[') { return parse_array(); }
            if (c == '"' || c == '\'')
            {
                std::string s = parse_string();
                return FakeJson(std::move(s));
            }
            if (c == 't')
            {
                if (input.substr(pos, 4) == "true")
                {
                    pos += 4;
                    return FakeJson(true);
                }
                ok = false;
                return {};
            }
            if (c == 'f')
            {
                if (input.substr(pos, 5) == "false")
                {
                    pos += 5;
                    return FakeJson(false);
                }
                ok = false;
                return {};
            }
            if (c == 'n')
            {
                if (input.substr(pos, 4) == "null")
                {
                    pos += 4;
                    return FakeJson(nullptr);
                }
                ok = false;
                return {};
            }
            if (c == '-' || (c >= '0' && c <= '9'))
            {
                return parse_number();
            }
            ok = false;
            return {};
        }

        FakeJson parse_number()
        {
            const size_t start = pos;
            bool is_float = false;
            if (input[pos] == '-') { ++pos; }
            if (pos >= input.size() || !std::isdigit(static_cast<unsigned char>(input[pos])))
            {
                ok = false;
                return {};
            }
            while (pos < input.size() && std::isdigit(static_cast<unsigned char>(input[pos]))) { ++pos; }
            if (pos < input.size() && input[pos] == '.')
            {
                is_float = true;
                ++pos;
                if (pos >= input.size() || !std::isdigit(static_cast<unsigned char>(input[pos])))
                {
                    ok = false;
                    return {};
                }
                while (pos < input.size() && std::isdigit(static_cast<unsigned char>(input[pos]))) { ++pos; }
            }
            if (pos < input.size() && (input[pos] == 'e' || input[pos] == 'E'))
            {
                is_float = true;
                ++pos;
                if (pos < input.size() && (input[pos] == '+' || input[pos] == '-')) { ++pos; }
                if (pos >= input.size() || !std::isdigit(static_cast<unsigned char>(input[pos])))
                {
                    ok = false;
                    return {};
                }
                while (pos < input.size() && std::isdigit(static_cast<unsigned char>(input[pos]))) { ++pos; }
            }
            std::string token(input.substr(start, pos - start));
            char* end = nullptr;
            if (!is_float)
            {
                const long long iv = std::strtoll(token.c_str(), &end, 10);
                if (end == token.c_str() + token.size())
                {
                    return FakeJson(int64_t(iv));
                }
            }
            const double dv = std::strtod(token.c_str(), &end);
            if (end != token.c_str() + token.size())
            {
                ok = false;
                return {};
            }
            return FakeJson(dv);
        }

        FakeJson parse_array()
        {
            ++pos;    // '['
            FakeJson arr = FakeJson::array();
            skip_ws();
            if (pos < input.size() && input[pos] == ']')
            {
                ++pos;
                return arr;
            }
            while (ok && pos < input.size())
            {
                arr.push_back(parse_value());
                if (!ok) { return {}; }
                skip_ws();
                if (pos < input.size() && input[pos] == ',')
                {
                    ++pos;
                    continue;
                }
                if (pos < input.size() && input[pos] == ']')
                {
                    ++pos;
                    return arr;
                }
                ok = false;
                return {};
            }
            ok = false;
            return {};
        }

        FakeJson parse_object()
        {
            ++pos;    // '{'
            FakeJson obj = FakeJson::object();
            skip_ws();
            if (pos < input.size() && input[pos] == '}')
            {
                ++pos;
                return obj;
            }
            while (ok && pos < input.size())
            {
                skip_ws();
                std::string key = parse_string();
                if (!ok) { return {}; }
                skip_ws();
                if (pos >= input.size() || input[pos] != ':')
                {
                    ok = false;
                    return {};
                }
                ++pos;
                FakeJson val = parse_value();
                if (!ok) { return {}; }
                obj.value_map()[std::move(key)] = std::move(val);
                skip_ws();
                if (pos < input.size() && input[pos] == ',')
                {
                    ++pos;
                    continue;
                }
                if (pos < input.size() && input[pos] == '}')
                {
                    ++pos;
                    return obj;
                }
                ok = false;
                return {};
            }
            ok = false;
            return {};
        }
    };

public:
    using exception = std::exception;
    enum class error_handler_t
    {
        strict,
        replace,
        ignore
    };

    FakeJson() = default;
    FakeJson(std::nullptr_t) : value_(nullptr) {}
    FakeJson(bool v) : value_(v) {}
    FakeJson(int v) : value_(int64_t(v)) {}
    FakeJson(unsigned v) : value_(int64_t(v)) {}
    FakeJson(long v) : value_(int64_t(v)) {}
    FakeJson(unsigned long v) : value_(int64_t(v)) {}
    FakeJson(long long v) : value_(int64_t(v)) {}
    FakeJson(unsigned long long v) : value_(int64_t(v)) {}
    FakeJson(double v) : value_(v) {}
    FakeJson(float v) : value_(double(v)) {}
    FakeJson(const std::string& v) : value_(v) {}
    FakeJson(std::string&& v) : value_(std::move(v)) {}
    FakeJson(std::string_view v) : value_(std::string(v)) {}
    FakeJson(const char* v) : value_(v ? std::string(v) : std::string()) {}

    template <typename T>
    FakeJson(const std::vector<T>& v)
    {
        value_ = ArrayType();
        auto& arr = std::get<ArrayType>(value_);
        arr.reserve(v.size());
        for (const auto& v1 : v)
        {
            arr.emplace_back(v1);
        }
    }

    template <typename T, size_t N>
    FakeJson(const std::array<T, N>& v)
    {
        value_ = ArrayType();
        auto& arr = std::get<ArrayType>(value_);
        arr.reserve(N);
        for (const auto& v1 : v)
        {
            arr.emplace_back(v1);
        }
    }

    template <typename T>
    FakeJson(const std::map<std::string, T>& m)
    {
        value_ = MapType();
        auto& mp = std::get<MapType>(value_);
        for (const auto& p : m)
        {
            mp[p.first] = p.second;
        }
    }

    template <typename T>
    FakeJson(const std::pair<std::string, T>& p)
    {
        (*this)[p.first] = p.second;
    }

    template <typename T>
    FakeJson(const std::pair<const char*, T>& p)
    {
        (*this)[p.first] = p.second;
    }

    FakeJson(std::initializer_list<FakeJson> list)
    {
        bool is_object_list = list.size() > 0;
        for (const auto& item : list)
        {
            if (!item.isVector() || item.size() != 2 || !item[0].isString())
            {
                is_object_list = false;
                break;
            }
        }
        if (is_object_list)
        {
            value_ = MapType();
            auto& mp = std::get<MapType>(value_);
            for (const auto& item : list)
            {
                mp[item[0].get<std::string>()] = item[1];
            }
        }
        else
        {
            value_ = ArrayType(list.begin(), list.end());
        }
    }

    static FakeJson object()
    {
        FakeJson j;
        j.value_ = MapType();
        return j;
    }

    static FakeJson array(std::initializer_list<FakeJson> list = {})
    {
        FakeJson j;
        j.value_ = ArrayType(list.begin(), list.end());
        return j;
    }

    template <typename T>
    bool isType() const { return std::holds_alternative<T>(value_); }

    bool isInt() const { return value_.index() == type_int; }
    bool isDouble() const { return value_.index() == type_double; }
    bool isString() const { return value_.index() == type_string; }
    bool isBool() const { return value_.index() == type_bool; }
    bool isNull() const { return value_.index() == type_null; }
    bool isValue() const { return value_.index() != type_null && value_.index() != type_map && value_.index() != type_vector; }
    bool isMap() const { return value_.index() == type_map; }
    bool isVector() const { return value_.index() == type_vector; }

    int toInt() const { return int(std::get<int64_t>(value_)); }
    double toDouble() const { return isDouble() ? std::get<double>(value_) : double(std::get<int64_t>(value_)); }
    std::string toString() const { return std::get<std::string>(value_); }
    bool toBool() const { return std::get<bool>(value_); }

    // JSON compatibility predicates
    bool is_null() const { return isNull() && !discarded_; }
    bool is_discarded() const { return discarded_; }
    bool is_number() const { return isInt() || isDouble(); }
    bool is_string() const { return isString(); }
    bool is_boolean() const { return isBool(); }
    bool is_object() const { return isMap(); }
    bool is_array() const { return isVector(); }
    bool is_number_int() const { return isInt(); }
    bool is_number_integer() const { return isInt(); }
    bool is_number_unsigned() const { return isInt() && std::get<int64_t>(value_) >= 0; }
    bool is_number_float() const { return isDouble(); }

    template <typename T>
    T get() const
    {
        using Decay = std::decay_t<T>;
        if constexpr (std::is_same_v<Decay, FakeJson>)
        {
            return *this;
        }
        else if constexpr (std::is_same_v<Decay, bool>)
        {
            return std::get<bool>(value_);
        }
        else if constexpr (std::is_same_v<Decay, std::string>)
        {
            return std::get<std::string>(value_);
        }
        else if constexpr (std::is_integral_v<Decay>)
        {
            if (isInt()) { return static_cast<Decay>(std::get<int64_t>(value_)); }
            return static_cast<Decay>(std::get<double>(value_));
        }
        else if constexpr (std::is_floating_point_v<Decay>)
        {
            if (isDouble()) { return static_cast<Decay>(std::get<double>(value_)); }
            return static_cast<Decay>(std::get<int64_t>(value_));
        }
        else if constexpr (is_std_vector<Decay>::value)
        {
            const auto& arr = std::get<ArrayType>(value_);
            Decay out;
            out.reserve(arr.size());
            for (const auto& item : arr)
            {
                out.push_back(item.get<typename Decay::value_type>());
            }
            return out;
        }
        else if constexpr (is_std_array<Decay>::value)
        {
            const auto& arr = std::get<ArrayType>(value_);
            Decay out{};
            if (arr.size() != out.size())
            {
                throw std::runtime_error("FakeJson array size mismatch");
            }
            for (size_t i = 0; i < out.size(); ++i)
            {
                out[i] = arr[i].get<typename Decay::value_type>();
            }
            return out;
        }
        else
        {
            return std::get<Decay>(value_);
        }
    }

    FakeJson& operator[](size_t v) { return value_vector().at(v); }
    const FakeJson& operator[](size_t v) const { return std::get<ArrayType>(value_).at(v); }
    FakeJson& operator[](int v) { return value_vector().at(size_t(v)); }
    const FakeJson& operator[](int v) const { return std::get<ArrayType>(value_).at(size_t(v)); }

    FakeJson& operator[](const std::string& v) { return value_map()[v]; }
    const FakeJson& operator[](const std::string& v) const { return at(v); }
    FakeJson& operator[](const char* v) { return value_map()[std::string(v)]; }
    const FakeJson& operator[](const char* v) const { return at(std::string(v)); }

    FakeJson& at(const std::string& key)
    {
        if (!isMap()) { throw std::out_of_range("FakeJson::at(key) on non-object"); }
        return std::get<MapType>(value_).at(key);
    }

    const FakeJson& at(const std::string& key) const
    {
        if (!isMap()) { throw std::out_of_range("FakeJson::at(key) on non-object"); }
        return std::get<MapType>(value_).at(key);
    }

    FakeJson& at(size_t index)
    {
        if (!isVector()) { throw std::out_of_range("FakeJson::at(index) on non-array"); }
        return std::get<ArrayType>(value_).at(index);
    }

    const FakeJson& at(size_t index) const
    {
        if (!isVector()) { throw std::out_of_range("FakeJson::at(index) on non-array"); }
        return std::get<ArrayType>(value_).at(index);
    }

    bool contains(const std::string& key) const
    {
        if (!isMap()) { return false; }
        return std::get<MapType>(value_).count(key) > 0;
    }

    bool contains(const char* key) const
    {
        return key && contains(std::string(key));
    }

    template <typename T>
    T value(const std::string& key, const T& default_value) const
    {
        if (!isMap()) { return default_value; }
        const auto& mp = std::get<MapType>(value_);
        auto it = mp.find(key);
        if (it == mp.end() || it->second.isNull()) { return default_value; }
        return it->second.get<T>();
    }

    std::string value(const std::string& key, const char* default_value) const
    {
        return value<std::string>(key, default_value ? std::string(default_value) : std::string());
    }

    size_t size() const
    {
        if (isVector()) { return std::get<ArrayType>(value_).size(); }
        if (isMap()) { return std::get<MapType>(value_).size(); }
        if (isNull()) { return 0; }
        return 1;
    }

    bool empty() const
    {
        if (isVector()) { return std::get<ArrayType>(value_).empty(); }
        if (isMap()) { return std::get<MapType>(value_).empty(); }
        return isNull();
    }

    void pushBack(const FakeJson& v) { value_vector().push_back(v); }
    void push_back(const FakeJson& v) { value_vector().push_back(v); }
    void push_back(FakeJson&& v) { value_vector().push_back(std::move(v)); }

    template <typename... Args>
    FakeJson& emplace_back(Args&&... args)
    {
        return value_vector().emplace_back(std::forward<Args>(args)...);
    }

    FakeJson& back() { return value_vector().back(); }
    const FakeJson& back() const { return std::get<ArrayType>(value_).back(); }
    FakeJson& front() { return value_vector().front(); }
    const FakeJson& front() const { return std::get<ArrayType>(value_).front(); }

    ArrayType::iterator begin() { return value_vector().begin(); }
    ArrayType::iterator end() { return value_vector().end(); }
    ArrayType::const_iterator begin() const
    {
        static const ArrayType empty_arr;
        return isVector() ? std::get<ArrayType>(value_).begin() : empty_arr.begin();
    }
    ArrayType::const_iterator end() const
    {
        static const ArrayType empty_arr;
        return isVector() ? std::get<ArrayType>(value_).end() : empty_arr.end();
    }

    MapType& items() { return value_map(); }
    const MapType& items() const
    {
        static const MapType empty_map;
        return isMap() ? std::get<MapType>(value_) : empty_map;
    }

    void erase(const std::string& v) { value_map().erase(v); }

    void update(const FakeJson& other)
    {
        if (!other.isMap()) { return; }
        auto& dst = value_map();
        for (const auto& [k, v] : std::get<MapType>(other.value_))
        {
            dst[k] = v;
        }
    }

    void erase(int v)
    {
        if (v >= 0 && size_t(v) < value_vector().size()) { value_vector().erase(value_vector().begin() + v); }
    }

    void clear()
    {
        value_ = nullptr;
        discarded_ = false;
    }

    bool exist(const std::string& v) const { return contains(v); }

    bool exist(int v) const { return isVector() && v >= 0 && size_t(v) < std::get<ArrayType>(value_).size(); }

    bool isPrintable() const
    {
        return isInt() || isDouble() || isString() || isBool() || isNull();
    }

    bool isNum() const { return isInt() || isDouble(); }

    friend bool operator==(const FakeJson& lhs, const FakeJson& rhs)
    {
        if (lhs.discarded_ != rhs.discarded_) { return false; }
        if (lhs.isInt() && rhs.isDouble()) { return double(std::get<int64_t>(lhs.value_)) == std::get<double>(rhs.value_); }
        if (lhs.isDouble() && rhs.isInt()) { return std::get<double>(lhs.value_) == double(std::get<int64_t>(rhs.value_)); }
        return lhs.value_ == rhs.value_;
    }

    friend bool operator!=(const FakeJson& lhs, const FakeJson& rhs) { return !(lhs == rhs); }

    friend bool operator<(const FakeJson& lhs, const FakeJson& rhs)
    {
        if (lhs.isInt() && rhs.isInt()) { return std::get<int64_t>(lhs.value_) < std::get<int64_t>(rhs.value_); }
        if (lhs.isNum() && rhs.isNum()) { return lhs.toDouble() < rhs.toDouble(); }
        if (lhs.isString() && rhs.isString()) { return std::get<std::string>(lhs.value_) < std::get<std::string>(rhs.value_); }
        return lhs.value_.index() < rhs.value_.index();
    }

    friend bool operator>(const FakeJson& lhs, const FakeJson& rhs) { return rhs < lhs; }
    friend bool operator<=(const FakeJson& lhs, const FakeJson& rhs) { return !(rhs < lhs); }
    friend bool operator>=(const FakeJson& lhs, const FakeJson& rhs) { return !(lhs < rhs); }

    std::string to_string(bool narrow = true, int space = 0) const
    {
        if (isInt()) { return std::to_string(std::get<int64_t>(value_)); }
        if (isDouble()) { return std::to_string(std::get<double>(value_)); }
        if (isString()) { return escape_string(std::get<std::string>(value_)); }
        if (isBool()) { return std::get<bool>(value_) ? "true" : "false"; }
        if (isNull()) { return "null"; }
        if (isMap())
        {
            const auto& mp = std::get<MapType>(value_);
            if (mp.empty()) { return "{}"; }
            std::string res = narrow ? "{" : "{\n";
            bool first = true;
            for (const auto& [k, v] : mp)
            {
                if (!first) { res += narrow ? "," : ",\n"; }
                first = false;
                if (!narrow) { res.append(size_t(space + 4), ' '); }
                res += escape_string(k);
                res += narrow ? ":" : ": ";
                res += v.to_string(narrow, space + 4);
            }
            if (!narrow)
            {
                res.push_back('\n');
                res.append(size_t(space), ' ');
            }
            res.push_back('}');
            return res;
        }
        if (isVector())
        {
            const auto& arr = std::get<ArrayType>(value_);
            if (arr.empty()) { return "[]"; }
            std::string res = narrow ? "[" : "[\n";
            bool first = true;
            for (const auto& i : arr)
            {
                if (!first) { res += narrow ? "," : ",\n"; }
                first = false;
                if (!narrow) { res.append(size_t(space + 4), ' '); }
                res += i.to_string(narrow, space + 4);
            }
            if (!narrow)
            {
                res.push_back('\n');
                res.append(size_t(space), ' ');
            }
            res.push_back(']');
            return res;
        }
        return "";
    }

    static FakeJson parse(std::string_view str, std::nullptr_t = nullptr, bool allow_exceptions = true)
    {
        if (str.size() >= 3 && static_cast<unsigned char>(str[0]) == 0xEFu && static_cast<unsigned char>(str[1]) == 0xBBu && static_cast<unsigned char>(str[2]) == 0xBFu)
        {
            str.remove_prefix(3);
        }
        Parser parser{ str, 0, true };
        FakeJson result = parser.parse_value();
        parser.skip_ws();
        if (!parser.ok || parser.pos != str.size())
        {
            if (allow_exceptions)
            {
                throw std::runtime_error("FakeJson::parse failed");
            }
            FakeJson bad;
            bad.discarded_ = true;
            return bad;
        }
        return result;
    }

    static FakeJson parse(std::istream& is, std::nullptr_t = nullptr, bool allow_exceptions = true)
    {
        std::string content((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
        return parse(std::string_view(content), nullptr, allow_exceptions);
    }

    std::string allToString(bool narrow = true) const
    {
        return to_string(narrow, 0);
    }

    std::string dump(int space = 0, char /*indent_char*/ = ' ', bool /*ensure_ascii*/ = false, error_handler_t /*error_handler*/ = error_handler_t::strict) const
    {
        return allToString(space <= 0);
    }
};
