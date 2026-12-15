// Copyright (C) 2026 Contributors to the WebKit project
// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include "SanitizerAttributeNamespace.h"
#include "SanitizerElementNamespace.h"
#include <wtf/Variant.h>
#include <wtf/Vector.h>

namespace WebCore {

using SanitizerAttribute = Variant<String, SanitizerAttributeNamespace>;

struct SanitizerElementNamespaceWithAttributes : SanitizerElementNamespace {
    std::optional<Vector<SanitizerAttribute>> attributes;
    std::optional<Vector<SanitizerAttribute>> removeAttributes;

    bool operator==(const SanitizerElementNamespaceWithAttributes&) const = default;
};

} // namespace WebCore
