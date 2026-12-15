// Copyright (C) 2026 Contributors to the WebKit project
// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include "SanitizerConfig.h"
#include "SanitizerPresets.h"
#include <wtf/Ref.h>

namespace WebCore {

class Sanitizer;

struct SetHTMLOptions {
    std::optional<Variant<Ref<Sanitizer>, SanitizerConfig, SanitizerPresets>> sanitizer;
};

} // namespace WebCore
