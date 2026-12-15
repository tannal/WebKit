/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2004-2026 Apple Inc. All rights reserved.
 * Copyright (C) 2021-2024 Google Inc. All rights reserved.
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2011 Motorola Mobility. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#pragma once

#include "HTMLNames.h"

namespace WebCore {

inline constexpr auto legacyEventHandlerAttributes()
{
    // FIXME: Remove these special cases. These are not in IDL with [EventHandler] but were historically in this map.
    return std::array {
        &HTMLNames::onautocompleteAttr,
        &HTMLNames::onautocompleteerrorAttr,
        &HTMLNames::onbeforeloadAttr,
        &HTMLNames::onfocusinAttr,
        &HTMLNames::onfocusoutAttr,
        &HTMLNames::ongesturechangeAttr,
        &HTMLNames::ongestureendAttr,
        &HTMLNames::ongesturestartAttr,
        &HTMLNames::onwebkitbeginfullscreenAttr,
        &HTMLNames::onwebkitcurrentplaybacktargetiswirelesschangedAttr,
        &HTMLNames::onwebkitendfullscreenAttr,
        &HTMLNames::onwebkitfullscreenchangeAttr,
        &HTMLNames::onwebkitfullscreenerrorAttr,
        &HTMLNames::onwebkitkeyaddedAttr,
        &HTMLNames::onwebkitkeyerrorAttr,
        &HTMLNames::onwebkitkeymessageAttr,
        &HTMLNames::onwebkitneedkeyAttr,
        &HTMLNames::onwebkitplaybacktargetavailabilitychangedAttr,
        &HTMLNames::onwebkitpresentationmodechangedAttr,
    };
}

} // namespace WebCore
