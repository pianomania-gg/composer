/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 */
#pragma once

#include <array>
#include <optional>
#include <unordered_map>

#include "../dom/mscore.h"
#include "../style/styledef.h"
#include "global/types/string.h"

namespace mu::engraving {
class Score;
}

namespace mu::engraving::pm {

struct PmPageGeometry
{
    static constexpr double pageWidthIn = 10.0;
    static constexpr double pageHeightIn = 7.5;
    static constexpr double pageMarginIn = 0.591;
    static constexpr double spatiumIn = 0.07;
    static constexpr double spatiumLayoutUnits = spatiumIn * DPI;
};

// A score may engrave its staves at a whole multiple of the catalog staff
// space. The page stays 10x7.5 in, so a larger staff fits fewer bars per line.
// The multiple is stored as a score meta tag; a score without the tag uses 1.
inline constexpr char16_t STAFF_SCALE_TAG[] = u"pianomaniaStaffScale";
inline constexpr int CATALOG_STAFF_SCALE = 1;
inline constexpr std::array<int, 2> STAFF_SCALES { 1, 2 };

// The staff scale a tag value names, or nullopt when the value names none of
// STAFF_SCALES. An empty value is the catalog scale.
std::optional<int> parseStaffScale(const muse::String& value);
std::optional<int> staffScale(const Score* score);

std::unordered_map<Sid, PropertyValue> pianomaniaStyleValues(int staffScale);

bool enforcePianomaniaStyle(Score* score);
void applyPianomaniaStyle(Score* score);
void stripHeaderFramesAndFooters(Score* score);

}
