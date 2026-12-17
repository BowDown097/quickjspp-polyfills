#include "intl.h"
#include <algorithm>
#include <quickjs++/context.h>
#include <unicode/casemap.h>
#include <unicode/dtptngen.h>
#include <unicode/localematcher.h>

#define THROW_INCOMPATIBLE_OPTIONS(a, b) \
    throw exception(m_ctx, JS_TYPE_ERROR, "can't set option " a " when " b " is used")
#define THROW_INTERNAL_ERROR(value) \
    throw exception(m_ctx, JS_INTERNAL_ERROR, "unexpected formatting error: %s", value)
#define THROW_INVALID_VALUE_FMT(name, value, fmt) \
    throw exception(m_ctx, JS_RANGE_ERROR, "invalid value " fmt " for option " name, value)
#define THROW_INVALID_VALUE(name, value) THROW_INVALID_VALUE_FMT(name, value, "\"%s\"")
#define THROW_UNDEFINED_STYLE(formatter, name) \
    throw exception(m_ctx, JS_TYPE_ERROR, "undefined " name " in " formatter "() with " name " style")

template<> struct qjs::js_traits<icu::UnicodeString>
{
    static icu::UnicodeString unwrap(JSContext* ctx, JSValueConst v)
    {
        auto sv = js_traits<std::u16string_view>::unwrap(ctx, v);
        return icu::UnicodeString(sv.data(), sv.size());
    }

    static JSValue wrap(JSContext* ctx, const icu::UnicodeString& v)
    {
        return JS_NewStringUTF16(ctx, reinterpret_cast<const uint16_t*>(v.getBuffer()), v.length());
    }
};

namespace qjs::polyfills
{
    class CaseInsensitiveEqual
    {
        class EqualsSink : public icu::ByteSink
        {
        public:
            explicit EqualsSink(std::string_view str)
                : str(str) {}

            void Append(const char* data, int32_t n) override
            {
                if (!equal)
                    return;

                auto size = static_cast<size_t>(n);
                if (size > str.size() - offset || memcmp(str.data() + offset, data, size) != 0)
                {
                    equal = false;
                    return;
                }

                offset += size;
            }

            bool IsEqual() const { return equal && offset == str.size(); }
        private:
            std::string_view str;
            size_t offset = 0;
            bool equal = true;
        };
    public:
        using is_transparent = void;

        bool operator()(std::string_view lhs, std::string_view rhs) const noexcept
        {
            EqualsSink sink(rhs);
            UErrorCode status = U_ZERO_ERROR;
            icu::CaseMap::utf8Fold(U_FOLD_CASE_DEFAULT, lhs, sink, nullptr, status);
            return U_SUCCESS(status) && sink.IsEqual();
        }
    };

    class CaseInsensitiveHash
    {
        // FNV-1a hash function
        class HashSink : public icu::ByteSink
        {
        public:
            void Append(const char* data, int32_t n) override
            {
                for (int32_t i = 0; i < n; ++i)
                {
                    hash ^= static_cast<unsigned char>(data[i]);
                    hash *= 1099511628211ULL;
                }
            }

            uint64_t GetHash() const { return hash; }
        private:
            uint64_t hash = 14695981039346656037ULL;
        };
    public:
        using is_transparent = void;

        size_t operator()(std::string_view str) const
        {
            HashSink sink;
            UErrorCode status = U_ZERO_ERROR;
            icu::CaseMap::utf8Fold(U_FOLD_CASE_DEFAULT, str, sink, nullptr, status);
            return static_cast<size_t>(sink.GetHash());
        }
    };

    constexpr std::array goodIncrementValues = {
        1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 2500, 5000
    };

    std::span<const icu::Locale> getAvailableLocales()
    {
        int32_t count;
        const icu::Locale* locales = icu::Locale::getAvailableLocales(count);
        return std::span(locales, count);
    }

    std::optional<int32_t> getDigitsValue(const value& options, const char* key)
    {
        if (auto val = options.lookup<value>(key); val && val->is_number())
        {
            double _val;
            JS_ToFloat64(val->ctx, &_val, val->v);
            if (std::isnan(_val) || std::isinf(_val))
                throw exception(val->ctx, JS_RANGE_ERROR, "invalid digits value: %f", _val);
            else
                return static_cast<int32_t>(_val);
        }
        else
        {
            return std::nullopt;
        }
    }

