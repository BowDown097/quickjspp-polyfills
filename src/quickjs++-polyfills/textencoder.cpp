#include "textencoder.h"
#include <unicode/ucnv.h>
#include <unicode/ustring.h>

#define THROW_UNEXPECTED_ICU_ERROR() \
    throw exception(ctx, JS_INTERNAL_ERROR, "unexpected error: %s", u_errorName(status))

namespace qjs::polyfills
{
    value TextEncoder::encode(JSContext* ctx, std::u16string_view string)
    {
        if (string.size() > INT32_MAX)
            throw exception(ctx, JS_INTERNAL_ERROR, "string exceeds maximum acceptable size (INT32_MAX)");

        auto* input = reinterpret_cast<const UChar*>(string.data());
        auto inputLength = static_cast<int32_t>(string.size());

        UErrorCode status = U_ZERO_ERROR;
        int32_t outputLength = 0;

        // calculate output length
        u_strToUTF8WithSub(nullptr, 0, &outputLength, input, inputLength, 0xFFFD, nullptr, &status);
        if (U_FAILURE(status) && status != U_BUFFER_OVERFLOW_ERROR)
            THROW_UNEXPECTED_ICU_ERROR();

        // create Uint8Array
        value lengthArg(ctx, JS_NewInt32(ctx, outputLength));
        value result(ctx, JS_NewTypedArray(ctx, 1, &lengthArg.v, JS_TYPED_ARRAY_UINT8));

        size_t bufferLength = 0;
        auto* buffer = reinterpret_cast<char*>(JS_GetUint8Array(ctx, &bufferLength, result.v));
        if (!buffer)
            throw exception(ctx);

        // encode into Uint8Array
        status = U_ZERO_ERROR;
        u_strToUTF8WithSub(buffer, bufferLength, nullptr, input, inputLength, 0xFFFD, nullptr, &status);
        if (U_FAILURE(status))
            THROW_UNEXPECTED_ICU_ERROR();

        return result;
    }

    value TextEncoder::encodeInto(JSContext* ctx, std::u16string_view string, JSValue uint8Array)
    {
        // get actual Uint8Array
        size_t bufferLength = 0;
        auto* buffer = reinterpret_cast<char*>(JS_GetUint8Array(ctx, &bufferLength, uint8Array));
        if (!buffer)
            throw exception(ctx);

        // create UTF-8 converter
        UErrorCode status = U_ZERO_ERROR;
        std::unique_ptr<UConverter, decltype(&ucnv_close)> converter(
            ucnv_open("UTF-8", &status), &ucnv_close);
        if (U_FAILURE(status))
            THROW_UNEXPECTED_ICU_ERROR();

        // encode into Uint8Array
        auto* source = reinterpret_cast<const UChar*>(string.data());
        auto* target = buffer;

        status = U_ZERO_ERROR;
        ucnv_fromUnicode(
            converter.get(),
            &target, target + bufferLength,
            &source, source + string.size(),
            nullptr,
            true,
            &status);

        // target being too small is NOT an error for encodeInto()
        if (U_FAILURE(status) && status != U_BUFFER_OVERFLOW_ERROR)
            THROW_UNEXPECTED_ICU_ERROR();

        value result(ctx, JS_NewObject(ctx));
        result["read"] = static_cast<size_t>(source - reinterpret_cast<const UChar*>(string.data()));
        result["written"] = static_cast<size_t>(target - buffer);
        return result;
    }

    void TextEncoder::install(context& ctx)
    {
        class_registrar<TextEncoder>(ctx)
            .constructor<>()
            .member<&TextEncoder::encode>()
            .member<&TextEncoder::encodeInto>();
    }
}