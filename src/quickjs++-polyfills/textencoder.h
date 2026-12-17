#pragma once
#include <quickjs++/context.h>

namespace qjs::polyfills
{
    struct TextEncoder
    {
        value encode(JSContext* ctx, std::u16string_view string);
        value encodeInto(JSContext* ctx, std::u16string_view string, JSValue uint8Array);
        static void install(context& ctx);
    };
}