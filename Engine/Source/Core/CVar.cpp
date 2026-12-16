#include "Core/CVar.h"

#include "Core/Log.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace ember {

struct CVarRegistry::Impl {
    std::map<std::string, CVarBase*> cvars;
};

CVarRegistry::CVarRegistry() : impl_(new Impl) {}

CVarRegistry& CVarRegistry::Get()
{
    // Leaked on purpose: cvars are statics in many translation units and must be able to
    // register no matter which one initialises first.
    static CVarRegistry* registry = new CVarRegistry();
    return *registry;
}

CVarBase::CVarBase(const char* name, const char* help) : name_(name), help_(help)
{
    CVarRegistry::Get().Register(this);
}

void CVarRegistry::Register(CVarBase* cvar)
{
    bool inserted = impl_->cvars.emplace(cvar->Name(), cvar).second;
    if (!inserted) EMBER_WARN(CVar, "'%s' is registered twice", cvar->Name());
}

CVarBase* CVarRegistry::Find(const std::string& name) const
{
    auto it = impl_->cvars.find(name);
    return it == impl_->cvars.end() ? nullptr : it->second;
}

void CVarRegistry::ForEach(const std::function<void(CVarBase&)>& fn) const
{
    for (auto& entry : impl_->cvars) fn(*entry.second);
}

bool CVarRegistry::Exec(const std::string& line, std::string* output)
{
    size_t begin = line.find_first_not_of(" \t");
    if (begin == std::string::npos) return false;
    size_t nameEnd = line.find_first_of(" \t=", begin);
    std::string name = line.substr(begin, nameEnd == std::string::npos ? std::string::npos : nameEnd - begin);

    CVarBase* cvar = Find(name);
    if (!cvar) {
        if (output) *output = "unknown variable '" + name + "'";
        return false;
    }

    size_t valueBegin = nameEnd == std::string::npos ? std::string::npos : line.find_first_not_of(" \t=", nameEnd);
    if (valueBegin == std::string::npos) {
        if (output) *output = name + " = " + cvar->ToString() + "  (" + cvar->Help() + ")";
        return true;
    }

    size_t valueEnd = line.find_last_not_of(" \t");
    std::string value = line.substr(valueBegin, valueEnd - valueBegin + 1);
    if (!cvar->SetFromString(value)) {
        if (output) *output = "bad value '" + value + "' for " + name;
        return false;
    }
    if (output) *output = name + " = " + cvar->ToString();
    return true;
}

int CVarRegistry::ApplyCommandLine(int argc, char** argv)
{
    int applied = 0;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "-set") != 0) continue;
        std::string message;
        if (Exec(argv[i + 1], &message)) {
            ++applied;
            EMBER_LOG(CVar, "%s", message.c_str());
        } else {
            EMBER_WARN(CVar, "%s", message.c_str());
        }
        ++i;
    }
    return applied;
}

namespace detail {

bool ParseCVar(const std::string& text, int& out)
{
    char* end = nullptr;
    long v = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0') return false;
    out = static_cast<int>(v);
    return true;
}

bool ParseCVar(const std::string& text, float& out)
{
    char* end = nullptr;
    float v = std::strtof(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0') return false;
    out = v;
    return true;
}

bool ParseCVar(const std::string& text, bool& out)
{
    if (text == "1" || text == "true" || text == "on") { out = true; return true; }
    if (text == "0" || text == "false" || text == "off") { out = false; return true; }
    return false;
}

std::string PrintCVar(int value) { return std::to_string(value); }

std::string PrintCVar(float value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%g", value);
    return buffer;
}

std::string PrintCVar(bool value) { return value ? "1" : "0"; }

} // namespace detail

} // namespace ember
