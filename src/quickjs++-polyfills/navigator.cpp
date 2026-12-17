#include "navigator.h"
#include <quickjs++/context.h>
#include <thread>
#include <unicode/locid.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#elif defined(__unix__)
#include <sys/sysinfo.h>
#endif

namespace qjs::polyfills
{
    Navigator::Navigator()
        : m_deviceMemory(getTotalRamGb()),
          m_hardwareConcurrency(std::thread::hardware_concurrency()),
          m_languages(getLanguages()) {}

    std::vector<std::string> Navigator::getLanguages()
    {
        std::vector<std::string> result;

    #if defined(_WIN32)
        ULONG numLanguages = 0;
        ULONG bufSz = 0;
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &numLanguages, nullptr, &bufSz))
        {
            auto languages = std::make_unique_for_overwrite<WCHAR[]>(bufSz);
            if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &numLanguages, languages.get(), &bufSz))
            {
                const WCHAR* buf = languages.get();
                for (ULONG i = 0; i < numLanguages; ++i)
                {
                    // language tags are ASCII only, so this will suffice
                    const size_t len = wcslen(buf);
                    std::string& str = result.emplace_back();
                    str.reserve(len);
                    for (size_t j = 0; j < len; ++j)
                        str.push_back(static_cast<char>(buf[j]));
                    buf += len + 1;
                }
            }
        }
    #elif defined(__APPLE__)
        if (CFArrayRef languages = CFLocaleCopyPreferredLanguages())
        {
            for (CFIndex i = 0; i < CFArrayGetCount(languages); ++i)
            {
                auto language = static_cast<CFStringRef>(CFArrayGetValueAtIndex(languages, i));
                const CFIndex maxSize = CFStringGetMaximumSizeForEncoding(
                    CFStringGetLength(language), kCFStringEncodingUTF8);
                auto buf = std::make_unique_for_overwrite<char[]>(maxSize + 1);
                if (CFStringGetCString(language, buf.get(), maxSize + 1, kCFStringEncodingUTF8))
                    result.emplace_back(buf.get());
            }
            CFRelease(languages);
        }
    #else
        if (const char* languages = std::getenv("LANGUAGE"); languages && *languages)
        {
            for (auto lr : std::string_view(languages) | std::views::split(':'))
            {
                // must use std::string here, because a string_view would not be null-terminated
                std::string language(lr.begin(), lr.end());
                if (language == "C" || language == "POSIX")
                    continue;

                UErrorCode status = U_ZERO_ERROR;
                int32_t length = uloc_canonicalize(language.c_str(), nullptr, 0, &status);
                if (U_FAILURE(status) && status != U_BUFFER_OVERFLOW_ERROR)
                    continue;

                status = U_ZERO_ERROR;
                auto canonical = std::make_unique_for_overwrite<char[]>(length + 1);
                uloc_canonicalize(language.c_str(), canonical.get(), length + 1, &status);
                if (U_FAILURE(status))
                    continue;

                status = U_ZERO_ERROR;
                length = uloc_toLanguageTag(canonical.get(), nullptr, 0, true, &status);
                if (U_FAILURE(status) && status != U_BUFFER_OVERFLOW_ERROR)
                    continue;

                status = U_ZERO_ERROR;
                auto tag = std::make_unique_for_overwrite<char[]>(length + 1);
                uloc_toLanguageTag(canonical.get(), tag.get(), length + 1, true, &status);
                if (U_SUCCESS(status))
                    result.emplace_back(tag.get());
            }
        }
    #endif

        if (result.empty())
        {
            UErrorCode status = U_ZERO_ERROR;
            auto tag = icu::Locale::getDefault().toLanguageTag<std::string>(status);
            if (U_SUCCESS(status))
                result.push_back(std::move(tag));
        }

        return result;
    }

    uint64_t Navigator::getTotalRamBytes()
    {
    #if defined(_WIN32)
        MEMORYSTATUSEX status;
        status.dwLength = sizeof(status);
        if (GlobalMemoryStatusEx(&status))
            return static_cast<uint64_t>(status.ullTotalPhys);
    #elif defined(__APPLE__)
        uint64_t size{};
        size_t len = sizeof(size);
        if (sysctlbyname("hw.memsize", &size, &len, nullptr, 0) == 0)
            return size;
    #elif defined(__unix__)
        struct sysinfo info;
        if (sysinfo(&info) == 0)
            return static_cast<uint64_t>(info.totalram) * static_cast<uint64_t>(info.mem_unit);
    #endif
        return 0;
    }

    int Navigator::getTotalRamGb()
    {
        uint64_t bytes = getTotalRamBytes();
        if (bytes == 0) [[unlikely]]
            return 0;

        double gb = bytes / (1024.0 * 1024.0 * 1024.0);
        double exp = std::round(std::log2(gb));
        return static_cast<int>(std::pow(2, exp));
    }

    void Navigator::install(context& ctx)
    {
        class_registrar<Navigator>(ctx)
            .property<&Navigator::deviceMemory>("deviceMemory")
            .property<&Navigator::hardwareConcurrency>("hardwareConcurrency")
            .property<&Navigator::language>("language")
            .property<&Navigator::languages>("languages");

        ctx.global()["navigator"] = std::make_shared<Navigator>();
    }
}