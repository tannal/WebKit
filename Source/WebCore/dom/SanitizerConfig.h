// Copyright (C) 2026 Contributors to the WebKit project
// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include "SanitizerElementNamespaceWithAttributes.h"
#include "SanitizerProcessingInstruction.h"

namespace WebCore {

using SanitizerElement = Variant<String, SanitizerElementNamespace>;
using SanitizerElementWithAttributes = Variant<String, SanitizerElementNamespaceWithAttributes>;
using SanitizerPI = Variant<String, SanitizerProcessingInstruction>;

struct SanitizerConfig {
    std::optional<Vector<SanitizerElementWithAttributes>> elements;
    std::optional<Vector<SanitizerElement>> removeElements;
    std::optional<Vector<SanitizerElement>> replaceWithChildrenElements;
    std::optional<Vector<SanitizerPI>> processingInstructions;
    std::optional<Vector<SanitizerPI>> removeProcessingInstructions;
    std::optional<Vector<SanitizerAttribute>> attributes;
    std::optional<Vector<SanitizerAttribute>> removeAttributes;
    std::optional<bool> comments;
    std::optional<bool> dataAttributes;
    std::optional<bool> javascriptURLs;
};

} // namespace WebCore
