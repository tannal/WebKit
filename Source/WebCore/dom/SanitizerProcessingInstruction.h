// Copyright (C) 2026 Contributors to the WebKit project
// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include <wtf/text/WTFString.h>

namespace WebCore {

struct SanitizerProcessingInstruction {
    String target;

    bool operator==(const SanitizerProcessingInstruction&) const = default;
};

} // namespace WebCore
