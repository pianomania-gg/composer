/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 */
#pragma once

#include <array>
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

// A score engraves its staves at one of these sizes. The page stays 10x7.5 in,
// so a larger staff fits fewer bars per line and fewer lines per page. The
// size is stored as a score meta tag whose value is the multiple of the
// catalog staff space; a score without the tag uses the catalog size.
struct PmStaffSize
{
    const char16_t* tagValue;
    double spatiumIn;
    // Left and right page margin. The 1.15 staff takes narrower side margins,
    // so a line holds about as many bars as it does at the catalog size.
    double sideMarginIn;
};

inline constexpr char16_t STAFF_SCALE_TAG[] = u"pianomaniaStaffScale";
inline constexpr std::array<PmStaffSize, 3> STAFF_SIZES { {
    { u"1", PmPageGeometry::spatiumIn, PmPageGeometry::pageMarginIn },
    { u"1.15", 0.0805, 0.35 },
    { u"2", 2.0 * PmPageGeometry::spatiumIn, PmPageGeometry::pageMarginIn },
} };
inline constexpr const PmStaffSize& CATALOG_STAFF_SIZE = STAFF_SIZES[0];

// The staff size a tag value names, or nullptr when the value names none of
// STAFF_SIZES. An empty value is the catalog size.
const PmStaffSize* parseStaffSize(const muse::String& value);
const PmStaffSize* staffSize(const Score* score);

std::unordered_map<Sid, PropertyValue> pianomaniaStyleValues(const PmStaffSize& staffSize);

bool enforcePianomaniaStyle(Score* score);
void applyPianomaniaStyle(Score* score);
void stripHeaderFramesAndFooters(Score* score);

}