    const icu::Locale& localeBestFit(const std::vector<std::string>& requested)
    {
        static const icu::LocaleMatcher matcher = [] {
            std::span<const icu::Locale> locales = getAvailableLocales();
            UErrorCode status = U_ZERO_ERROR;
            icu::LocaleMatcher result = icu::LocaleMatcher::Builder()
                .setSupportedLocales(locales.begin(), locales.end())
                .setNoDefaultLocale()
                .build(status);

            if (U_FAILURE(status))
                throw std::runtime_error(u_errorName(status));

            return result;
        }();

        for (const std::string& req : requested)
        {
            UErrorCode status = U_ZERO_ERROR;
            icu::Locale locale = icu::Locale::forLanguageTag(req, status);
            if (U_SUCCESS(status))
                if (const icu::Locale* match = matcher.getBestMatch(locale, status))
                    return *match;
        }

        return icu::Locale::getDefault();
    }

    const icu::Locale& localeLookup(const std::vector<std::string>& requested)
    {
        using LocaleMap = std::unordered_map<
            std::string, const icu::Locale*, CaseInsensitiveHash, CaseInsensitiveEqual>;
        static const auto availableLocales = detail::make_from_range<LocaleMap>(
            getAvailableLocales() | std::views::transform([](const icu::Locale& loc) {
                UErrorCode status = U_ZERO_ERROR;
                return std::make_pair(loc.toLanguageTag<std::string>(status), &loc);
            })
        );

        for (std::string_view req : requested)
        {
            if (size_t pos = req.find("-u-"); pos != std::string_view::npos)
                req = req.substr(0, pos);

            while (!req.empty())
            {
                if (auto it = availableLocales.find(req); it != availableLocales.end())
                    return *it->second;

                size_t pos = req.rfind('-');
                if (pos == std::string_view::npos)
                    break;

                req = req.substr(0, pos);
            }
        }

        return icu::Locale::getDefault();
    }
    namespace Intl
    {
        const icu::Locale& IntlBase::resolveLocale(const std::optional<value>& locale)
        {
            std::vector<std::string> locales;
            if (locale.has_value())
            {
                if (locale->is_string())
                    locales.push_back(locale->as<std::string>());
                else if (locale->is_array())
                    locales = locale->as<std::vector<std::string>>();
            }

            if (!locales.empty())
            {
                try
                {
                    if (m_options.lookup<std::string_view>("localeMatcher") == "lookup")
                        return localeLookup(locales);
                    else
                        return localeBestFit(locales);
                }
                catch (const std::runtime_error& ex)
                {
                    THROW_INTERNAL_ERROR(ex.what());
                }
            }

            return icu::Locale::getDefault();
        }

        IntlBase::IntlBase(
            JSContext* ctx, const std::optional<value>& locales, const std::optional<value>& options)
            : m_ctx(ctx),
              m_options(options.value_or({})),
              m_locale(resolveLocale(locales)) {}

        DateTimeFormat::DateTimeFormat(
            JSContext* ctx, const std::optional<value>& locales, const std::optional<value>& options)
            : IntlBase(ctx, locales, options)
        {
            icu::DateFormat::EStyle dateStyle = parseFormatStyle("dateStyle");
            icu::DateFormat::EStyle timeStyle = parseFormatStyle("timeStyle");

            if (auto timeZoneIn = m_options.lookup<icu::UnicodeString>("timeZone"))
                m_timeZone.reset(icu::TimeZone::createTimeZone(*timeZoneIn));
            else
                m_timeZone.reset(icu::TimeZone::createDefault());

            if (dateStyle != icu::DateFormat::kNone || timeStyle != icu::DateFormat::kNone)
            {
                m_formatter.reset(icu::DateFormat::createDateTimeInstance(dateStyle, timeStyle, m_locale));
                m_formatter->setTimeZone(*m_timeZone);
            }
            else
            {
                m_formatter.reset(icu::DateFormat::createDateInstance(icu::DateFormat::kDefault, m_locale));
            }
        }

