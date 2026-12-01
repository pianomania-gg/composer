/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <memory>
#include <unordered_map>
#include <vector>

#include "../../types/types.h"

namespace mu::engraving {
class Chord;
class Measure;
class Note;
class Score;

class PianomaniaVelocityModel
{
public:
    struct TimelineSegment {
        Fraction startTick;
        Fraction endTick;
        int vStart = 74;
        int vEnd = 74;
        bool isHairpin = false;
        bool isCrescendo = false;
        ChangeMethod method = ChangeMethod::NORMAL;
        int homeVelocity = 74;
        int currentVelocity = 74;
    };

    struct TransientDynamic {
        enum class Kind : unsigned char {
            BOOST_FORMULA,
            STEP_TARGET
        };

        Kind kind = Kind::BOOST_FORMULA;
        bool isDoubleSff = false;
        int baseBoost = 0;
        double slope = 0.0;
        int addAboveDyn = 0;
        int minTarget = 0;
        int clampLo = 0;
        int clampHi = 0;
        int priority = -1;
    };

    struct DynEvaluation {
        int vDyn = 74;
        bool inActiveHairpin = false;
        bool isCrescendo = false;
        int hairpinStart = 74;
        int hairpinEnd = 74;
    };

    enum class GrandStaffRole : unsigned char {
        NONE,
        RH_POLY_SINGING,
        RH_MELODY,
        RH_ACCOMP,
        LH_MELODY,
        LH_ACCOMP,
        EQUAL_RH,
        EQUAL_LH,
        LH_SOLO
    };

    struct ChordContext {
        bool isPolySinging = false;
        bool isPolySubordinate = false;
        GrandStaffRole grandStaffRole = GrandStaffRole::NONE;
        bool onBeat = false;
        bool isMelodyVoice = false;
        bool startsSlur = false;
        bool endsSlur = false;
        int baseMicroDelta = 0;  // metric + agogic + contour + repeated-note motion
        int phraseArchDelta = 0; // 2-to-4-measure phrase arch (damped during active hairpins)
    };

    struct MeasureSpan {
        Fraction startTick;
        Fraction endTick;
        std::vector<bool> trackHasEvents;
    };

    static std::shared_ptr<PianomaniaVelocityModel> build(const Score* score);

    int noteVelocity(const Note* note, Fraction nonUnwoundTick, bool isGeneratedOrnamentSubNote,
                     int eventIndex = 0, int measureRepeatTickOffset = 0) const;

private:
    DynEvaluation evaluateDynamic(track_idx_t track, Fraction tick) const;
    int transientDynamicBoost(track_idx_t track, Fraction tick, int vDyn, bool& isDoubleSff) const;
    Fraction resolveEvalTick(track_idx_t track, Fraction nonUnwoundTick, int measureRepeatTickOffset) const;
    bool measureHasDynamicOrHairpin(track_idx_t track, Fraction tick) const;

    int computePrincipalNoteVelocity(const Note* note, const Chord* chord, Fraction noteEvalTick,
                                     Fraction chordEvalTick) const;
    int computeVoiceDelta(const ChordContext* ctx, int vDyn, int notePitch) const;
    static int computeChordDelta(const Chord* chord, const Note* note, bool isMelodyVoice);
    int computeMicroDelta(const ChordContext* ctx, bool inActiveHairpin, bool inCrescendo, int accentBoost) const;
    static int computeArticulationBoost(const Chord* chord, int vDyn, bool& hasStrongOrStandardAccent);

    std::vector<int> m_trackInitialBaselines;
    std::vector<std::vector<TimelineSegment> > m_trackTimelines;
    std::vector<std::unordered_map<int, TransientDynamic> > m_transientDynamics;
    std::vector<MeasureSpan> m_measureSpans;
    std::unordered_map<const Chord*, ChordContext> m_chordContexts;
};
} // namespace mu::engraving
