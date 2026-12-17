#pragma once
#include "quickjs++-polyfills/navigator.h"

#ifdef QJSPP_ENABLE_ICU_POLYFILLS
#include "quickjs++-polyfills/intl.h"
#include "quickjs++-polyfills/textencoder.h"
#endif

#ifdef QJSPP_ENABLE_URL_POLYFILLS
#include "quickjs++-polyfills/url.h"
#endif

namespace qjs::polyfills
{
    void install(context& ctx)
    {
        Navigator::install(ctx);
    #ifdef QJSPP_ENABLE_ICU_POLYFILLS
        Intl::install(ctx);
        TextEncoder::install(ctx);
    #endif
    #ifdef QJSPP_ENABLE_URL_POLYFILLS
        URLSearchParams::install(ctx);
        URL::install(ctx);
    #endif
    }
}