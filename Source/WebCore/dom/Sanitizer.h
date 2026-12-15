// Copyright (C) 2026 Contributors to the WebKit project
// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include "ExceptionOr.h"
#include "SetHTMLOptions.h"
#include "SetHTMLUnsafeOptions.h"
#include <wtf/RefCounted.h>

namespace WebCore {

class Attribute;
class ContainerNode;
class Document;
class DocumentFragment;
class Element;
class Node;
class QualifiedName;
class TrustedHTML;
class TrustedHTMLParserOptions;

using HTMLInsertionOptions = Variant<SetHTMLUnsafeOptions, Ref<TrustedHTMLParserOptions>>;
using HTMLDocumentOptions = Variant<SetHTMLOptions, Ref<TrustedHTMLParserOptions>>;

class Sanitizer final : public RefCounted<Sanitizer> {
    WTF_MAKE_TZONE_ALLOCATED(Sanitizer);
public:
    static ExceptionOr<Ref<Sanitizer>> create(Variant<SanitizerConfig, SanitizerPresets>&&);
    SanitizerConfig get() const;
    bool allowElement(SanitizerElementWithAttributes&&);
    bool removeElement(SanitizerElement&&);
    bool replaceElementWithChildren(SanitizerElement&&);
    bool allowAttribute(SanitizerAttribute&&);
    bool removeAttribute(SanitizerAttribute&&);
    bool allowProcessingInstruction(SanitizerPI&&);
    bool removeProcessingInstruction(SanitizerPI&&);
    bool setComments(bool);
    bool setDataAttributes(bool);
    bool setJavascriptURLs(bool);
    bool removeUnsafe();

    static ExceptionOr<void> setHTML(Node&, const String&, SetHTMLOptions&&);
    static ExceptionOr<void> setHTMLUnsafe(Node&, Variant<Ref<TrustedHTML>, String>&&, HTMLInsertionOptions&&);
    static ExceptionOr<void> appendHTML(Node&, const String&, SetHTMLOptions&&);
    static ExceptionOr<void> appendHTMLUnsafe(Node&, Variant<Ref<TrustedHTML>, String>&&, HTMLInsertionOptions&&);
    static ExceptionOr<void> prependHTML(Node&, const String&, SetHTMLOptions&&);
    static ExceptionOr<void> prependHTMLUnsafe(Node&, Variant<Ref<TrustedHTML>, String>&&, HTMLInsertionOptions&&);
    static ExceptionOr<void> beforeHTML(Node&, const String&, SetHTMLOptions&&);
    static ExceptionOr<void> beforeHTMLUnsafe(Node&, Variant<Ref<TrustedHTML>, String>&&, HTMLInsertionOptions&&);
    static ExceptionOr<void> afterHTML(Node&, const String&, SetHTMLOptions&&);
    static ExceptionOr<void> afterHTMLUnsafe(Node&, Variant<Ref<TrustedHTML>, String>&&, HTMLInsertionOptions&&);
    static ExceptionOr<void> replaceWithHTML(Node&, const String&, SetHTMLOptions&&);
    static ExceptionOr<void> replaceWithHTMLUnsafe(Node&, Variant<Ref<TrustedHTML>, String>&&, HTMLInsertionOptions&&);
    static ExceptionOr<Ref<Document>> parseHTML(Document&, const String&, SetHTMLOptions&&);
    static ExceptionOr<Ref<Document>> parseHTMLUnsafe(Document&, Variant<Ref<TrustedHTML>, String>&&, HTMLDocumentOptions&&);

    static ExceptionOr<String> compliantLegacyHTML(Document&, Variant<Ref<TrustedHTML>, String>&&, const String& sink, SetHTMLUnsafeOptions&);
    static ExceptionOr<Ref<DocumentFragment>> parseLegacyFragment(ContainerNode&, Element&, const String&, SetHTMLUnsafeOptions&&);

    enum class Action : uint8_t { Keep, Remove, ReplaceWithChildren };
    Action action(const QualifiedName&) const;
    bool allowsAttribute(const QualifiedName&, const Attribute&) const;
    bool allowsComments() const { return *m_config.comments; }
    bool allowsProcessingInstruction(const String&) const;

private:
    enum class Mode : uint8_t { Safe, Unsafe, Legacy };
    static ExceptionOr<Ref<DocumentFragment>> parseFragment(ContainerNode&, Element&, const String&, SetHTMLOptions&&, Mode, bool runScripts);
    static ExceptionOr<Ref<Sanitizer>> fromOptions(SetHTMLOptions&&, Mode);
    enum class Position : uint8_t { ReplaceAll, Append, Prepend, Before, After, Replace };
    static ExceptionOr<void> insertHTML(Node&, Position, const String&, SetHTMLOptions&&, Mode, bool runScripts = false);
    static ExceptionOr<void> insertHTMLUnsafe(Node&, Position, Variant<Ref<TrustedHTML>, String>&&, HTMLInsertionOptions&&, const String& sink);
    static ExceptionOr<Ref<Document>> parseHTMLInternal(Document&, const String&, SetHTMLOptions&&, Mode);
    explicit Sanitizer(SanitizerConfig&&);
    SanitizerConfig m_config;
};

} // namespace WebCore
