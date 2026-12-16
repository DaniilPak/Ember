#pragma once

#include <functional>
#include <string>

// Console variables: named, typed values that any module can declare as a static and that
// can be changed at runtime by name ("r.Exposure 1.5") or from the command line
// ("-set r.Exposure=1.5").

namespace ember {

class CVarBase {
public:
    CVarBase(const char* name, const char* help);
    virtual ~CVarBase() = default;

    const char* Name() const { return name_; }
    const char* Help() const { return help_; }

    virtual bool SetFromString(const std::string& value) = 0;
    virtual std::string ToString() const = 0;

private:
    const char* name_;
    const char* help_;
};

class CVarRegistry {
public:
    static CVarRegistry& Get();

    void Register(CVarBase* cvar);
    CVarBase* Find(const std::string& name) const;
    void ForEach(const std::function<void(CVarBase&)>& fn) const;

    // "name value" sets, "name" alone prints. Returns false for an unknown name or a bad value.
    bool Exec(const std::string& line, std::string* output = nullptr);

    // Consumes every "-set name=value" pair. Returns the number applied.
    int ApplyCommandLine(int argc, char** argv);

private:
    struct Impl;
    Impl* impl_;
    CVarRegistry();
};

namespace detail {
bool ParseCVar(const std::string& text, int& out);
bool ParseCVar(const std::string& text, float& out);
bool ParseCVar(const std::string& text, bool& out);
std::string PrintCVar(int value);
std::string PrintCVar(float value);
std::string PrintCVar(bool value);
} // namespace detail

template <typename T>
class TCVar final : public CVarBase {
public:
    TCVar(const char* name, T defaultValue, const char* help) : CVarBase(name, help), value_(defaultValue) {}

    T Get() const { return value_; }
    void Set(T value) { value_ = value; }

    bool SetFromString(const std::string& value) override
    {
        T parsed{};
        if (!detail::ParseCVar(value, parsed)) return false;
        value_ = parsed;
        return true;
    }
    std::string ToString() const override { return detail::PrintCVar(value_); }

private:
    T value_;
};

} // namespace ember
