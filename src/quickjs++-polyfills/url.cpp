#include "url.h"
#include <quickjs++/context.h>

namespace qjs::polyfills
{
    std::pair<ada::result<ada::url_aggregator>, std::string_view>
    parseUrl(std::string_view url, std::optional<std::string_view> base)
    {
        if (base.has_value())
        {
            if (auto baseResult = ada::parse(base.value()))
                return { ada::parse(url, &baseResult.value()), url };
            else
                return { {}, base.value() };
        }

        return { ada::parse(url), url };
    }

    URL::URL(JSContext* ctx, std::string_view url, std::optional<std::string_view> base)
        : m_ctx(ctx)
    {
        auto [result, culprit] = parseUrl(url, base);
        if (!result)
            throw exception(m_ctx, JS_TYPE_ERROR, "%s is not a valid URL.", culprit.data());
        m_url = std::move(result.value());
    }

    bool URL::canParse(std::string_view url, std::optional<std::string_view> base)
    {
        if (base.has_value())
            return ada::can_parse(url, &base.value());
        else
            return ada::can_parse(url);
    }

    std::shared_ptr<URLSearchParams> URL::getSearchParams()
    {
        return std::make_shared<URLSearchParams>(m_ctx, &m_url);
    }

    std::shared_ptr<URL> URL::parse(
        JSContext* ctx, std::string_view url, std::optional<std::string_view> base)
    {
        auto [result, _] = parseUrl(url, base);
        if (!result)
            return nullptr;
        return std::make_shared<URL>(ctx, std::move(result.value()));
    }

    void URL::install(context& ctx)
    {
        class_registrar<URL>(ctx)
            .constructor<JSContext*, std::string_view, std::optional<std::string_view>>()
            .property<&URL::getHash, &URL::setHash>("hash")
            .property<&URL::getHost, &URL::setHost>("host")
            .property<&URL::getHostname, &URL::setHostname>("hostname")
            .property<&URL::getHref, &URL::setHref>("href")
            .property<&URL::getOrigin>("origin")
            .property<&URL::getPassword, &URL::setPassword>("password")
            .property<&URL::getPathname, &URL::setPathname>("pathname")
            .property<&URL::getPort, &URL::setPort>("port")
            .property<&URL::getProtocol, &URL::setProtocol>("protocol")
            .property<&URL::getSearch, &URL::setSearch>("search")
            .property<&URL::getSearchParams>("searchParams")
            .property<&URL::getUsername, &URL::setUsername>("username")
            .member<&URL::getHref>("toJSON")
            .member<&URL::getHref>("toString")
            .static_member<&URL::canParse>()
            .static_member<&URL::parse>();
    }
}