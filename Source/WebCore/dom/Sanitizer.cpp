// Copyright (C) 2026 Contributors to the WebKit project
// SPDX-License-Identifier: BSD-2-Clause

#include "config.h"
#include "Sanitizer.h"

#include "Attribute.h"
#include "ContentSecurityPolicy.h"
#include "CustomElementRegistry.h"
#include "DocumentFragment.h"
#include "DocumentSettingsValues.h"
#include "HTMLBodyElement.h"
#include "HTMLDocument.h"
#include "HTMLDocumentParser.h"
#include "HTMLEventHandlerAttributes.h"
#include "HTMLNames.h"
#include "HTMLTemplateElement.h"
#include "JSHTMLBodyElement.h"
#include "JSHTMLElement.h"
#include "LocalDOMWindow.h"
#include "MathMLNames.h"
#include "SVGNames.h"
#include "ScriptElement.h"
#include "SecurityOriginPolicy.h"
#include "ShadowRoot.h"
#include "TemplateContentDocumentFragment.h"
#include "TrustedHTML.h"
#include "TrustedHTMLParserOptions.h"
#include "TrustedType.h"
#include "TrustedTypePolicy.h"
#include "TrustedTypePolicyFactory.h"
#include "TypedElementDescendantIteratorInlines.h"
#include "WindowOrWorkerGlobalScopeTrustedTypes.h"
#include "XLinkNames.h"
#include "markup.h"
#include <JavaScriptCore/JSCJSValueInlines.h>
#include <JavaScriptCore/JSLock.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/TZoneMallocInlines.h>
#include <wtf/URL.h>