        icu::UnicodeString DateTimeFormat::format(double offset) const
        {
            UErrorCode status = U_ZERO_ERROR;
            icu::UnicodeString result;

            m_formatter->format(static_cast<UDate>(offset), result, nullptr, status);
            if (U_FAILURE(status))
                THROW_INTERNAL_ERROR(u_errorName(status));

            return result;
        }

        icu::DateFormat::EStyle DateTimeFormat::parseFormatStyle(const char* key) const
        {
            auto name = m_options.lookup<std::string_view>(key);
            if (!name)
                return icu::DateFormat::kNone;

            if (name == "full")
                return icu::DateFormat::kFull;
            if (name == "long")
                return icu::DateFormat::kLong;
            if (name == "medium")
                return icu::DateFormat::kMedium;
            if (name == "short")
                return icu::DateFormat::kShort;

            THROW_INVALID_VALUE("dateStyle", name->data());
        }

        value DateTimeFormat::resolvedOptions() const
        {
            UErrorCode status = U_ZERO_ERROR;
            icu::UnicodeString timeZoneId, timeZoneIanaId;

            m_timeZone->getID(timeZoneId);
            icu::TimeZone::getIanaID(timeZoneId, timeZoneIanaId, status);

            if (U_FAILURE(status))
            {
                std::string timeZoneIdUTF8;
                timeZoneId.toUTF8String(timeZoneIdUTF8);
                throw exception(
                    m_ctx, JS_RANGE_ERROR,
                    "invalid time zone: %s", timeZoneIdUTF8.c_str());
            }

            value result(m_ctx, JS_NewObject(m_ctx));
            result["locale"] = m_locale.toLanguageTag<std::string>(status);
            result["timeZone"] = timeZoneIanaId;

            if (auto dateStyleIn = m_options.lookup<value>("dateStyle"); dateStyleIn && dateStyleIn->is_string())
                result["dateStyle"] = dateStyleIn->as<std::string>();
            if (auto timeStyleIn = m_options.lookup<value>("timeStyle"); timeStyleIn && timeStyleIn->is_string())
                result["timeStyle"] = timeStyleIn->as<std::string>();

            return result;
        }

        NumberFormat::NumberFormat(
            JSContext* ctx, const std::optional<value>& locales, const std::optional<value>& options)
            : IntlBase(ctx, locales, options)
        {
            auto [styleIn, unit, unitSign, unitWidth, currencyDigits] = getStyleProperties();
            auto [notation, notationIn] = getNotation();

            int32_t minimumIntegerDigits = getDigitsValue(m_options, "minimumIntegerDigits").value_or(1);
            if (minimumIntegerDigits < 1 || minimumIntegerDigits > 21)
                THROW_INVALID_VALUE_FMT("minimumIntegerDigits", minimumIntegerDigits, "%d");

            UNumberFormatRoundingMode roundingMode = UNUM_ROUND_HALFUP;
            if (auto roundingModeIn = m_options.lookup<std::string_view>("roundingMode"))
            {
                if (roundingModeIn == "ceil")
                    roundingMode = UNUM_ROUND_CEILING;
                else if (roundingModeIn == "floor")
                    roundingMode = UNUM_ROUND_FLOOR;
                else if (roundingModeIn == "expand")
                    roundingMode = UNUM_ROUND_UP;
                else if (roundingModeIn == "trunc")
                    roundingMode = UNUM_ROUND_DOWN;
                else if (roundingModeIn == "halfCeil")
                    roundingMode = UNUM_ROUND_HALF_CEILING;
                else if (roundingModeIn == "halfFloor")
                    roundingMode = UNUM_ROUND_HALF_FLOOR;
                else if (roundingModeIn == "halfTrunc")
                    roundingMode = UNUM_ROUND_HALFDOWN;
                else if (roundingModeIn == "halfEven")
                    roundingMode = UNUM_ROUND_HALFEVEN;
                else if (roundingModeIn != "halfExpand")
                    THROW_INVALID_VALUE("roundingMode", roundingModeIn->data());
            }

            UNumberGroupingStrategy grouping = UNUM_GROUPING_AUTO;
            if (auto groupingIn = m_options.lookup<std::string_view>("grouping"))
            {
                if (groupingIn == "always" || groupingIn == "true")
                    grouping = UNUM_GROUPING_ON_ALIGNED;
                else if (groupingIn == "min2")
                    grouping = UNUM_GROUPING_MIN2;
                else if (groupingIn == "false")
                    grouping = UNUM_GROUPING_OFF;
                else if (groupingIn != "auto")
                    THROW_INVALID_VALUE("grouping", groupingIn->data());
            }

            if (auto signDisplayIn = m_options.lookup<std::string_view>("signDisplay"))
            {
                bool accounting = unitSign == UNUM_SIGN_ACCOUNTING;
                if (signDisplayIn == "always")
                    unitSign = accounting ? UNUM_SIGN_ACCOUNTING_ALWAYS : UNUM_SIGN_ALWAYS;
                else if (signDisplayIn == "exceptZero")
                    unitSign = accounting ? UNUM_SIGN_ACCOUNTING_EXCEPT_ZERO : UNUM_SIGN_EXCEPT_ZERO;
                else if (signDisplayIn == "negative")
                    unitSign = accounting ? UNUM_SIGN_ACCOUNTING_NEGATIVE : UNUM_SIGN_NEGATIVE;
                else if (signDisplayIn == "never")
                    unitSign = UNUM_SIGN_NEVER;
                else if (signDisplayIn != "auto")
                    THROW_INVALID_VALUE("signDisplay", signDisplayIn->data());
            }

            m_formatter = icu::number::NumberFormatter::withLocale(m_locale)
                .notation(notation)
                .unit(unit)
                .precision(getPrecision(styleIn, notationIn, currencyDigits))
                .roundingMode(roundingMode)
                .grouping(grouping)
                .integerWidth(icu::number::IntegerWidth::zeroFillTo(minimumIntegerDigits))
                .unitWidth(unitWidth)
                .sign(unitSign);
        }

