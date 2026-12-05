/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 */

#include "pmstyle.h"

#include <vector>

#include "../dom/articulation.h"
#include "../dom/box.h"
#include "../dom/measurebase.h"
#include "../dom/score.h"
#include "../dom/text.h"
#include "../editing/editsystemlocks.h"
#include "../types/dimension.h"

#include "log.h"

using namespace mu::engraving;
using namespace mu::engraving::pm;

namespace {

bool enforceStyleValue(Score* score, Sid sid, const PropertyValue& value)
{
    PropertyValue oldValue = score->style().styleV(sid);
    if (oldValue == value) {
        return false;
    }

    score->style().set(sid, value);

    switch (sid) {
    case Sid::spatium:
        score->spatiumChanged(oldValue.toDouble(), value.toDouble());
        break;
    case Sid::createMultiMeasureRests:
        if (oldValue.toBool() && !value.toBool()) {
            EditSystemLocks::removeSystemLocksContainingMMRests(score);
        }
        break;
    default:
        break;
    }

    return true;
}

}

std::optional<int> mu::engraving::pm::parseStaffScale(const muse::String& value)
{
    if (value.isEmpty()) {
        return CATALOG_STAFF_SCALE;
    }

    bool valid = false;
    const int scale = value.toInt(&valid);
    if (!valid || value != muse::String::number(scale)) {
        return std::nullopt;
    }

    for (const int allowed : STAFF_SCALES) {
        if (scale == allowed) {
            return scale;
        }
    }

    return std::nullopt;
}

std::optional<int> mu::engraving::pm::staffScale(const Score* score)
{
    if (!score) {
        return std::nullopt;
    }

    return parseStaffScale(score->metaTag(String(STAFF_SCALE_TAG)));
}

std::unordered_map<Sid, PropertyValue> mu::engraving::pm::pianomaniaStyleValues(int staffScale)
{
    const double printableWidth = PmPageGeometry::pageWidthIn - (2.0 * PmPageGeometry::pageMarginIn);

    return {
        { Sid::pageWidth, PmPageGeometry::pageWidthIn },
        { Sid::pageHeight, PmPageGeometry::pageHeightIn },
        { Sid::pagePrintableWidth, printableWidth },
        { Sid::pageEvenLeftMargin, PmPageGeometry::pageMarginIn },
        { Sid::pageOddLeftMargin, PmPageGeometry::pageMarginIn },
        { Sid::pageEvenTopMargin, PmPageGeometry::pageMarginIn },
        { Sid::pageEvenBottomMargin, PmPageGeometry::pageMarginIn },
        { Sid::pageOddTopMargin, PmPageGeometry::pageMarginIn },
        { Sid::pageOddBottomMargin, PmPageGeometry::pageMarginIn },
        { Sid::pageTwosided, false },

        { Sid::spatium, PmPageGeometry::spatiumLayoutUnits * staffScale },
        { Sid::showHeader, false },
        { Sid::showFooter, false },
        { Sid::hideInstrumentNameIfOneInstrument, true },
        { Sid::firstSystemInstNameVisibility, int(InstrumentLabelVisibility::HIDE) },
        { Sid::subsSystemInstNameVisibility, int(InstrumentLabelVisibility::HIDE) },
        { Sid::enableIndentationOnFirstSystem, false },
        { Sid::firstSystemIndentationValue, Spatium(0.0) },
        { Sid::fingeringFontFace, String(u"Academico") },
        { Sid::fingeringFontSize, 8.0 },
        { Sid::fingeringFontStyle, int(FontStyle::Bold) },

        { Sid::clefKeyDistance, Spatium(1.0) },
        { Sid::clefTimesigDistance, Spatium(1.0) },
        { Sid::keyTimesigDistance, Spatium(1.25) },
        { Sid::systemHeaderDistance, Spatium(2.5) },
        { Sid::systemHeaderTimeSigDistance, Spatium(2.5) },
        { Sid::barNoteDistance, Spatium(1.0) },
        { Sid::noteBarDistance, Spatium(1.0) },
        { Sid::minNoteDistance, Spatium(0.5) },
        { Sid::accidentalDistance, Spatium(0.25) },
        { Sid::accidentalNoteDistance, Spatium(0.25) },
        { Sid::barAccidentalDistance, Spatium(0.65) },
        { Sid::measureSpacing, 1.5 },
        { Sid::minMeasureWidth, Spatium(8.0) },

        // Stem-side marks (a staccato under a beam) centre on the notehead.
        { Sid::articulationStemHAlign, int(ArticulationStemSideAlign::NOTEHEAD) },
        // A tuplet number is taller than a staff space, so inside the staff it
        // always crosses a line. Keep numbers and brackets outside the staff.
        { Sid::tupletOutOfStaff, true },
        // Key changes print only the new key; naturals appear only when returning to C major / A minor.
        { Sid::keySigNaturals, int(KeySigNatural::NONE) },

        { Sid::akkoladeDistance, Spatium(6.5) },
        { Sid::staffDistance, Spatium(6.5) },
        { Sid::minSystemDistance, Spatium(8.5) },
        { Sid::maxSystemDistance, Spatium(13.0) },
        { Sid::enableVerticalSpread, true },
        { Sid::spreadSystem, 2.5 },
        { Sid::minSystemSpread, Spatium(8.5) },
        { Sid::maxSystemSpread, Spatium(24.0) },
        { Sid::minStaffSpread, Spatium(5.5) },
        { Sid::maxAkkoladeDistance, Spatium(8.5) },
        { Sid::maxPageFillSpread, Spatium(6.0) },
        { Sid::lastSystemFillLimit, 0.3 },

        { Sid::showMeasureNumber, true },
        { Sid::showMeasureNumberOne, false },
        { Sid::measureNumberSystem, true },

        { Sid::hideEmptyStaves, false },
        { Sid::createMultiMeasureRests, false },
    };
}

