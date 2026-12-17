#pragma once
#include <quickjs++/quickjs_fwd.h>
#include <string>
#include <vector>

namespace qjs::polyfills
{
    class Navigator
    {
    public:
        Navigator();
        static void install(context& ctx);

        int deviceMemory() const { return m_deviceMemory; }
        int hardwareConcurrency() const { return m_hardwareConcurrency; }
        const std::string& language() const { return m_languages.at(0); }
        const std::vector<std::string>& languages() const { return m_languages; }
    private:
        int m_deviceMemory;
        int m_hardwareConcurrency;
        std::vector<std::string> m_languages;

        static std::vector<std::string> getLanguages();
        static uint64_t getTotalRamBytes();
        static int getTotalRamGb();
    };
}