        icu::UnicodeString NumberFormat::format(double number) const
        {
            UErrorCode status = U_ZERO_ERROR;
            icu::UnicodeString result = m_formatter->formatDouble(number, status).toString(status);
            if (U_FAILURE(status))
                THROW_INTERNAL_ERROR(u_errorName(status));

            return result;
        }

        std::pair<icu::number::Notation, std::string> NumberFormat::getNotation() const
        {
            auto notation = icu::number::Notation::simple();
            auto notationIn = m_options.lookup<std::string>("notation").value_or({});

            if (!notationIn.empty())
            {
                if (notationIn == "scientific")
                {
                    notation = icu::number::Notation::scientific();
                }
                else if (notationIn == "compact")
                {
                    if (auto displayIn = m_options.lookup<std::string_view>("compactDisplay"))
                    {
                        if (displayIn == "short")
                            notation = icu::number::Notation::compactShort();
                        else if (displayIn == "long")
                            notation = icu::number::Notation::compactLong();
                        else
                            THROW_INVALID_VALUE("compactDisplay", displayIn->data());
                    }
                    else
                    {
                        notation = icu::number::Notation::compactShort();
                    }
                }
                else if (notationIn != "standard")
                {
                    THROW_INVALID_VALUE("notation", notationIn.data());
                }
            }

            return std::make_pair(std::move(notation), std::string(notationIn));
        }