namespace {
// The Pianomania style for the score's own staff scale. A score whose tag
// names no supported scale keeps its staff space; the coordinated export
// refuses it, so it never reaches the catalog.
std::unordered_map<Sid, PropertyValue> scoreStyleValues(const Score* score)
{
    const std::optional<int> scale = pm::staffScale(score);
    std::unordered_map<Sid, PropertyValue> values = pm::pianomaniaStyleValues(scale.value_or(pm::CATALOG_STAFF_SCALE));
    if (!scale) {
        LOGE() << "Unsupported " << String(pm::STAFF_SCALE_TAG) << " '" << score->metaTag(String(pm::STAFF_SCALE_TAG))
               << "'; the staff space is left as saved";
        values.erase(Sid::spatium);
    }
    return values;
}
}

bool mu::engraving::pm::enforcePianomaniaStyle(Score* score)
{
    if (!score) {
        return false;
    }

    bool changed = false;
    for (const auto& [sid, value] : scoreStyleValues(score)) {
        changed = enforceStyleValue(score, sid, value) || changed;
    }

    if (changed) {
        score->styleChanged();
    }

    return changed;
}

void mu::engraving::pm::applyPianomaniaStyle(Score* score)
{
    if (!score) {
        return;
    }

    score->undoChangeStyleValues(scoreStyleValues(score));
}

void mu::engraving::pm::stripHeaderFramesAndFooters(Score* score)
{
    if (!score) {
        return;
    }

    auto isPlaceholderTitle = [](const String& value) {
        const String trimmed = value.trimmed();
        return trimmed.isEmpty() || trimmed.toLower() == u"untitled score";
    };

    std::vector<EngravingItem*> framesToRemove;
    bool seenMeasure = false;
    for (MeasureBase* mb = score->first(); mb; mb = mb->next()) {
        if (mb->isMeasure()) {
            seenMeasure = true;
            continue;
        }

        if (!seenMeasure && (mb->isVBoxBase() || mb->isHBox())) {
            // Preserve leading VBox title metadata before stripping the frame
            // so MEI headers never fall back to "Untitled score".
            if (mb->isVBoxBase() && isPlaceholderTitle(score->metaTag(u"workTitle"))) {
                for (const EngravingItem* el : mb->el()) {
                    if (el && el->isText() && toText(el)->textStyleType() == TextStyleType::TITLE) {
                        const String titleText = toText(el)->plainText().trimmed();
                        if (!isPlaceholderTitle(titleText)) {
                            score->setMetaTag(u"workTitle", titleText);
                            break;
                        }
                    }
                }
            }
            framesToRemove.push_back(mb);
            continue;
        }

        if (seenMeasure && mb->isHBox() && !mb->nextMeasure()) {
            framesToRemove.push_back(mb);
        }
    }

    for (EngravingItem* frame : framesToRemove) {
        score->undoRemoveElement(frame);
    }
}