namespace WebCore {

WTF_MAKE_TZONE_ALLOCATED_IMPL(Sanitizer);

namespace {

// Keep only the dictionary alternative internally. The string alternative is
// shorthand accepted at the Web IDL boundary.
template<typename T> T& entry(Variant<String, T>& value)
{
    return std::get<T>(value);
}

template<typename T> const T& entry(const Variant<String, T>& value)
{
    return std::get<T>(value);
}

template<typename T> void canonicalizeName(Variant<String, T>& value)
{
    if (auto* string = std::get_if<String>(&value)) {
        T name;
        name.name = WTF::move(*string);
        if constexpr (!std::is_same_v<T, SanitizerAttributeNamespace>)
            name.namespaceURI = HTMLNames::xhtmlNamespaceURI.get().string();
        value = WTF::move(name);
    } else if (entry(value).namespaceURI.isEmpty())
        entry(value).namespaceURI = { };
}

void canonicalizeName(SanitizerPI& value)
{
    if (auto* string = std::get_if<String>(&value))
        value = SanitizerProcessingInstruction { WTF::move(*string) };
}

template<typename T> bool lessThan(const T& a, const T& b)
{
    if constexpr (std::is_same_v<T, SanitizerPI>)
        return codePointCompareLessThan(entry(a).target, entry(b).target);
    else {
        auto& first = entry(a);
        auto& second = entry(b);
        if (first.namespaceURI != second.namespaceURI)
            return first.namespaceURI.isNull() || (!second.namespaceURI.isNull() && codePointCompareLessThan(first.namespaceURI, second.namespaceURI));
        return codePointCompareLessThan(first.name, second.name);
    }
}

template<typename T> bool canonicalizeList(std::optional<Vector<T>>& list, bool deduplicate = false)
{
    if (!list)
        return true;
    for (auto& value : *list)
        canonicalizeName(value);
    std::ranges::sort(*list, lessThan<T>);
    auto duplicates = std::ranges::unique(*list, [](auto& a, auto& b) {
        return !lessThan(a, b) && !lessThan(b, a);
    });
    if (duplicates.empty())
        return true;
    if (!deduplicate)
        return false;
    list->shrink(duplicates.begin() - list->begin());
    return true;
}

template<typename T> bool containsName(const std::optional<Vector<T>>& list, const auto& name)
{
    return list && list->containsIf([&](auto& item) {
        return entry(item) == name;
    });
}

template<typename T> bool eraseName(std::optional<Vector<T>>& list, const auto& name)
{
    return list && list->removeFirstMatching([&](auto& item) {
        return entry(item) == name;
    });
}

bool nonReplaceable(const SanitizerElementNamespace& name)
{
    return (name.namespaceURI == HTMLNames::xhtmlNamespaceURI && name.name == "html"_s)
        || (name.namespaceURI == SVGNames::svgNamespaceURI && name.name == "svg"_s)
        || (name.namespaceURI == MathMLNames::mathmlNamespaceURI && name.name == "math"_s);
}

bool isDataAttribute(const SanitizerAttributeNamespace& attribute)
{
    return attribute.namespaceURI.isNull() && attribute.name.startsWith("data-"_s);
}

bool configure(SanitizerConfig& config, bool permissive)
{
    if (!config.elements && !config.removeElements)
        config.removeElements.emplace();
    if (!config.attributes && !config.removeAttributes)
        config.removeAttributes.emplace();
    if (!config.processingInstructions && !config.removeProcessingInstructions)
        (permissive ? config.removeProcessingInstructions : config.processingInstructions).emplace();
    if (!config.comments)
        config.comments = permissive;
    if (!config.javascriptURLs)
        config.javascriptURLs = permissive;
    if (config.attributes && !config.dataAttributes)
        config.dataAttributes = permissive;

    if ((config.elements && config.removeElements) || (config.attributes && config.removeAttributes)
        || (config.processingInstructions && config.removeProcessingInstructions) || (config.dataAttributes && !config.attributes))
        return false;
    if (!canonicalizeList(config.elements) || !canonicalizeList(config.removeElements) || !canonicalizeList(config.replaceWithChildrenElements)
        || !canonicalizeList(config.attributes) || !canonicalizeList(config.removeAttributes)
        || !canonicalizeList(config.processingInstructions) || !canonicalizeList(config.removeProcessingInstructions))
        return false;

    if (config.replaceWithChildrenElements) {
        for (auto& item : *config.replaceWithChildrenElements) {
            auto& name = entry(item);
            if (nonReplaceable(name) || containsName(config.elements, name) || containsName(config.removeElements, name))
                return false;
        }
    }
    if (config.dataAttributes.value_or(false) && config.attributes->containsIf([](auto& item) {
        return isDataAttribute(entry(item));
    }))
        return false;
    if (!config.elements)
        return true;
    for (auto& item : *config.elements) {
        auto& element = entry(item);
        if (!element.attributes && !element.removeAttributes)
            element.removeAttributes.emplace();
        if (!canonicalizeList(element.attributes) || !canonicalizeList(element.removeAttributes))
            return false;
        if (config.removeAttributes && element.attributes && element.removeAttributes)
            return false;
        if (element.attributes && element.attributes->containsIf([&](auto& attr) {
            return containsName(config.attributes, entry(attr)) || containsName(config.removeAttributes, entry(attr))
                || (config.dataAttributes.value_or(false) && isDataAttribute(entry(attr)));
        }))
            return false;
        if (element.removeAttributes && element.removeAttributes->containsIf([&](auto& attr) {
            return config.attributes ? !containsName(config.attributes, entry(attr)) : containsName(config.removeAttributes, entry(attr));
        }))
            return false;
    }
    return true;
}

// https://w3c.github.io/trusted-types/dist/spec/#get-trusted-type-compliant-parser-options-algorithm
static bool needsVetting(const SetHTMLUnsafeOptions& options)
{
    if (options.runScripts)
        return true;
    if (!options.sanitizer)
        return false;
    auto* config = std::get_if<SanitizerConfig>(&*options.sanitizer);
    if (!config)
        return true;
    return config->elements || config->removeElements || config->replaceWithChildrenElements
        || config->attributes || config->removeAttributes || config->comments || config->dataAttributes
        || config->processingInstructions || config->removeProcessingInstructions || config->javascriptURLs;
}

// A policy can authorize the parse itself even for a string input. Pass a
// copy so a report-only rejection can fall back to the original options.
ExceptionOr<RefPtr<TrustedHTMLParserOptions>> vettedOptions(Document& document, const SetHTMLUnsafeOptions& input, const String& sink, bool fromAuthor)
{
    if (!document.settingsValues().trustedTypesEnabled || !document.requiresTrustedTypes())
        return nullptr;

    RefPtr window = document.window();
    RefPtr policy = window ? WindowOrWorkerGlobalScopeTrustedTypes::trustedTypes(*window)->defaultPolicy() : nullptr;
    if (policy && policy->hasCreateParserOptions()) {
        auto& vm = document.vm();
        JSC::JSLockHolder locker(vm);
        FixedVector<JSC::Strong<JSC::Unknown>> arguments({ { vm, JSC::jsString(vm, String { "TrustedHTMLParserOptions"_s }) }, { vm, JSC::jsString(vm, sink) } });
        auto result = policy->getParserOptions(SetHTMLUnsafeOptions { input }, WTF::move(arguments));
        if (result.hasException() || result.returnValue())
            return result;
    } else if (!fromAuthor || !needsVetting(input))
        return nullptr;

    if (!protect(document.contentSecurityPolicy())->allowMissingTrustedTypesForSinkGroup("TrustedHTMLParserOptions"_s, sink, "script"_s, emptyString()))
        return Exception { ExceptionCode::TypeError, "This assignment requires TrustedHTMLParserOptions"_s };
    return nullptr;
}

// https://w3c.github.io/trusted-types/dist/spec/#get-trusted-type-compliant-input-algorithm
ExceptionOr<String> compliantHTML(Document& document, Variant<Ref<TrustedHTML>, String>&& html, HTMLInsertionOptions&& options, const String& sink, SetHTMLUnsafeOptions& output, bool fromAuthor = true)
{
    RefPtr<TrustedHTMLParserOptions> trusted;
    if (auto* vetted = std::get_if<Ref<TrustedHTMLParserOptions>>(&options))
        trusted = WTF::move(*vetted);
    else {
        output = std::get<SetHTMLUnsafeOptions>(WTF::move(options));
        auto result = vettedOptions(document, output, sink, fromAuthor);
        if (result.hasException())
            return result.releaseException();
        trusted = result.releaseReturnValue();
    }
    if (!trusted)
        return trustedTypeCompliantString(document, WTF::move(html), sink);
    output = trusted->options();
    if (auto* string = std::get_if<String>(&html))
        return WTF::move(*string);
    return std::get<Ref<TrustedHTML>>(html)->toString();
}

// https://html.spec.whatwg.org/multipage/dynamic-markup-insertion.html#built-in-safe-default-configuration
SanitizerConfig defaultConfiguration()
{
    SanitizerConfig config;
    config.comments = false;
    config.dataAttributes = false;
    config.javascriptURLs = false;
    config.processingInstructions.emplace();
    auto& attributes = config.attributes.emplace();
    for (auto name : {
        "alignment-baseline"_s, "baseline-shift"_s, "clip-path"_s, "clip-rule"_s, "color"_s,
        "color-interpolation"_s, "cursor"_s, "dir"_s, "direction"_s, "display"_s,
        "displaystyle"_s, "dominant-baseline"_s, "fill"_s, "fill-opacity"_s, "fill-rule"_s,
        "font-family"_s, "font-size"_s, "font-size-adjust"_s, "font-stretch"_s, "font-style"_s,
        "font-variant"_s, "font-weight"_s, "lang"_s, "letter-spacing"_s, "marker-end"_s,
        "marker-mid"_s, "marker-start"_s, "mathbackground"_s, "mathcolor"_s, "mathsize"_s,
        "opacity"_s, "paint-order"_s, "pointer-events"_s, "scriptlevel"_s, "shape-rendering"_s,
        "stop-color"_s, "stop-opacity"_s, "stroke"_s, "stroke-dasharray"_s, "stroke-dashoffset"_s,
        "stroke-linecap"_s, "stroke-linejoin"_s, "stroke-miterlimit"_s, "stroke-opacity"_s, "stroke-width"_s,
        "text-anchor"_s, "text-decoration"_s, "text-overflow"_s, "text-rendering"_s, "title"_s,
        "transform"_s, "transform-origin"_s, "unicode-bidi"_s, "vector-effect"_s, "visibility"_s,
        "white-space"_s, "word-spacing"_s, "writing-mode"_s,
    })
        attributes.append(String { name });

    auto& elements = config.elements.emplace();
    auto add = [&](const AtomString& namespaceURI, ASCIILiteral name, std::initializer_list<ASCIILiteral> allowedAttributes = { }) {
        SanitizerElementNamespaceWithAttributes element { { name, namespaceURI }, { }, { } };
        auto& attributes = element.attributes.emplace();
        for (auto attribute : allowedAttributes)
            attributes.append(String { attribute });
        elements.append(WTF::move(element));
    };
    add(MathMLNames::mathmlNamespaceURI, "a"_s, { "href"_s, "hreflang"_s, "type"_s });
    add(MathMLNames::mathmlNamespaceURI, "math"_s);
    add(MathMLNames::mathmlNamespaceURI, "merror"_s);
    add(MathMLNames::mathmlNamespaceURI, "mfrac"_s);
    add(MathMLNames::mathmlNamespaceURI, "mi"_s);
    add(MathMLNames::mathmlNamespaceURI, "mmultiscripts"_s);
    add(MathMLNames::mathmlNamespaceURI, "mn"_s);
    add(MathMLNames::mathmlNamespaceURI, "mo"_s, { "fence"_s, "form"_s, "largeop"_s, "lspace"_s, "maxsize"_s, "minsize"_s, "movablelimits"_s, "rspace"_s, "separator"_s, "stretchy"_s, "symmetric"_s });
    add(MathMLNames::mathmlNamespaceURI, "mover"_s, { "accent"_s });
    add(MathMLNames::mathmlNamespaceURI, "mpadded"_s, { "depth"_s, "height"_s, "lspace"_s, "voffset"_s, "width"_s });
    add(MathMLNames::mathmlNamespaceURI, "mphantom"_s);
    add(MathMLNames::mathmlNamespaceURI, "mprescripts"_s);
    add(MathMLNames::mathmlNamespaceURI, "mroot"_s);
    add(MathMLNames::mathmlNamespaceURI, "mrow"_s);
    add(MathMLNames::mathmlNamespaceURI, "ms"_s);
    add(MathMLNames::mathmlNamespaceURI, "mspace"_s, { "depth"_s, "height"_s, "width"_s });
    add(MathMLNames::mathmlNamespaceURI, "msqrt"_s);
    add(MathMLNames::mathmlNamespaceURI, "mstyle"_s);
    add(MathMLNames::mathmlNamespaceURI, "msub"_s);
    add(MathMLNames::mathmlNamespaceURI, "msubsup"_s);
    add(MathMLNames::mathmlNamespaceURI, "msup"_s);
    add(MathMLNames::mathmlNamespaceURI, "mtable"_s);
    add(MathMLNames::mathmlNamespaceURI, "mtd"_s, { "columnspan"_s, "rowspan"_s });
    add(MathMLNames::mathmlNamespaceURI, "mtext"_s);
    add(MathMLNames::mathmlNamespaceURI, "mtr"_s);
    add(MathMLNames::mathmlNamespaceURI, "munder"_s, { "accentunder"_s });
    add(MathMLNames::mathmlNamespaceURI, "munderover"_s, { "accent"_s, "accentunder"_s });
    add(MathMLNames::mathmlNamespaceURI, "semantics"_s);
    add(HTMLNames::xhtmlNamespaceURI, "a"_s, { "href"_s, "hreflang"_s, "type"_s });
    add(HTMLNames::xhtmlNamespaceURI, "abbr"_s);
    add(HTMLNames::xhtmlNamespaceURI, "address"_s);
    add(HTMLNames::xhtmlNamespaceURI, "article"_s);
    add(HTMLNames::xhtmlNamespaceURI, "aside"_s);
    add(HTMLNames::xhtmlNamespaceURI, "b"_s);
    add(HTMLNames::xhtmlNamespaceURI, "bdi"_s);
    add(HTMLNames::xhtmlNamespaceURI, "bdo"_s);
    add(HTMLNames::xhtmlNamespaceURI, "blockquote"_s, { "cite"_s });
    add(HTMLNames::xhtmlNamespaceURI, "body"_s);
    add(HTMLNames::xhtmlNamespaceURI, "br"_s);
    add(HTMLNames::xhtmlNamespaceURI, "caption"_s);
    add(HTMLNames::xhtmlNamespaceURI, "cite"_s);
    add(HTMLNames::xhtmlNamespaceURI, "code"_s);
    add(HTMLNames::xhtmlNamespaceURI, "col"_s, { "span"_s });
    add(HTMLNames::xhtmlNamespaceURI, "colgroup"_s, { "span"_s });
    add(HTMLNames::xhtmlNamespaceURI, "data"_s, { "value"_s });
    add(HTMLNames::xhtmlNamespaceURI, "dd"_s);
    add(HTMLNames::xhtmlNamespaceURI, "del"_s, { "cite"_s, "datetime"_s });
    add(HTMLNames::xhtmlNamespaceURI, "dfn"_s);
    add(HTMLNames::xhtmlNamespaceURI, "div"_s);
    add(HTMLNames::xhtmlNamespaceURI, "dl"_s);
    add(HTMLNames::xhtmlNamespaceURI, "dt"_s);
    add(HTMLNames::xhtmlNamespaceURI, "em"_s);
    add(HTMLNames::xhtmlNamespaceURI, "figcaption"_s);
    add(HTMLNames::xhtmlNamespaceURI, "figure"_s);
    add(HTMLNames::xhtmlNamespaceURI, "footer"_s);
    add(HTMLNames::xhtmlNamespaceURI, "h1"_s);
    add(HTMLNames::xhtmlNamespaceURI, "h2"_s);
    add(HTMLNames::xhtmlNamespaceURI, "h3"_s);
    add(HTMLNames::xhtmlNamespaceURI, "h4"_s);
    add(HTMLNames::xhtmlNamespaceURI, "h5"_s);
    add(HTMLNames::xhtmlNamespaceURI, "h6"_s);
    add(HTMLNames::xhtmlNamespaceURI, "head"_s);
    add(HTMLNames::xhtmlNamespaceURI, "header"_s);
    add(HTMLNames::xhtmlNamespaceURI, "hgroup"_s);
    add(HTMLNames::xhtmlNamespaceURI, "hr"_s);
    add(HTMLNames::xhtmlNamespaceURI, "html"_s);
    add(HTMLNames::xhtmlNamespaceURI, "i"_s);
    add(HTMLNames::xhtmlNamespaceURI, "ins"_s, { "cite"_s, "datetime"_s });
    add(HTMLNames::xhtmlNamespaceURI, "kbd"_s);
    add(HTMLNames::xhtmlNamespaceURI, "li"_s, { "value"_s });
    add(HTMLNames::xhtmlNamespaceURI, "main"_s);
    add(HTMLNames::xhtmlNamespaceURI, "mark"_s);
    add(HTMLNames::xhtmlNamespaceURI, "menu"_s);
    add(HTMLNames::xhtmlNamespaceURI, "nav"_s);
    add(HTMLNames::xhtmlNamespaceURI, "ol"_s, { "reversed"_s, "start"_s, "type"_s });
    add(HTMLNames::xhtmlNamespaceURI, "p"_s);
    add(HTMLNames::xhtmlNamespaceURI, "pre"_s);
    add(HTMLNames::xhtmlNamespaceURI, "q"_s);
    add(HTMLNames::xhtmlNamespaceURI, "rp"_s);
    add(HTMLNames::xhtmlNamespaceURI, "rt"_s);
    add(HTMLNames::xhtmlNamespaceURI, "ruby"_s);
    add(HTMLNames::xhtmlNamespaceURI, "s"_s);
    add(HTMLNames::xhtmlNamespaceURI, "samp"_s);
    add(HTMLNames::xhtmlNamespaceURI, "search"_s);
    add(HTMLNames::xhtmlNamespaceURI, "section"_s);
    add(HTMLNames::xhtmlNamespaceURI, "small"_s);
    add(HTMLNames::xhtmlNamespaceURI, "span"_s);
    add(HTMLNames::xhtmlNamespaceURI, "strong"_s);
    add(HTMLNames::xhtmlNamespaceURI, "sub"_s);
    add(HTMLNames::xhtmlNamespaceURI, "sup"_s);
    add(HTMLNames::xhtmlNamespaceURI, "table"_s);
    add(HTMLNames::xhtmlNamespaceURI, "tbody"_s);
    add(HTMLNames::xhtmlNamespaceURI, "td"_s, { "colspan"_s, "headers"_s, "rowspan"_s });
    add(HTMLNames::xhtmlNamespaceURI, "tfoot"_s);
    add(HTMLNames::xhtmlNamespaceURI, "th"_s, { "abbr"_s, "colspan"_s, "headers"_s, "rowspan"_s, "scope"_s });
    add(HTMLNames::xhtmlNamespaceURI, "thead"_s);
    add(HTMLNames::xhtmlNamespaceURI, "time"_s, { "datetime"_s });
    add(HTMLNames::xhtmlNamespaceURI, "title"_s);
    add(HTMLNames::xhtmlNamespaceURI, "tr"_s);
    add(HTMLNames::xhtmlNamespaceURI, "u"_s);
    add(HTMLNames::xhtmlNamespaceURI, "ul"_s);
    add(HTMLNames::xhtmlNamespaceURI, "var"_s);
    add(HTMLNames::xhtmlNamespaceURI, "wbr"_s);
    add(SVGNames::svgNamespaceURI, "a"_s, { "href"_s, "hreflang"_s, "type"_s });
    add(SVGNames::svgNamespaceURI, "circle"_s, { "cx"_s, "cy"_s, "pathLength"_s, "r"_s });
    add(SVGNames::svgNamespaceURI, "defs"_s);
    add(SVGNames::svgNamespaceURI, "desc"_s);
    add(SVGNames::svgNamespaceURI, "ellipse"_s, { "cx"_s, "cy"_s, "pathLength"_s, "rx"_s, "ry"_s });
    add(SVGNames::svgNamespaceURI, "foreignObject"_s, { "height"_s, "width"_s, "x"_s, "y"_s });
    add(SVGNames::svgNamespaceURI, "g"_s);
    add(SVGNames::svgNamespaceURI, "line"_s, { "pathLength"_s, "x1"_s, "x2"_s, "y1"_s, "y2"_s });
    add(SVGNames::svgNamespaceURI, "marker"_s, { "markerHeight"_s, "markerUnits"_s, "markerWidth"_s, "orient"_s, "preserveAspectRatio"_s, "refX"_s, "refY"_s, "viewBox"_s });
    add(SVGNames::svgNamespaceURI, "metadata"_s);
    add(SVGNames::svgNamespaceURI, "path"_s, { "d"_s, "pathLength"_s });
    add(SVGNames::svgNamespaceURI, "polygon"_s, { "pathLength"_s, "points"_s });
    add(SVGNames::svgNamespaceURI, "polyline"_s, { "pathLength"_s, "points"_s });
    add(SVGNames::svgNamespaceURI, "rect"_s, { "height"_s, "pathLength"_s, "rx"_s, "ry"_s, "width"_s, "x"_s, "y"_s });
    add(SVGNames::svgNamespaceURI, "svg"_s, { "height"_s, "preserveAspectRatio"_s, "viewBox"_s, "width"_s, "x"_s, "y"_s });
    add(SVGNames::svgNamespaceURI, "text"_s, { "dx"_s, "dy"_s, "lengthAdjust"_s, "rotate"_s, "textLength"_s, "x"_s, "y"_s });
    add(SVGNames::svgNamespaceURI, "textPath"_s, { "lengthAdjust"_s, "method"_s, "path"_s, "side"_s, "spacing"_s, "startOffset"_s, "textLength"_s });
    add(SVGNames::svgNamespaceURI, "title"_s);
    add(SVGNames::svgNamespaceURI, "tspan"_s, { "dx"_s, "dy"_s, "lengthAdjust"_s, "rotate"_s, "textLength"_s, "x"_s, "y"_s });
    return config;
}

} // anonymous namespace

Sanitizer::Sanitizer(SanitizerConfig&& config)
    : m_config(WTF::move(config))
{
}

ExceptionOr<Ref<Sanitizer>> Sanitizer::create(Variant<SanitizerConfig, SanitizerPresets>&& input)
{
    auto config = std::holds_alternative<SanitizerPresets>(input) ? defaultConfiguration() : std::get<SanitizerConfig>(WTF::move(input));
    if (!configure(config, true))
        return Exception { ExceptionCode::TypeError, "Invalid sanitizer configuration"_s };
    return adoptRef(*new Sanitizer(WTF::move(config)));
}

ExceptionOr<Ref<Sanitizer>> Sanitizer::fromOptions(SetHTMLOptions&& options, Mode mode)
{
    if (!options.sanitizer || std::holds_alternative<SanitizerPresets>(*options.sanitizer)) {
        // The built-in preset is already safe and never exposed to script.
        static MainThreadNeverDestroyed<Ref<Sanitizer>> preset([] {
            auto config = defaultConfiguration();
            RELEASE_ASSERT(configure(config, false));
            return adoptRef(*new Sanitizer(WTF::move(config)));
        }());
        return preset.get().copyRef();
    }

    // Never modify a caller's sanitizer. The snapshot is also stable across reentrancy.
    auto config = std::holds_alternative<Ref<Sanitizer>>(*options.sanitizer)
        ? std::get<Ref<Sanitizer>>(*options.sanitizer)->m_config
        : std::get<SanitizerConfig>(WTF::move(*options.sanitizer));
    if (!configure(config, mode != Mode::Safe))
        return Exception { ExceptionCode::TypeError, "Invalid sanitizer configuration"_s };
    Ref sanitizer = adoptRef(*new Sanitizer(WTF::move(config)));
    if (mode == Mode::Safe)
        sanitizer->removeUnsafe();
    return sanitizer;
}

SanitizerConfig Sanitizer::get() const
{
    auto result = m_config;
    auto sort = [](auto& list) {
        if (list) {
            std::ranges::sort(*list, [](auto& first, auto& second) {
                return lessThan(first, second);
            });
        }
    };
    sort(result.elements);
    sort(result.removeElements);
    sort(result.replaceWithChildrenElements);
    sort(result.attributes);
    sort(result.removeAttributes);
    sort(result.processingInstructions);
    sort(result.removeProcessingInstructions);
    return result;
}

bool Sanitizer::allowElement(SanitizerElementWithAttributes&& item)
{
    canonicalizeName(item);
    auto& element = entry(item);
    auto& name = static_cast<SanitizerElementNamespace&>(element);
    if (!m_config.elements) {
        if (element.attributes || (element.removeAttributes && !element.removeAttributes->isEmpty()))
            return false;
        bool changed = eraseName(m_config.replaceWithChildrenElements, name);
        return eraseName(m_config.removeElements, name) || changed;
    }

    bool changed = eraseName(m_config.replaceWithChildrenElements, name);
    if (!element.attributes && !element.removeAttributes)
        element.removeAttributes.emplace();
    canonicalizeList(element.attributes, true);
    canonicalizeList(element.removeAttributes, true);
    if (m_config.attributes) {
        if (element.attributes) {
            element.attributes->removeAllMatching([&](auto& attr) {
                return containsName(m_config.attributes, entry(attr)) || (*m_config.dataAttributes && isDataAttribute(entry(attr)));
            });
        }
        if (element.removeAttributes) {
            element.removeAttributes->removeAllMatching([&](auto& attr) {
                return !containsName(m_config.attributes, entry(attr));
            });
        }
    } else if (element.attributes) {
        element.attributes->removeAllMatching([&](auto& attr) {
            return containsName(element.removeAttributes, entry(attr)) || containsName(m_config.removeAttributes, entry(attr));
        });
        element.removeAttributes.reset();
    } else {
        element.removeAttributes->removeAllMatching([&](auto& attr) {
            return containsName(m_config.removeAttributes, entry(attr));
        });
    }

    if (m_config.elements->contains(item))
        return changed;
    eraseName(m_config.elements, name);
    m_config.elements->append(WTF::move(item));
    return true;
}

bool Sanitizer::removeElement(SanitizerElement&& item)
{
    canonicalizeName(item);
    bool changed = eraseName(m_config.replaceWithChildrenElements, entry(item));
    if (m_config.elements)
        return eraseName(m_config.elements, entry(item)) || changed;
    if (m_config.removeElements->contains(item))
        return changed;
    m_config.removeElements->append(WTF::move(item));
    return true;
}

bool Sanitizer::replaceElementWithChildren(SanitizerElement&& item)
{
    canonicalizeName(item);
    auto& name = entry(item);
    if (nonReplaceable(name) || containsName(m_config.replaceWithChildrenElements, name))
        return false;
    eraseName(m_config.elements, name);
    eraseName(m_config.removeElements, name);
    if (!m_config.replaceWithChildrenElements)
        m_config.replaceWithChildrenElements.emplace();
    m_config.replaceWithChildrenElements->append(WTF::move(item));
    return true;
}

bool Sanitizer::allowAttribute(SanitizerAttribute&& item)
{
    canonicalizeName(item);
    if (!m_config.attributes)
        return eraseName(m_config.removeAttributes, entry(item));
    if ((*m_config.dataAttributes && isDataAttribute(entry(item))) || m_config.attributes->contains(item))
        return false;
    if (m_config.elements) {
        for (auto& element : *m_config.elements)
            eraseName(entry(element).attributes, entry(item));
    }
    m_config.attributes->append(WTF::move(item));
    return true;
}

bool Sanitizer::removeAttribute(SanitizerAttribute&& item)
{
    canonicalizeName(item);
    bool changed = eraseName(m_config.attributes, entry(item));
    if (m_config.elements) {
        for (auto& element : *m_config.elements) {
            changed |= eraseName(entry(element).attributes, entry(item));
            changed |= eraseName(entry(element).removeAttributes, entry(item));
        }
    }
    if (m_config.attributes || m_config.removeAttributes->contains(item))
        return changed;
    m_config.removeAttributes->append(WTF::move(item));
    return true;
}

bool Sanitizer::allowProcessingInstruction(SanitizerPI&& item)
{
    canonicalizeName(item);
    if (!m_config.processingInstructions)
        return eraseName(m_config.removeProcessingInstructions, entry(item));
    if (m_config.processingInstructions->contains(item))
        return false;
    m_config.processingInstructions->append(WTF::move(item));
    return true;
}

bool Sanitizer::removeProcessingInstruction(SanitizerPI&& item)
{
    canonicalizeName(item);
    if (m_config.processingInstructions)
        return eraseName(m_config.processingInstructions, entry(item));
    if (m_config.removeProcessingInstructions->contains(item))
        return false;
    m_config.removeProcessingInstructions->append(WTF::move(item));
    return true;
}

bool Sanitizer::setComments(bool allow)
{
    return std::exchange(*m_config.comments, allow) != allow;
}

bool Sanitizer::setJavascriptURLs(bool allow)
{
    return std::exchange(*m_config.javascriptURLs, allow) != allow;
}

bool Sanitizer::setDataAttributes(bool allow)
{
    if (!m_config.attributes || std::exchange(*m_config.dataAttributes, allow) == allow)
        return false;
    if (allow) {
        auto isData = [](auto& item) {
            return isDataAttribute(entry(item));
        };
        m_config.attributes->removeAllMatching(isData);
        if (m_config.elements) {
            for (auto& item : *m_config.elements) {
                if (auto& attributes = entry(item).attributes)
                    attributes->removeAllMatching(isData);
            }
        }
    }
    return true;
}

bool Sanitizer::removeUnsafe()
{
    bool changed = setJavascriptURLs(false);
    for (auto name : { "base"_s, "embed"_s, "frame"_s, "iframe"_s, "object"_s, "script"_s })
        changed |= removeElement(String { name });
    for (auto name : { "script"_s, "use"_s })
        changed |= removeElement(SanitizerElementNamespace { name, SVGNames::svgNamespaceURI.get().string() });

    Function<void(const AtomString&, const AtomString&)> removeHandler = [&](const AtomString& attribute, const AtomString&) {
        changed |= removeAttribute(attribute.string());
    };
    JSHTMLElement::forEachEventHandlerContentAttribute(removeHandler);
    JSHTMLBodyElement::forEachWindowEventHandlerContentAttribute(removeHandler);
    for (auto* attribute : legacyEventHandlerAttributes())
        changed |= removeAttribute(attribute->get().localName().string());
    for (auto name : { "onbegin"_s, "onend"_s, "onrepeat"_s })
        changed |= removeAttribute(String { name });
    return changed;
}

Sanitizer::Action Sanitizer::action(const QualifiedName& tag) const
{
    SanitizerElementNamespace name { tag.localName(), tag.namespaceURI() };
    if (containsName(m_config.replaceWithChildrenElements, name))
        return Action::ReplaceWithChildren;
    if (m_config.elements ? !containsName(m_config.elements, name) : containsName(m_config.removeElements, name))
        return Action::Remove;
    return Action::Keep;
}

bool Sanitizer::allowsProcessingInstruction(const String& target) const
{
    SanitizerProcessingInstruction pi { target };
    return m_config.processingInstructions ? containsName(m_config.processingInstructions, pi) : !containsName(m_config.removeProcessingInstructions, pi);
}

bool Sanitizer::allowsAttribute(const QualifiedName& tag, const Attribute& attribute) const
{
    auto& attr = attribute.name();
    SanitizerAttributeNamespace name { attr.localName(), attr.namespaceURI() };
    const SanitizerElementNamespaceWithAttributes* local = nullptr;
    if (m_config.elements) {
        for (auto& item : *m_config.elements) {
            auto& element = entry(item);
            if (element.name == tag.localName() && element.namespaceURI == tag.namespaceURI()) {
                local = &element;
                break;
            }
        }
    }
    if (local && containsName(local->removeAttributes, name))
        return false;
    if (m_config.attributes) {
        if (!containsName(m_config.attributes, name) && !(local && containsName(local->attributes, name))
            && !(*m_config.dataAttributes && isDataAttribute(name)))
            return false;
    } else if ((local && local->attributes && !containsName(local->attributes, name)) || containsName(m_config.removeAttributes, name))
        return false;

    if (*m_config.javascriptURLs)
        return true;

    bool navigating = false;
    if (tag.namespaceURI() == HTMLNames::xhtmlNamespaceURI && attr.namespaceURI().isNull()) {
        navigating = ((tag.matches(HTMLNames::aTag) || tag.matches(HTMLNames::areaTag)) && attr.matches(HTMLNames::hrefAttr))
            || (tag.matches(HTMLNames::formTag) && attr.matches(HTMLNames::actionAttr))
            || ((tag.matches(HTMLNames::buttonTag) || tag.matches(HTMLNames::inputTag)) && attr.matches(HTMLNames::formactionAttr));
    } else if (tag.namespaceURI() == MathMLNames::mathmlNamespaceURI || tag.matches(SVGNames::aTag))
        navigating = attr.matches(HTMLNames::hrefAttr) || attr.matches(XLinkNames::hrefAttr);
    else if (attr.matches(SVGNames::attributeNameAttr) && (tag.matches(SVGNames::animateTag) || tag.matches(SVGNames::animateTransformTag) || tag.matches(SVGNames::setTag)))
        return attribute.value() != "href"_s && attribute.value() != "xlink:href"_s;
    return !navigating || !isValidJavaScriptURL(attribute.value());
}

ExceptionOr<String> Sanitizer::compliantLegacyHTML(Document& document, Variant<Ref<TrustedHTML>, String>&& html, const String& sink, SetHTMLUnsafeOptions& output)
{
    Ref context = document.contextDocument();
    if (!document.isHTMLDocument() || !context->settingsValues().sanitizerAPIEnabled || !context->requiresTrustedTypes())
        return trustedTypeCompliantString(context, WTF::move(html), sink);

    // Legacy setters have no caller-supplied parser options. In particular,
    // Range's default runScripts value does not itself require vetting.
    return compliantHTML(context, WTF::move(html), SetHTMLUnsafeOptions { output }, sink, output, false);
}

ExceptionOr<Ref<DocumentFragment>> Sanitizer::parseLegacyFragment(ContainerNode& target, Element& context, const String& markup, SetHTMLUnsafeOptions&& options)
{
    if (auto* templateElement = dynamicDowncast<HTMLTemplateElement>(target))
        return parseFragment(protect(templateElement->content()), context, markup, { WTF::move(options.sanitizer) }, Mode::Legacy, options.runScripts);
    return parseFragment(target, context, markup, { WTF::move(options.sanitizer) }, Mode::Legacy, options.runScripts);
}

ExceptionOr<Ref<DocumentFragment>> Sanitizer::parseFragment(ContainerNode& target, Element& context, const String& markup, SetHTMLOptions&& options, Mode mode, bool runScripts)
{
    RefPtr<Sanitizer> sanitizer;
    Ref document = target.document();
    RefPtr registry = CustomElementRegistry::registryForNodeOrTreeScope(target, target.treeScope());
    if (mode == Mode::Safe || options.sanitizer) {
        auto result = fromOptions(WTF::move(options), mode);
        if (result.hasException())
            return result.releaseException();
        sanitizer = result.releaseReturnValue();

        // Discarded subtrees cannot initiate loads or custom element upgrades.
        // Keep the real context for tokenization and quirks mode.
        Ref inert = HTMLDocument::create(nullptr, document->settings(), aboutBlankURL());
        inert->setContextDocument(protect(document->contextDocument()));
        inert->setCompatibilityMode(document->compatibilityMode());
        document = WTF::move(inert);
    }

    Ref fragment = document->createDocumentFragment();
    if (target.usesNullCustomElementRegistry())
        fragment->setUsesNullCustomElementRegistry();
    auto policy = DefaultParserContentPolicy;
    if (mode == Mode::Legacy)
        policy.remove(ParserContentPolicy::AllowDeclarativeShadowRoots);
    if (runScripts)
        policy.add(ParserContentPolicy::DoNotMarkAlreadyStarted);
    HTMLDocumentParser::parseDocumentFragment(markup, fragment, context, policy, sanitizer ? nullptr : registry.get(), sanitizer.get());

    if (sanitizer) {
        // Queue upgrades only for survivors, before disconnecting old children.
        protect(target.document())->adoptNode(fragment);
        if (registry && !is<TemplateContentDocumentFragment>(target)) {
            if (registry->isScoped()) {
                for (Ref element : descendantsOfType<Element>(fragment.get()))
                    CustomElementRegistry::addToScopedCustomElementRegistryMap(element, *registry);
            }
            registry->upgrade(fragment);
        }
    }

    return fragment;
}

// https://html.spec.whatwg.org/multipage/dynamic-markup-insertion.html#html-insertion-methods
ExceptionOr<void> Sanitizer::insertHTML(Node& node, Position position, const String& markup, SetHTMLOptions&& options, Mode mode, bool runScripts)
{
    ASSERT(!runScripts || mode == Mode::Unsafe);
    bool adjacent = position == Position::Before || position == Position::After || position == Position::Replace;
    RefPtr<ContainerNode> target = adjacent ? node.parentNode() : &downcast<ContainerNode>(node);
    if (!target)
        return { };

    RefPtr context = dynamicDowncast<Element>(*target);
    if (RefPtr root = dynamicDowncast<ShadowRoot>(*target))
        context = root->host();
    else if (RefPtr contents = dynamicDowncast<TemplateContentDocumentFragment>(*target))
        context = const_cast<HTMLTemplateElement*>(contents->host());
    else if (RefPtr templateElement = dynamicDowncast<HTMLTemplateElement>(*target)) {
        if (adjacent)
            return Exception { ExceptionCode::HierarchyRequestError };
        target = &templateElement->content();
    }
    if (!context || (position != Position::ReplaceAll && target->hasTagName(HTMLNames::htmlTag)))
        return Exception { ExceptionCode::HierarchyRequestError };
    if (mode == Mode::Safe && isScriptElement(*context))
        return { };

    auto result = parseFragment(*target, *context, markup, WTF::move(options), mode, runScripts);
    if (result.hasException())
        return result.releaseException();
    Ref fragment = result.releaseReturnValue();
    switch (position) {
    case Position::ReplaceAll:
        return replaceChildrenWithFragment(*target, WTF::move(fragment));
    case Position::Append:
        return target->appendChild(fragment);
    case Position::Prepend:
        return target->insertBefore(fragment, target->firstChild());
    case Position::Before:
        return target->insertBefore(fragment, &node);
    case Position::After:
        return target->insertBefore(fragment, node.nextSibling());
    case Position::Replace:
        return target->replaceChild(fragment, node);
    }
    RELEASE_ASSERT_NOT_REACHED();
}

ExceptionOr<void> Sanitizer::insertHTMLUnsafe(Node& node, Position position, Variant<Ref<TrustedHTML>, String>&& html, HTMLInsertionOptions&& options, const String& sink)
{
    Ref document = node.document().contextDocument();
    if (auto* raw = std::get_if<SetHTMLUnsafeOptions>(&options); raw && !raw->sanitizer && !raw->runScripts
        && position == Position::ReplaceAll && (!document->settingsValues().sanitizerAPIEnabled || !document->requiresTrustedTypes())) {
        if (RefPtr element = dynamicDowncast<Element>(node))
            return element->setHTMLUnsafe(WTF::move(html));
        return downcast<ShadowRoot>(node).setHTMLUnsafe(WTF::move(html));
    }

    SetHTMLUnsafeOptions output;
    auto string = compliantHTML(document, WTF::move(html), WTF::move(options), sink, output);
    if (string.hasException())
        return string.releaseException();
    return insertHTML(node, position, string.returnValue(), { WTF::move(output.sanitizer) }, Mode::Unsafe, output.runScripts);
}

ExceptionOr<void> Sanitizer::setHTML(Node& node, const String& html, SetHTMLOptions&& options)
{
    return insertHTML(node, Position::ReplaceAll, html, WTF::move(options), Mode::Safe);
}

ExceptionOr<void> Sanitizer::setHTMLUnsafe(Node& node, Variant<Ref<TrustedHTML>, String>&& html, HTMLInsertionOptions&& options)
{
    return insertHTMLUnsafe(node, Position::ReplaceAll, WTF::move(html), WTF::move(options), is<ShadowRoot>(node) ? "ShadowRoot setHTMLUnsafe"_s : "Element setHTMLUnsafe"_s);
}

ExceptionOr<void> Sanitizer::appendHTML(Node& node, const String& html, SetHTMLOptions&& options)
{
    return insertHTML(node, Position::Append, html, WTF::move(options), Mode::Safe);
}

ExceptionOr<void> Sanitizer::appendHTMLUnsafe(Node& node, Variant<Ref<TrustedHTML>, String>&& html, HTMLInsertionOptions&& options)
{
    return insertHTMLUnsafe(node, Position::Append, WTF::move(html), WTF::move(options), is<ShadowRoot>(node) ? "ShadowRoot appendHTMLUnsafe"_s : "Element appendHTMLUnsafe"_s);
}

ExceptionOr<void> Sanitizer::prependHTML(Node& node, const String& html, SetHTMLOptions&& options)
{
    return insertHTML(node, Position::Prepend, html, WTF::move(options), Mode::Safe);
}

ExceptionOr<void> Sanitizer::prependHTMLUnsafe(Node& node, Variant<Ref<TrustedHTML>, String>&& html, HTMLInsertionOptions&& options)
{
    return insertHTMLUnsafe(node, Position::Prepend, WTF::move(html), WTF::move(options), is<ShadowRoot>(node) ? "ShadowRoot prependHTMLUnsafe"_s : "Element prependHTMLUnsafe"_s);
}

ExceptionOr<void> Sanitizer::beforeHTML(Node& node, const String& html, SetHTMLOptions&& options)
{
    return insertHTML(node, Position::Before, html, WTF::move(options), Mode::Safe);
}

ExceptionOr<void> Sanitizer::beforeHTMLUnsafe(Node& node, Variant<Ref<TrustedHTML>, String>&& html, HTMLInsertionOptions&& options)
{
    return insertHTMLUnsafe(node, Position::Before, WTF::move(html), WTF::move(options), "Node beforeHTMLUnsafe"_s);
}

ExceptionOr<void> Sanitizer::afterHTML(Node& node, const String& html, SetHTMLOptions&& options)
{
    return insertHTML(node, Position::After, html, WTF::move(options), Mode::Safe);
}

ExceptionOr<void> Sanitizer::afterHTMLUnsafe(Node& node, Variant<Ref<TrustedHTML>, String>&& html, HTMLInsertionOptions&& options)
{
    return insertHTMLUnsafe(node, Position::After, WTF::move(html), WTF::move(options), "Node afterHTMLUnsafe"_s);
}

ExceptionOr<void> Sanitizer::replaceWithHTML(Node& node, const String& html, SetHTMLOptions&& options)
{
    return insertHTML(node, Position::Replace, html, WTF::move(options), Mode::Safe);
}

ExceptionOr<void> Sanitizer::replaceWithHTMLUnsafe(Node& node, Variant<Ref<TrustedHTML>, String>&& html, HTMLInsertionOptions&& options)
{
    return insertHTMLUnsafe(node, Position::Replace, WTF::move(html), WTF::move(options), "Node replaceWithHTMLUnsafe"_s);
}

ExceptionOr<Ref<Document>> Sanitizer::parseHTMLInternal(Document& context, const String& html, SetHTMLOptions&& options, Mode mode)
{
    auto sanitizer = fromOptions(WTF::move(options), mode);
    if (sanitizer.hasException())
        return sanitizer.releaseException();
    Ref document = HTMLDocument::create(nullptr, context.settings(), URL { });
    document->setContextDocument(protect(context.contextDocument()));
    document->setSecurityOriginPolicy(context.securityOriginPolicy());
    document->setParserContentPolicy({ ParserContentPolicy::AllowScriptingContent, ParserContentPolicy::AllowDeclarativeShadowRoots });
    document->open();
    Ref parser = *document->parser();
    parser->asHTMLDocumentParser()->setSanitizer(sanitizer.returnValue());
    parser->appendSynchronously(html.impl());
    document->close();
    return Ref<Document> { WTF::move(document) };
}

ExceptionOr<Ref<Document>> Sanitizer::parseHTML(Document& context, const String& html, SetHTMLOptions&& options)
{
    return parseHTMLInternal(context, html, WTF::move(options), Mode::Safe);
}

ExceptionOr<Ref<Document>> Sanitizer::parseHTMLUnsafe(Document& context, Variant<Ref<TrustedHTML>, String>&& html, HTMLDocumentOptions&& options)
{
    Ref document = context.contextDocument();
    HTMLInsertionOptions input;
    if (auto* raw = std::get_if<SetHTMLOptions>(&options)) {
        if (!raw->sanitizer && (!document->settingsValues().sanitizerAPIEnabled || !document->requiresTrustedTypes()))
            return Document::parseHTMLUnsafe(context, WTF::move(html));
        input = SetHTMLUnsafeOptions { false, WTF::move(raw->sanitizer) };
    } else
        input = std::get<Ref<TrustedHTMLParserOptions>>(WTF::move(options));

    SetHTMLUnsafeOptions output;
    auto string = compliantHTML(document, WTF::move(html), WTF::move(input), "Document parseHTMLUnsafe"_s, output);
    if (string.hasException())
        return string.releaseException();
    if (!output.sanitizer)
        return Document::parseHTMLUnsafe(context, TrustedHTML::create(string.returnValue()));
    return parseHTMLInternal(context, string.returnValue(), { WTF::move(output.sanitizer) }, Mode::Unsafe);
}

} // namespace WebCore