        icu::number::Precision NumberFormat::getPrecision(
            std::string_view styleIn, std::string_view notationIn, int32_t currencyDigits) const
        {
            std::optional<int32_t> minFdIn = getDigitsValue(m_options, "minimumFractionDigits");
            if (minFdIn.has_value() && (minFdIn < 0 || minFdIn > 100))
                THROW_INVALID_VALUE_FMT("minimumFractionDigits", minFdIn.value(), "%d");

            std::optional<int32_t> maxFdIn = getDigitsValue(m_options, "maximumFractionDigits");
            if (maxFdIn.has_value() && (maxFdIn < 0 || maxFdIn > 100))
                THROW_INVALID_VALUE_FMT("maximumFractionDigits", maxFdIn.value(), "%d");

            std::optional<int32_t> minSdIn = getDigitsValue(m_options, "minimumSignificantDigits");
            if (minSdIn.has_value() && (minSdIn < 1 || minSdIn > 21))
                THROW_INVALID_VALUE_FMT("minimumSignificantDigits", minSdIn.value(), "%d");

            std::optional<int32_t> maxSdIn = getDigitsValue(m_options, "maximumSignificantDigits");
            if (maxSdIn.has_value() && (maxSdIn < 1 || maxSdIn > 21))
                THROW_INVALID_VALUE_FMT("maximumSignificantDigits", maxSdIn.value(), "%d");

            int32_t roundingIncrement = getDigitsValue(m_options, "roundingIncrement").value_or(1);
            if (!std::ranges::binary_search(goodIncrementValues, roundingIncrement))
                THROW_INVALID_VALUE_FMT("roundingIncrement", roundingIncrement, "%d");

            auto roundingPriorityIn = m_options.lookup<std::string>("roundingPriority").value_or({});
            if (!roundingPriorityIn.empty() &&
                roundingPriorityIn != "auto" &&
                roundingPriorityIn != "morePrecision" &&
                roundingPriorityIn != "lessPrecision")
            {
                THROW_INVALID_VALUE("roundingPriority", roundingPriorityIn.data());
            }

            UNumberTrailingZeroDisplay tzd = UNUM_TRAILING_ZERO_AUTO;
            if (auto tzdIn = m_options.lookup<std::string_view>("trailingZeroDisplay"))
            {
                if (tzdIn == "stripIfInteger")
                    tzd = UNUM_TRAILING_ZERO_HIDE_IF_WHOLE;
                else if (tzdIn != "auto")
                    THROW_INVALID_VALUE("trailingZeroDisplay", tzdIn->data());
            }

            bool hasFd = minFdIn.has_value() || maxFdIn.has_value();
            bool hasSd = minSdIn.has_value() || maxSdIn.has_value();
            bool useCurrencyDigits = styleIn == "currency" && notationIn != "compact";

            int32_t minFd = useCurrencyDigits ? currencyDigits : 0;
            int32_t maxFd = useCurrencyDigits ? currencyDigits : (styleIn == "percent" ? 0 : 3);
            int32_t minSd = minSdIn.value_or(1);
            int32_t maxSd = maxSdIn.value_or(21);

            if (roundingIncrement != 1)
                maxFd = minFd;

            bool needSd = true, needFd = true;
            if (roundingPriorityIn == "auto")
            {
                needSd = hasSd;
                if (needSd || (!hasFd && notationIn == "compact"))
                    needFd = false;
            }

            if (needFd)
            {
                if (minFdIn.has_value() && maxFdIn.has_value())
                {
                    minFd = minFdIn.value();
                    maxFd = maxFdIn.value();
                }
                else if (minFdIn.has_value())
                {
                    minFd = minFdIn.value();
                    maxFd = std::max(maxFd, minFd);
                }
                else if (maxFdIn.has_value())
                {
                    maxFd = maxFdIn.value();
                    minFd = std::min(minFd, maxFd);
                }
            }
            // if we aren't using anything, establish some defaults
            else if (!needSd)
            {
                minFd = 0;
                maxFd = 0;
                minSd = 1;
                maxSd = 2;
                roundingPriorityIn = "morePrecision";
                needSd = true;
                needFd = true;
            }

            if (roundingIncrement != 1)
            {
                if (maxSdIn.has_value())
                    THROW_INCOMPATIBLE_OPTIONS("roundingIncrement", "maximumSignificantDigits");
                if (minSdIn.has_value())
                    THROW_INCOMPATIBLE_OPTIONS("roundingIncrement", "minimumSignificantDigits");
                if (roundingPriorityIn != "auto")
                    THROW_INCOMPATIBLE_OPTIONS("roundingIncrement", "roundingPriority");

                if (minFd != maxFd)
                {
                    throw exception(m_ctx, JS_RANGE_ERROR,
                        "fraction digits must be the same when roundingIncrement is used");
                }

                return icu::number::Precision::incrementExact(
                    static_cast<uint64_t>(roundingIncrement),
                    static_cast<int16_t>(-maxFd)
                ).withMinFraction(minFd).trailingZeroDisplay(tzd);
            }

            if (!needSd)
                return icu::number::Precision::minMaxFraction(minFd, maxFd).trailingZeroDisplay(tzd);
            if (!needFd)
                return icu::number::Precision::minMaxSignificantDigits(minSd, maxSd).trailingZeroDisplay(tzd);

            UNumberRoundingPriority roundingPriority = (roundingPriorityIn == "lessPrecision")
                ? UNUM_ROUNDING_PRIORITY_STRICT : UNUM_ROUNDING_PRIORITY_RELAXED;
            return icu::number::Precision::minMaxFraction(minFd, maxFd)
                .withSignificantDigits(minSd, maxSd, roundingPriority)
                .trailingZeroDisplay(tzd);
        }

