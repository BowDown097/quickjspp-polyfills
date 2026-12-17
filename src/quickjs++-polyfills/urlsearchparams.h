#pragma once
#include <ada.h>
#include <quickjs++/value.h>

namespace qjs::polyfills
{
    class URLSearchParams
    {
        friend class URL;
    public:
        URLSearchParams(JSContext* ctx, ada::url_aggregator* parentUrl)
            : m_ctx(ctx), m_params(parentUrl->get_search()), m_parentUrl(parentUrl) {}
        URLSearchParams(JSContext* ctx, const std::optional<value>& options);
        static void install(context& ctx);

        void append(std::string_view name, std::string_view value);
        void delete_(std::string_view name, std::optional<std::string_view> value);
        std::vector<ada::key_value_view_pair> entries();
        void forEach(const value& callback, const std::optional<value>& thisArg);
        JSValue get(std::string_view name);
        std::vector<std::string> getAll(std::string_view name);
        bool has(std::string_view name, std::optional<std::string_view> value);
        std::vector<std::string_view> keys();
        void set(std::string_view name, std::string_view value);
        void sort();
        std::string toString();
        std::vector<std::string_view> values();
    private:
        JSContext* m_ctx;
        ada::url_search_params m_params;
        ada::url_aggregator* m_parentUrl{};

        void updateParentUrl();
    };
}