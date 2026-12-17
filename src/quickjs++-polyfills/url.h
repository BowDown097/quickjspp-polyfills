#pragma once
#include "urlsearchparams.h"

#define QJS_URL_GETTER(component, title) \
    std::string get##title() { return std::string(m_url.get_##component()); }

#define QJS_URL_GETTER_SETTER(component, title) \
    QJS_URL_GETTER(component, title) \
    void set##title(std::string_view input) { m_url.set_##component(input); }

namespace qjs::polyfills
{
    class URL
    {
    public:
        URL(JSContext* ctx, ada::url_aggregator url) : m_ctx(ctx), m_url(std::move(url)) {}
        URL(JSContext* ctx, std::string_view url, std::optional<std::string_view> base);
        static void install(context& ctx);

        QJS_URL_GETTER_SETTER(hash, Hash)
        QJS_URL_GETTER_SETTER(host, Host)
        QJS_URL_GETTER_SETTER(hostname, Hostname)
        QJS_URL_GETTER_SETTER(href, Href)
        QJS_URL_GETTER(origin, Origin)
        QJS_URL_GETTER_SETTER(password, Password)
        QJS_URL_GETTER_SETTER(pathname, Pathname)
        QJS_URL_GETTER_SETTER(port, Port)
        QJS_URL_GETTER_SETTER(protocol, Protocol)
        QJS_URL_GETTER_SETTER(search, Search)
        QJS_URL_GETTER_SETTER(username, Username)
        std::shared_ptr<URLSearchParams> getSearchParams();

        static bool canParse(
            std::string_view url, std::optional<std::string_view> base);
        static std::shared_ptr<URL> parse(
            JSContext* ctx, std::string_view url, std::optional<std::string_view> base);
    private:
        JSContext* m_ctx;
        ada::url_aggregator m_url;
    };
}