        NumberFormat::StyleProperties NumberFormat::getStyleProperties() const
        {
            NumberFormat::StyleProperties props = {
                .styleIn = m_options.lookup<std::string>("style").value_or({})
            };
            if (!props.styleIn.empty())
            {
                if (props.styleIn == "currency")
                {
                    if (auto currencyIn = m_options.lookup<std::string_view>("currency"))
                    {
                        UErrorCode status = U_ZERO_ERROR;
                        icu::CurrencyUnit currencyUnit(currencyIn->data(), status);
                        if (U_FAILURE(status))
                            THROW_INVALID_VALUE("currency", currencyIn->data());

                        int32_t currencyDigits = ucurr_getDefaultFractionDigits(
                            currencyUnit.getISOCurrency(), &status);
                        props.currencyDigits = U_SUCCESS(status) ? currencyDigits : 2;
                        props.unit = std::move(currencyUnit);
                    }
                    else
                    {
                        THROW_UNDEFINED_STYLE("NumberFormat", "currency");
                    }

                    if (auto displayIn = m_options.lookup<std::string_view>("currencyDisplay"))
                    {
                        if (displayIn == "code")
                            props.unitWidth = UNUM_UNIT_WIDTH_ISO_CODE;
                        else if (displayIn == "narrowSymbol")
                            props.unitWidth = UNUM_UNIT_WIDTH_NARROW;
                        else if (displayIn == "name")
                            props.unitWidth = UNUM_UNIT_WIDTH_FULL_NAME;
                        else if (displayIn != "symbol")
                            THROW_INVALID_VALUE("currencyDisplay", displayIn->data());
                    }

                    if (auto signIn = m_options.lookup<std::string_view>("currencySign"))
                    {
                        if (signIn == "accounting")
                            props.unitSign = UNUM_SIGN_ACCOUNTING;
                        else if (signIn != "standard")
                            THROW_INVALID_VALUE("currencySign", signIn->data());
                    }
                }
                else if (props.styleIn == "percent")
                {
                    props.unit = icu::NoUnit::percent();
                }
                else if (props.styleIn == "unit")
                {
                    if (auto unitIn = m_options.lookup<std::string_view>("unit"))
                    {
                        UErrorCode status = U_ZERO_ERROR;
                        props.unit = icu::MeasureUnit::forIdentifier(unitIn->data(), status);
                        if (U_FAILURE(status))
                            THROW_INVALID_VALUE("unit", unitIn->data());
                    }
                    else
                    {
                        THROW_UNDEFINED_STYLE("NumberFormat", "unit");
                    }

                    if (auto displayIn = m_options.lookup<std::string_view>("unitDisplay"))
                    {
                        if (displayIn == "narrow")
                            props.unitWidth = UNUM_UNIT_WIDTH_NARROW;
                        else if (displayIn == "long")
                            props.unitWidth = UNUM_UNIT_WIDTH_FULL_NAME;
                        else if (displayIn != "short")
                            THROW_INVALID_VALUE("unitDisplay", displayIn->data());
                    }
                }
                else if (props.styleIn != "decimal")
                {
                    THROW_INVALID_VALUE("style", props.styleIn.data());
                }
            }

            return props;
        }

        icu::UnicodeString NumberFormat::toLocaleString(
            double number, JSContext* ctx,
            const std::optional<value>& locales, const std::optional<value>& options)
        {
            return NumberFormat(ctx, locales, options).format(number);
        }

