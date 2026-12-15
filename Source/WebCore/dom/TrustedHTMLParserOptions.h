// Copyright (C) 2026 Contributors to the WebKit project
// SPDX-License-Identifier: BSD-2-Clause

#pragma once

#include "Sanitizer.h"
#include "ScriptWrappable.h"
#include "SetHTMLUnsafeOptions.h"
#include <wtf/RefCounted.h>

namespace WebCore {

// The policy result is a snapshot. Never retain a script-visible Sanitizer.
class TrustedHTMLParserOptions final : public ScriptWrappable, public RefCounted<TrustedHTMLParserOptions> {
    WTF_MAKE_TZONE_ALLOCATED(TrustedHTMLParserOptions);
public:
    static Ref<TrustedHTMLParserOptions> create(SetHTMLUnsafeOptions&& options)
    {
        return adoptRef(*new TrustedHTMLParserOptions(WTF::move(options)));
    }

    SetHTMLUnsafeOptions options() const { return m_options; }

private:
    explicit TrustedHTMLParserOptions(SetHTMLUnsafeOptions&& options)
        : m_options(WTF::move(options))
    {
    }

    const SetHTMLUnsafeOptions m_options;
};

} // namespace WebCore
