// Copyright (C) 2026 Contributors to the WebKit project
// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include <wtf/text/WTFString.h>

namespace WebCore {

struct SanitizerElementNamespace {
    String name;
    String namespaceURI;

    bool operator==(const SanitizerElementNamespace&) const = default;
};

} // namespace WebCore