        RelativeTimeFormat::RelativeTimeFormat(
            JSContext* ctx, const std::optional<value>& locales, const std::optional<value>& options)
            : IntlBase(ctx, locales, options)
        {
            UDateRelativeDateTimeFormatterStyle style = UDAT_STYLE_LONG;
            if (auto styleIn = m_options.lookup<std::string_view>("style"))
            {
                if (styleIn == "short")
                    style = UDAT_STYLE_SHORT;
                else if (styleIn == "narrow")
                    style = UDAT_STYLE_NARROW;
                else if (styleIn != "long")
                    THROW_INVALID_VALUE("style", styleIn->data());
            }

            if (auto numericIn = m_options.lookup<std::string_view>("numeric"))
            {
                if (numericIn == "auto")
                    m_alwaysNumeric = false;
                else if (numericIn != "always")
                    THROW_INVALID_VALUE("numeric", numericIn->data());
            }

            UErrorCode status = U_ZERO_ERROR;

            if (auto systemIn = m_options.lookup<std::string_view>("numberingSystem"))
            {
                m_locale.setKeywordValue("numbers", systemIn->data(), status);
                if (U_FAILURE(status))
                    THROW_INVALID_VALUE("numberingSystem", systemIn->data());
            }

            m_formatter.emplace(m_locale, nullptr, style, UDISPCTX_CAPITALIZATION_NONE, status);
            if (U_FAILURE(status))
                throw exception(ctx, JS_RANGE_ERROR, "invalid language tag: \"%s\"", m_locale.getName());
        }

        icu::UnicodeString RelativeTimeFormat::format(double offset, std::string_view unit) const
        {
            URelativeDateTimeUnit unitValue;
            if (unit == "year" || unit == "years")
                unitValue = UDAT_REL_UNIT_YEAR;
            else if (unit == "quarter" || unit == "quarters")
                unitValue = UDAT_REL_UNIT_QUARTER;
            else if (unit == "month" || unit == "months")
                unitValue = UDAT_REL_UNIT_MONTH;
            else if (unit == "week" || unit == "weeks")
                unitValue = UDAT_REL_UNIT_WEEK;
            else if (unit == "day" || unit == "days")
                unitValue = UDAT_REL_UNIT_DAY;
            else if (unit == "hour" || unit == "hours")
                unitValue = UDAT_REL_UNIT_HOUR;
            else if (unit == "minute" || unit == "minutes")
                unitValue = UDAT_REL_UNIT_MINUTE;
            else if (unit == "second" || unit == "seconds")
                unitValue = UDAT_REL_UNIT_SECOND;
            else
                THROW_INVALID_VALUE("unit", unit.data());

            UErrorCode status = U_ZERO_ERROR;
            icu::FormattedRelativeDateTime formatted = m_alwaysNumeric
                ? m_formatter->formatNumericToValue(offset, unitValue, status)
                : m_formatter->formatToValue(offset, unitValue, status);
            if (U_FAILURE(status))
                THROW_INTERNAL_ERROR(u_errorName(status));

            icu::UnicodeString result = formatted.toTempString(status);
            if (U_FAILURE(status))
                THROW_INTERNAL_ERROR(u_errorName(status));

            return result;
        }

        void install(context& ctx)
        {
            value intl = ctx.new_object();

            class_registrar<DateTimeFormat>(ctx, intl)
                .constructor<JSContext*, const std::optional<value>&, const std::optional<value>&>()
                .mark<&DateTimeFormat::m_options>()
                .member<&DateTimeFormat::format>()
                .member<&DateTimeFormat::resolvedOptions>();
            class_registrar<NumberFormat>(ctx, intl)
                .constructor<JSContext*, const std::optional<value>&, const std::optional<value>&>()
                .mark<&NumberFormat::m_options>()
                .member<&NumberFormat::format>();
            class_registrar<RelativeTimeFormat>(ctx, intl)
                .constructor<JSContext*, const std::optional<value>&, const std::optional<value>&>()
                .mark<&RelativeTimeFormat::m_options>()
                .member<&RelativeTimeFormat::format>();

            ctx.global()["Intl"] = std::move(intl);
            ctx.global()["Number"]["prototype"]["toLocaleString"] =
                make_fwrapper<true>(&NumberFormat::toLocaleString, "toLocaleString");
        }
    }
}