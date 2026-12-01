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

#include "pianomaniavelocity.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_set>
#include <utility>

#include "compatmidirenderinternal.h"
#include "dom/articulation.h"
#include "dom/chord.h"
#include "dom/dynamic.h"
#include "dom/expression.h"
#include "dom/hairpin.h"
#include "dom/measure.h"
#include "dom/note.h"
#include "dom/part.h"
#include "dom/score.h"
#include "dom/segment.h"
#include "dom/sig.h"
#include "dom/slur.h"
#include "dom/staff.h"
#include "dom/stafftext.h"
#include "dom/tempo.h"
#include "dom/tie.h"
#include "dom/volta.h"
#include "types/constants.h"

namespace mu::engraving {
namespace {
constexpr int DEFAULT_BASELINE_VELOCITY = 74;
constexpr int HARD_MIN_VELOCITY = 27;
constexpr int BAND1_MIN_VELOCITY = 31;

struct RawDynamicItem {
    Fraction tick;
    const Dynamic* dynamic = nullptr;
    const Part* part = nullptr;
    staff_idx_t staffIdx = 0;
    track_idx_t track = 0;
    VoiceAssignment assignment = VoiceAssignment::ALL_VOICE_IN_INSTRUMENT;
};

struct RawHairpinItem {
    Fraction startTick;
    Fraction endTick;
    const Hairpin* hairpin = nullptr;
    const Part* part = nullptr;
    staff_idx_t staffIdx = 0;
    track_idx_t track = 0;
    VoiceAssignment assignment = VoiceAssignment::ALL_VOICE_IN_INSTRUMENT;
    bool isCrescendo = false;
    bool circledTip = false;
    ChangeMethod method = ChangeMethod::NORMAL;
};

struct SustainedEvent {
    enum class Kind : unsigned char {
        ABSOLUTE,
        RELATIVE_DELTA,
        SOTTO_VOCE
    };

    Fraction tick;
    Kind kind = Kind::ABSOLUTE;
    int value = DEFAULT_BASELINE_VELOCITY;
    int delta = 0;
    int clampLo = 36;
    int clampHi = 106;
    int priority = 0;
};

struct HairpinEvent {
    Fraction startTick;
    Fraction endTick;
    bool isCrescendo = false;
    bool circledTip = false;
    bool isVerbalFade = false;
    ChangeMethod method = ChangeMethod::NORMAL;
    int priority = 0;
};

struct VoltaRestorePoint {
    Fraction sourceTick;
    Fraction targetTick;
};

int priorityForVoiceAssignment(VoiceAssignment assignment, bool isVerbalText)
{
    if (isVerbalText) {
        return 0;
    }
    switch (assignment) {
    case VoiceAssignment::CURRENT_VOICE_ONLY:
        return 3;
    case VoiceAssignment::ALL_VOICE_IN_STAFF:
        return 2;
    case VoiceAssignment::ALL_VOICE_IN_INSTRUMENT:
        return 1;
    }
    return 1;
}

std::vector<track_idx_t> resolveTargetTracks(const Score* score, const Part* part, staff_idx_t staffIdx,
                                             track_idx_t sourceTrack, VoiceAssignment assignment)
{
    std::vector<track_idx_t> tracks;
    if (!score || staffIdx >= score->nstaves()) {
        return tracks;
    }

    switch (assignment) {
    case VoiceAssignment::CURRENT_VOICE_ONLY:
        if (score->staff(staffIdx)->isPrimaryStaff() && sourceTrack < score->ntracks()) {
            tracks.push_back(sourceTrack);
        }
        break;
    case VoiceAssignment::ALL_VOICE_IN_STAFF:
        if (score->staff(staffIdx)->isPrimaryStaff()) {
            for (track_idx_t t = staffIdx * VOICES; t < (staffIdx + 1) * VOICES; ++t) {
                tracks.push_back(t);
            }
        }
        break;
    case VoiceAssignment::ALL_VOICE_IN_INSTRUMENT:
        if (part) {
            for (const Staff* st : part->staves()) {
                if (!st || !st->isPrimaryStaff()) {
                    continue;
                }
                for (track_idx_t t = st->idx() * VOICES; t < (st->idx() + 1) * VOICES; ++t) {
                    tracks.push_back(t);
                }
            }
        }
        break;
    }
    return tracks;
}

String normalizeLowerPaddedText(const String& raw)
{
    String lower = raw.toLower();
    std::u16string out;
    out.reserve(lower.size() + 2);
    out.push_back(u' ');
    bool lastWasSpace = true;
    for (size_t i = 0; i < lower.size(); ++i) {
        const Char c = lower.at(i);
        if (c.isLetter() || c.isDigit()) {
            out.push_back(c.unicode());
            lastWasSpace = false;
        } else if (!lastWasSpace) {
            out.push_back(u' ');
            lastWasSpace = true;
        }
    }
    if (!lastWasSpace) {
        out.push_back(u' ');
    }
    return String(out.c_str());
}

String expandSymDynamicTags(const String& xmlText)
{
    String s = xmlText;
    s.replace(u"<sym>dynamicPiano</sym>", u" p ");
    s.replace(u"<sym>dynamicForte</sym>", u" f ");
    s.replace(u"<sym>dynamicMezzo</sym>", u" m ");
    s.replace(u"<sym>dynamicSforzando</sym>", u" s ");
    s.replace(u"<sym>dynamicRinforzando</sym>", u" r ");
    s.replace(u"<sym>dynamicZ</sym>", u" z ");
    s.replace(u"<sym>dynamicNiente</sym>", u" n ");
    // Strip any remaining XML tags.
    std::u16string stripped;
    bool inTag = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char16_t ch = s.at(i).unicode();
        if (ch == u'<') {
            inTag = true;
            stripped.push_back(u' ');
        } else if (ch == u'>') {
            inTag = false;
            stripped.push_back(u' ');
        } else if (!inTag) {
            stripped.push_back(ch);
        }
    }
    return String(stripped.c_str());
}

struct ParsedDynamicResult {
    bool hasSustained = false;
    SustainedEvent::Kind sustainedKind = SustainedEvent::Kind::ABSOLUTE;
    int sustainedValue = DEFAULT_BASELINE_VELOCITY;
    int relativeDelta = 0;
    int clampLo = 36;
    int clampHi = 106;

    bool hasPostAttackSustained = false;
    int postAttackSustained = DEFAULT_BASELINE_VELOCITY;

    bool hasTransient = false;
    PianomaniaVelocityModel::TransientDynamic transient;
};

bool parseOtherDynamicTokens(const String& padded, ParsedDynamicResult& out)
{
    if (padded.contains(u" ppp ")) {
        out.hasSustained = true;
        out.sustainedValue = 34;
        return true;
    }
    if (padded.contains(u" fff ")) {
        out.hasSustained = true;
        out.sustainedValue = 109;
        return true;
    }
    if (padded.contains(u" pp ")) {
        out.hasSustained = true;
        out.sustainedValue = 49;
        return true;
    }
    if (padded.contains(u" ff ")) {
        out.hasSustained = true;
        out.sustainedValue = 99;
        return true;
    }
    if (padded.contains(u" mp ")) {
        out.hasSustained = true;
        out.sustainedValue = 67;
        return true;
    }
    if (padded.contains(u" mf ")) {
        out.hasSustained = true;
        out.sustainedValue = 74;
        return true;
    }
    if (padded.contains(u" poco f ")) {
        out.hasSustained = true;
        out.sustainedValue = 82;
        return true;
    }
    if (padded.contains(u" piu f ") || padded.contains(u" più f ")) {
        out.hasSustained = true;
        out.sustainedKind = SustainedEvent::Kind::RELATIVE_DELTA;
        out.relativeDelta = 10;
        out.clampLo = 36;
        out.clampHi = 106;
        return true;
    }
    if (padded.contains(u" piu p ") || padded.contains(u" più p ") || padded.contains(u" meno f ")) {
        out.hasSustained = true;
        out.sustainedKind = SustainedEvent::Kind::RELATIVE_DELTA;
        out.relativeDelta = -8;
        out.clampLo = 36;
        out.clampHi = 106;
        return true;
    }
    if (padded.contains(u" sf ") || padded.contains(u" sfz ") || padded.contains(u" fz ")) {
        out.hasTransient = true;
        out.transient.kind = PianomaniaVelocityModel::TransientDynamic::Kind::BOOST_FORMULA;
        out.transient.baseBoost = 19;
        out.transient.slope = 0.10;
        return true;
    }
    if (padded.contains(u" p ")) {
        out.hasSustained = true;
        out.sustainedValue = 56;
        return true;
    }
    if (padded.contains(u" f ")) {
        out.hasSustained = true;
        out.sustainedValue = 88;
        return true;
    }
    return false;
}

ParsedDynamicResult parseDynamic(const Dynamic* d)
{
    ParsedDynamicResult out;
    switch (d->dynamicType()) {
    case DynamicType::PPPPPP:
    case DynamicType::PPPPP:
    case DynamicType::PPPP:
        out.hasSustained = true;
        out.sustainedValue = 29;
        return out;
    case DynamicType::PPP:
        out.hasSustained = true;
        out.sustainedValue = 34;
        return out;
    case DynamicType::PP:
        out.hasSustained = true;
        out.sustainedValue = 49;
        return out;
    case DynamicType::P:
        out.hasSustained = true;
        out.sustainedValue = 56;
        return out;
    case DynamicType::MP:
        out.hasSustained = true;
        out.sustainedValue = 67;
        return out;
    case DynamicType::MF:
        out.hasSustained = true;
        out.sustainedValue = 74;
        return out;
    case DynamicType::F:
        out.hasSustained = true;
        out.sustainedValue = 88;
        return out;
    case DynamicType::FF:
        out.hasSustained = true;
        out.sustainedValue = 99;
        return out;
    case DynamicType::FFF:
        out.hasSustained = true;
        out.sustainedValue = 109;
        return out;
    case DynamicType::FFFF:
    case DynamicType::FFFFF:
    case DynamicType::FFFFFF:
        out.hasSustained = true;
        out.sustainedValue = 113;
        return out;
    case DynamicType::N:
        out.hasSustained = true;
        out.sustainedValue = 27;
        return out;
    case DynamicType::SF:
    case DynamicType::SFZ:
    case DynamicType::FZ:
    case DynamicType::RFZ:
    case DynamicType::RF:
    case DynamicType::R:
    case DynamicType::S:
        out.hasTransient = true;
        out.transient.kind = PianomaniaVelocityModel::TransientDynamic::Kind::BOOST_FORMULA;
        out.transient.baseBoost = 19;
        out.transient.slope = 0.10;
        return out;
    case DynamicType::SFF:
    case DynamicType::SFFZ:
    case DynamicType::SFFF:
    case DynamicType::SFFFZ:
        out.hasTransient = true;
        out.transient.kind = PianomaniaVelocityModel::TransientDynamic::Kind::BOOST_FORMULA;
        out.transient.isDoubleSff = true;
        out.transient.baseBoost = 24;
        out.transient.slope = 0.10;
        return out;
    case DynamicType::M:
    case DynamicType::Z:
        out.hasTransient = true;
        out.transient.kind = PianomaniaVelocityModel::TransientDynamic::Kind::BOOST_FORMULA;
        out.transient.baseBoost = 12;
        out.transient.slope = 0.0;
        return out;
    case DynamicType::FP:
        out.hasTransient = true;
        out.transient.kind = PianomaniaVelocityModel::TransientDynamic::Kind::STEP_TARGET;
        out.transient.addAboveDyn = 16;
        out.transient.minTarget = 72;
        out.transient.clampLo = 66;
        out.transient.clampHi = 92;
        out.hasPostAttackSustained = true;
        out.postAttackSustained = 56;
        return out;
    case DynamicType::SFP:
        out.hasTransient = true;
        out.transient.kind = PianomaniaVelocityModel::TransientDynamic::Kind::STEP_TARGET;
        out.transient.addAboveDyn = 18;
        out.transient.minTarget = 74;
        out.transient.clampLo = 68;
        out.transient.clampHi = 94;
        out.hasPostAttackSustained = true;
        out.postAttackSustained = 56;
        return out;
    case DynamicType::SFPP:
        out.hasTransient = true;
        out.transient.kind = PianomaniaVelocityModel::TransientDynamic::Kind::STEP_TARGET;
        out.transient.addAboveDyn = 18;
        out.transient.minTarget = 70;
        out.transient.clampLo = 64;
        out.transient.clampHi = 90;
        out.hasPostAttackSustained = true;
        out.postAttackSustained = 49;
        return out;
    case DynamicType::PF:
        out.hasSustained = true;
        out.sustainedValue = 56;
        out.hasPostAttackSustained = true;
        out.postAttackSustained = 88;
        return out;
    case DynamicType::OTHER:
    case DynamicType::LAST:
    default: {
        const String norm = normalizeLowerPaddedText(d->plainText());
        if (parseOtherDynamicTokens(norm, out)) {
            return out;
        }
        const String xml = d->xmlText();
        if (xml.contains(u"<sym>")) {
            const String expanded = normalizeLowerPaddedText(expandSymDynamicTags(xml));
            if (parseOtherDynamicTokens(expanded, out)) {
                return out;
            }
        }
        out.hasSustained = true;
        const int legacyVel = d->velocity();
        if (legacyVel <= 0) {
            out.sustainedValue = DEFAULT_BASELINE_VELOCITY;
        } else {
            const int clamped = std::clamp(legacyVel, 16, 126);
            out.sustainedValue = std::clamp(
                static_cast<int>(std::lround(34.0 + (clamped - 16) * (108.0 - 34.0) / (126.0 - 16.0))),
                34, 108);
        }
        return out;
    }
    }
}

bool containsStandaloneForte(const String& padded)
{
    size_t pos = 0;
    while ((pos = padded.indexOf(u" forte ", pos)) != muse::nidx) {
        bool precededByMezzo = false;
        if (pos >= 6 && padded.mid(pos - 6, 7) == u" mezzo ") {
            precededByMezzo = true;
        }
        if (!precededByMezzo) {
            return true;
        }
        pos += 6;
    }
    return false;
}

bool parseVerbalDynamic(const String& padded, SustainedEvent& outEvent)
{
    if (padded.contains(u" pianississimo ")) {
        outEvent.kind = SustainedEvent::Kind::ABSOLUTE;
        outEvent.value = 34;
        return true;
    }
    if (padded.contains(u" pianissimo ") || padded.contains(u" sempre pp ")) {
        outEvent.kind = SustainedEvent::Kind::ABSOLUTE;
        outEvent.value = 49;
        return true;
    }
    if (padded.contains(u" sempre piano ") || padded.contains(u" sempre p ")) {
        outEvent.kind = SustainedEvent::Kind::ABSOLUTE;
        outEvent.value = 56;
        return true;
    }
    if (padded.contains(u" mezzo piano ")) {
        outEvent.kind = SustainedEvent::Kind::ABSOLUTE;
        outEvent.value = 67;
        return true;
    }
    if (padded.contains(u" mezzo forte ")) {
        outEvent.kind = SustainedEvent::Kind::ABSOLUTE;
        outEvent.value = 74;
        return true;
    }
    if (padded.contains(u" fortissimo ") || padded.contains(u" sempre ff ")) {
        outEvent.kind = SustainedEvent::Kind::ABSOLUTE;
        outEvent.value = 99;
        return true;
    }
    if (padded.contains(u" sempre forte ") || padded.contains(u" sempre f ") || containsStandaloneForte(padded)) {
        outEvent.kind = SustainedEvent::Kind::ABSOLUTE;
        outEvent.value = 88;
        return true;
    }
    if (padded.contains(u" sotto voce ") || padded.contains(u" mezza voce ")) {
        outEvent.kind = SustainedEvent::Kind::SOTTO_VOCE;
        outEvent.value = 56;
        return true;
    }
    return false;
}

bool hasVerbalFadeText(const String& padded)
{
    return padded.contains(u" smorz ")
           || padded.contains(u" smorzando ")
           || padded.contains(u" morendo ")
           || padded.contains(u" perdendosi ")
           || padded.contains(u" calando ");
}

constexpr double PI = 3.14159265358979323846;
constexpr double HALF_PI = 1.57079632679489661923;

double shapeHairpinProgress(double u, ChangeMethod method)
{
    u = std::clamp(u, 0.0, 1.0);
    switch (method) {
    case ChangeMethod::EASE_IN:
        return 1.0 - std::cos(u * HALF_PI);
    case ChangeMethod::EASE_OUT:
        return std::sin(u * HALF_PI);
    case ChangeMethod::EASE_IN_OUT:
        return 0.5 - 0.5 * std::cos(u * PI);
    case ChangeMethod::EXPONENTIAL:
    case ChangeMethod::NORMAL:
    default:
        return 0.65 * u + 0.35 * (0.5 - 0.5 * std::cos(u * PI));
    }
}

PianomaniaVelocityModel::DynEvaluation evaluateSegments(
    const std::vector<PianomaniaVelocityModel::TimelineSegment>& segments, Fraction tick, int initialBaseline)
{
    PianomaniaVelocityModel::DynEvaluation eval;
    eval.vDyn = initialBaseline;
    eval.hairpinStart = initialBaseline;
    eval.hairpinEnd = initialBaseline;
    if (segments.empty()) {
        return eval;
    }

    auto it = std::upper_bound(segments.begin(), segments.end(), tick,
                               [](Fraction t, const PianomaniaVelocityModel::TimelineSegment& seg) {
        return t < seg.startTick;
    });
    if (it == segments.begin()) {
        return eval;
    }

    const auto& seg = *std::prev(it);
    if (!seg.isHairpin || tick >= seg.endTick || seg.endTick <= seg.startTick) {
        eval.vDyn = seg.isHairpin ? seg.vEnd : seg.vStart;
        return eval;
    }

    const int64_t span = (seg.endTick - seg.startTick).ticks();
    if (span <= 0) {
        eval.vDyn = seg.vEnd;
        return eval;
    }

    const double u = static_cast<double>((tick - seg.startTick).ticks()) / static_cast<double>(span);
    const double shaped = shapeHairpinProgress(u, seg.method);
    eval.vDyn = static_cast<int>(std::lround(seg.vStart + (seg.vEnd - seg.vStart) * shaped));
    eval.inActiveHairpin = (seg.vStart != seg.vEnd);
    eval.isCrescendo = seg.isCrescendo;
    eval.hairpinStart = seg.vStart;
    eval.hairpinEnd = seg.vEnd;
    return eval;
}

std::pair<int, int> evaluateTimelineState(
    const std::vector<PianomaniaVelocityModel::TimelineSegment>& segments, Fraction tick, int initialBaseline)
{
    if (segments.empty()) {
        return { initialBaseline, initialBaseline };
    }

    auto it = std::upper_bound(segments.begin(), segments.end(), tick,
                               [](Fraction t, const PianomaniaVelocityModel::TimelineSegment& seg) {
        return t < seg.startTick;
    });
    if (it == segments.begin()) {
        return { initialBaseline, initialBaseline };
    }

    const auto& seg = *std::prev(it);
    if (!seg.isHairpin || tick >= seg.endTick || seg.endTick <= seg.startTick) {
        return { seg.homeVelocity, seg.isHairpin ? seg.vEnd : seg.vStart };
    }

    const int cur = evaluateSegments(segments, tick, initialBaseline).vDyn;
    return { seg.homeVelocity, cur };
}

std::pair<int, int> touchBandBounds(int vDyn)
{
    if (vDyn <= 30) {
        return { 27, 30 };
    }
    if (vDyn <= 60) {
        return { 31, 60 };
    }
    if (vDyn <= 90) {
        return { 61, 90 };
    }
    if (vDyn <= 110) {
        return { 91, 110 };
    }
    return { 111, 116 };
}

int chordTopPitch(const Chord* chord)
{
    int top = 0;
    for (const Note* n : chord->notes()) {
        top = std::max(top, n->pitch());
    }
    return top;
}

int chordMaxSize(const std::vector<Chord*>& chords)
{
    int maxSz = 0;
    for (const Chord* c : chords) {
        maxSz = std::max(maxSz, static_cast<int>(c->notes().size()));
    }
    return maxSz;
}

double chordMeanDuration(const std::vector<Chord*>& chords)
{
    if (chords.empty()) {
        return 0.0;
    }
    double sum = 0.0;
    for (const Chord* c : chords) {
        sum += static_cast<double>(c->actualTicks().ticks());
    }
    return sum / static_cast<double>(chords.size());
}

bool isRepetitiveOstinato(const std::vector<Chord*>& chords)
{
    if (chords.size() < 4) {
        return false;
    }
    int multiNoteChords = 0;
    std::set<int> uniqueTopPitches;
    int reversals = 0;
    int prevDir = 0;
    int prevPitch = chordTopPitch(chords.front());

    for (size_t i = 0; i < chords.size(); ++i) {
        if (chords[i]->notes().size() >= 2) {
            ++multiNoteChords;
        }
        const int p = chordTopPitch(chords[i]);
        uniqueTopPitches.insert(p);
        if (i > 0) {
            const int dir = (p > prevPitch) ? 1 : ((p < prevPitch) ? -1 : 0);
            if (dir != 0 && prevDir != 0 && dir != prevDir) {
                ++reversals;
            }
            if (dir != 0) {
                prevDir = dir;
            }
            prevPitch = p;
        }
    }

    if (multiNoteChords >= 2) {
        return true;
    }
    if (chords.size() >= 6) {
        if (uniqueTopPitches.size() <= chords.size() / 2 + 1) {
            return true;
        }
        if (reversals >= static_cast<int>(chords.size() / 2)) {
            return true;
        }
    }
    return false;
}

int resolveSustainedTarget(const SustainedEvent& ev, int currentVelocity)
{
    switch (ev.kind) {
    case SustainedEvent::Kind::ABSOLUTE:
        return ev.value;
    case SustainedEvent::Kind::RELATIVE_DELTA:
        return std::clamp(currentVelocity + ev.delta, ev.clampLo, ev.clampHi);
    case SustainedEvent::Kind::SOTTO_VOCE:
        return currentVelocity > 58 ? 56 : currentVelocity;
    }
    return currentVelocity;
}

bool hasChordOnStaffInRange(const Score* score, staff_idx_t staffIdx, Fraction startTick, Fraction endTick)
{
    if (endTick <= startTick) {
        return false;
    }
    const track_idx_t strack = staffIdx * VOICES;
    const track_idx_t etrack = (staffIdx + 1) * VOICES;
    for (const Measure* m = score->tick2measure(startTick); m && m->tick() < endTick; m = m->nextMeasure()) {
        for (const Segment* s = m->first(SegmentType::ChordRest); s && s->tick() < endTick; s = s->next(SegmentType::ChordRest)) {
            if (s->tick() < startTick) {
                continue;
            }
            for (track_idx_t t = strack; t < etrack; ++t) {
                const EngravingItem* el = s->element(t);
                if (el && el->isChord() && !toChord(el)->isGrace()) {
                    return true;
                }
            }
        }
    }
    return false;
}

int computeMetricPulse(const Measure* measure, const Chord* chord)
{
    const TimeSigFrac ts(measure->timesig());
    const int rtick = chord->rtick().ticks();
    const int beatTicks = std::max(1, ts.beatTicks());
    const int measureTicks = std::max(1, ts.ticksPerMeasure());

    if (rtick == 0) {
        return 2;
    }

    const bool isOffBeat = (rtick % beatTicks) != 0;
    if (isOffBeat) {
        bool tiedAcrossNextBeat = false;
        const int chordDur = chord->actualTicks().ticks();
        const int nextBeatTick = (rtick / beatTicks + 1) * beatTicks;
        for (const Note* n : chord->notes()) {
            if (n->tieFor() && rtick + chordDur >= nextBeatTick) {
                tiedAcrossNextBeat = true;
                break;
            }
        }
        if (tiedAcrossNextBeat || chordDur >= 2 * beatTicks) {
            return 2;
        }
        const int eighthTicks = Constants::DIVISION / 2;
        return (rtick % eighthTicks == 0) ? -1 : -2;
    }

    const int num = ts.numerator();
    const int den = ts.denominator();
    const bool hasMidpointStrong = (num == 4) || (num == 2 && den == 2) || (num == 6) || (num == 12);
    if (hasMidpointStrong && rtick == measureTicks / 2) {
        return 1;
    }
    if ((num == 9 || num == 12) && den == 8 && (rtick % beatTicks == 0)) {
        return 1;
    }

    return 0;
}
} // namespace

std::shared_ptr<PianomaniaVelocityModel> PianomaniaVelocityModel::build(const Score* score)
{
    auto model = std::make_shared<PianomaniaVelocityModel>();
    if (!score || !score->firstMeasure() || score->ntracks() == 0) {
        return model;
    }

    const size_t ntracks = score->ntracks();
    model->m_trackInitialBaselines.assign(ntracks, DEFAULT_BASELINE_VELOCITY);
    model->m_trackTimelines.resize(ntracks);
    model->m_transientDynamics.resize(ntracks);

    // Collect measure spans for measure-repeat (%) dynamic lookups and measure indices for phrase arch.
    std::unordered_map<const Measure*, int> measureIndexByPtr;
    int measureOrdinal = 0;
    for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
        measureIndexByPtr[m] = measureOrdinal++;
        MeasureSpan span;
        span.startTick = m->tick();
        span.endTick = m->endTick();
        span.trackHasEvents.assign(ntracks, false);
        model->m_measureSpans.push_back(std::move(span));
    }

    auto markMeasureRangeHasEvents = [&](track_idx_t track, Fraction stick, Fraction etick) {
        if (track >= ntracks) {
            return;
        }
        for (MeasureSpan& span : model->m_measureSpans) {
            if (span.endTick <= stick) {
                continue;
            }
            if (span.startTick >= etick) {
                break;
            }
            span.trackHasEvents[track] = true;
        }
    };

    // 1. Collect explicit <Dynamic> items and verbal <Expression> / <StaffText>.
    std::vector<RawDynamicItem> rawDynamics;
    struct VerbalTextItem {
        Fraction tick;
        const Measure* measure = nullptr;
        const Part* part = nullptr;
        staff_idx_t staffIdx = 0;
        track_idx_t track = 0;
        VoiceAssignment assignment = VoiceAssignment::ALL_VOICE_IN_INSTRUMENT;
        String paddedText;
    };
    std::vector<VerbalTextItem> verbalTexts;

    for (const Segment* seg = score->firstMeasure()->first(); seg; seg = seg->next1()) {
        const Fraction tick = seg->tick();
        for (const EngravingItem* e : seg->annotations()) {
            if (!e || !e->staff() || !e->staff()->isPrimaryStaff()) {
                continue;
            }
            if (e->isDynamic()) {
                const Dynamic* d = toDynamic(e);
                if (!d->playDynamic()) {
                    continue;
                }
                rawDynamics.push_back({ tick, d, d->part(), d->staffIdx(), d->track(), d->voiceAssignment() });
            } else if (e->isExpression() || e->isStaffText()) {
                const TextBase* tb = toTextBase(e);
                const String padded = normalizeLowerPaddedText(tb->plainText());
                verbalTexts.push_back({ tick, seg->measure(), tb->part(), tb->staffIdx(), tb->track(),
                                        tb->voiceAssignment(), padded });
            }
        }
    }

    // Disambiguate same-tick grand-staff and multi-voice <Dynamic> items.
    std::unordered_map<int, std::unordered_map<const Part*, std::vector<size_t> > > dynByTickPart;
    for (size_t i = 0; i < rawDynamics.size(); ++i) {
        if (rawDynamics[i].assignment == VoiceAssignment::ALL_VOICE_IN_INSTRUMENT) {
            dynByTickPart[rawDynamics[i].tick.ticks()][rawDynamics[i].part].push_back(i);
        }
    }
    for (const auto& [tickInt, byPart] : dynByTickPart) {
        (void)tickInt;
        for (const auto& [partPtr, indices] : byPart) {
            (void)partPtr;
            std::unordered_set<staff_idx_t> distinctStaves;
            for (size_t idx : indices) {
                distinctStaves.insert(rawDynamics[idx].staffIdx);
            }
            if (distinctStaves.size() >= 2) {
                for (size_t idx : indices) {
                    rawDynamics[idx].assignment = VoiceAssignment::ALL_VOICE_IN_STAFF;
                }
            }
        }
    }

    std::unordered_map<int, std::unordered_map<staff_idx_t, std::vector<size_t> > > dynByTickStaff;
    for (size_t i = 0; i < rawDynamics.size(); ++i) {
        if (rawDynamics[i].assignment != VoiceAssignment::CURRENT_VOICE_ONLY) {
            dynByTickStaff[rawDynamics[i].tick.ticks()][rawDynamics[i].staffIdx].push_back(i);
        }
    }
    for (const auto& [tickInt, byStaff] : dynByTickStaff) {
        (void)tickInt;
        for (const auto& [staffIdx, indices] : byStaff) {
            (void)staffIdx;
            std::unordered_set<track_idx_t> distinctTracks;
            for (size_t idx : indices) {
                distinctTracks.insert(rawDynamics[idx].track);
            }
            if (distinctTracks.size() >= 2) {
                for (size_t idx : indices) {
                    rawDynamics[idx].assignment = VoiceAssignment::CURRENT_VOICE_ONLY;
                }
            }
        }
    }

    // 2. Collect Hairpins and disambiguate same-tick grand-staff / multi-voice start ticks.
    std::vector<RawHairpinItem> rawHairpins;
    for (const auto& sp : score->spanner()) {
        const Spanner* s = sp.second;
        if (!s || !s->isHairpin() || !s->playSpanner() || !s->staff() || !s->staff()->isPrimaryStaff()) {
            continue;
        }
        const Hairpin* h = toHairpin(s);
        if (h->tick2() <= h->tick() || (!h->isCrescendo() && !h->isDecrescendo())) {
            continue;
        }
        rawHairpins.push_back({ h->tick(), h->tick2(), h, h->part(), h->staffIdx(), h->track(),
                                h->voiceAssignment(), h->isCrescendo(), h->hairpinCircledTip(), h->veloChangeMethod() });
    }

    std::unordered_map<int, std::unordered_map<const Part*, std::vector<size_t> > > hpByTickPart;
    for (size_t i = 0; i < rawHairpins.size(); ++i) {
        if (rawHairpins[i].assignment == VoiceAssignment::ALL_VOICE_IN_INSTRUMENT) {
            hpByTickPart[rawHairpins[i].startTick.ticks()][rawHairpins[i].part].push_back(i);
        }
    }
    for (const auto& [tickInt, byPart] : hpByTickPart) {
        (void)tickInt;
        for (const auto& [partPtr, indices] : byPart) {
            (void)partPtr;
            std::unordered_set<staff_idx_t> distinctStaves;
            for (size_t idx : indices) {
                distinctStaves.insert(rawHairpins[idx].staffIdx);
            }
            if (distinctStaves.size() >= 2) {
                for (size_t idx : indices) {
                    rawHairpins[idx].assignment = VoiceAssignment::ALL_VOICE_IN_STAFF;
                }
            }
        }
    }

    std::unordered_map<int, std::unordered_map<staff_idx_t, std::vector<size_t> > > hpByTickStaff;
    for (size_t i = 0; i < rawHairpins.size(); ++i) {
        if (rawHairpins[i].assignment != VoiceAssignment::CURRENT_VOICE_ONLY) {
            hpByTickStaff[rawHairpins[i].startTick.ticks()][rawHairpins[i].staffIdx].push_back(i);
        }
    }
    for (const auto& [tickInt, byStaff] : hpByTickStaff) {
        (void)tickInt;
        for (const auto& [staffIdx, indices] : byStaff) {
            (void)staffIdx;
            std::unordered_set<track_idx_t> distinctTracks;
            for (size_t idx : indices) {
                distinctTracks.insert(rawHairpins[idx].track);
            }
            if (distinctTracks.size() >= 2) {
                for (size_t idx : indices) {
                    rawHairpins[idx].assignment = VoiceAssignment::CURRENT_VOICE_ONLY;
                }
            }
        }
    }

    // 3. Distribute sustained dynamics, transient dynamics, and hairpins per track.
    std::vector<std::map<Fraction, SustainedEvent> > sustainedByTrack(ntracks);
    std::vector<std::vector<HairpinEvent> > hairpinsByTrack(ntracks);

    auto insertSustained = [&](track_idx_t track, const SustainedEvent& ev) {
        if (track >= ntracks) {
            return;
        }
        auto& map = sustainedByTrack[track];
        auto it = map.find(ev.tick);
        if (it == map.end() || ev.priority >= it->second.priority) {
            map[ev.tick] = ev;
        }
        markMeasureRangeHasEvents(track, ev.tick, ev.tick + Fraction::fromTicks(1));
    };

    auto insertTransient = [&](track_idx_t track, Fraction tick, TransientDynamic td) {
        if (track >= ntracks) {
            return;
        }
        auto& map = model->m_transientDynamics[track];
        auto it = map.find(tick.ticks());
        if (it == map.end() || td.priority >= it->second.priority) {
            map[tick.ticks()] = td;
        }
        markMeasureRangeHasEvents(track, tick, tick + Fraction::fromTicks(1));
    };

    for (const RawDynamicItem& item : rawDynamics) {
        const ParsedDynamicResult parsed = parseDynamic(item.dynamic);
        const int prio = priorityForVoiceAssignment(item.assignment, false);
        const std::vector<track_idx_t> tracks = resolveTargetTracks(
            score, item.part, item.staffIdx, item.track, item.assignment);
        for (track_idx_t track : tracks) {
            if (parsed.hasSustained) {
                SustainedEvent ev;
                ev.tick = item.tick;
                ev.kind = parsed.sustainedKind;
                ev.value = parsed.sustainedValue;
                ev.delta = parsed.relativeDelta;
                ev.clampLo = parsed.clampLo;
                ev.clampHi = parsed.clampHi;
                ev.priority = prio;
                insertSustained(track, ev);
            }
            if (parsed.hasTransient) {
                TransientDynamic td = parsed.transient;
                td.priority = prio;
                insertTransient(track, item.tick, td);
            }
            if (parsed.hasPostAttackSustained) {
                SustainedEvent post;
                post.tick = item.tick + Fraction::fromTicks(1);
                post.kind = SustainedEvent::Kind::ABSOLUTE;
                post.value = parsed.postAttackSustained;
                post.priority = prio;
                insertSustained(track, post);
            }
        }
    }

    for (const RawHairpinItem& hp : rawHairpins) {
        const int prio = priorityForVoiceAssignment(hp.assignment, false);
        const std::vector<track_idx_t> tracks = resolveTargetTracks(
            score, hp.part, hp.staffIdx, hp.track, hp.assignment);
        for (track_idx_t track : tracks) {
            if (track >= ntracks) {
                continue;
            }
            hairpinsByTrack[track].push_back({
                hp.startTick,
                hp.endTick,
                hp.isCrescendo,
                hp.circledTip,
                false,
                hp.method,
                prio
            });
            markMeasureRangeHasEvents(track, hp.startTick, hp.endTick);
        }
    }

    // Apply verbal dynamics and verbal gradual fades when no higher-priority explicit mark occupies them.
    for (const VerbalTextItem& vt : verbalTexts) {
        SustainedEvent verbalDyn;
        const bool hasDyn = parseVerbalDynamic(vt.paddedText, verbalDyn);
        const bool hasFade = hasVerbalFadeText(vt.paddedText);
        if (!hasDyn && !hasFade) {
            continue;
        }
        const std::vector<track_idx_t> tracks = resolveTargetTracks(
            score, vt.part, vt.staffIdx, vt.track, vt.assignment);
        for (track_idx_t track : tracks) {
            if (track >= ntracks) {
                continue;
            }
            if (hasDyn) {
                verbalDyn.tick = vt.tick;
                verbalDyn.priority = 0;
                insertSustained(track, verbalDyn);
            }
            if (hasFade && vt.measure) {
                const Fraction mStart = vt.measure->tick();
                const Fraction mEnd = vt.measure->endTick();
                const bool hasRealHairpinInMeasure = std::any_of(
                    hairpinsByTrack[track].begin(), hairpinsByTrack[track].end(),
                    [mStart, mEnd](const HairpinEvent& h) {
                    return !h.isVerbalFade && h.startTick >= mStart && h.startTick < mEnd;
                });
                if (!hasRealHairpinInMeasure) {
                    const Fraction fadeEnd = vt.measure->nextMeasure() ? vt.measure->nextMeasure()->endTick() : mEnd;
                    if (fadeEnd > vt.tick) {
                        hairpinsByTrack[track].push_back({
                            vt.tick,
                            fadeEnd,
                            false,
                            false,
                            true,
                            ChangeMethod::NORMAL,
                            0
                        });
                        markMeasureRangeHasEvents(track, vt.tick, fadeEnd);
                    }
                }
            }
        }
    }

    // Compute lyrical / character opening baseline per part when Measure 1 has no explicit <Dynamic>.
    const Measure* firstMeasure = score->firstMeasure();
    const Fraction m1Start = firstMeasure->tick();
    const Fraction m1End = firstMeasure->endTick();
    const double m1Tempo = score->tempomap()->tempo(m1Start.ticks()).val;
    for (const Part* part : score->parts()) {
        bool hasM1ExplicitDyn = false;
        std::optional<int> earliestExplicitDyn;
        Fraction earliestTick = Fraction::max();
        for (const RawDynamicItem& item : rawDynamics) {
            if (item.part != part) {
                continue;
            }
            if (item.tick >= m1Start && item.tick < m1End) {
                hasM1ExplicitDyn = true;
                break;
            }
            if (item.tick < earliestTick) {
                const ParsedDynamicResult parsed = parseDynamic(item.dynamic);
                if (parsed.hasSustained) {
                    earliestTick = item.tick;
                    earliestExplicitDyn = parsed.sustainedValue;
                } else if (parsed.hasPostAttackSustained) {
                    earliestTick = item.tick;
                    earliestExplicitDyn = parsed.postAttackSustained;
                }
            }
        }
        if (hasM1ExplicitDyn) {
            continue;
        }

        int openingBaseline = DEFAULT_BASELINE_VELOCITY;
        bool hasGentleText = false;
        bool hasDolceText = false;
        for (const VerbalTextItem& vt : verbalTexts) {
            if (vt.part != part || vt.tick < m1Start || vt.tick >= m1End) {
                continue;
            }
            if (vt.paddedText.contains(u" dolciss ") || vt.paddedText.contains(u" dolcissimo ")
                || vt.paddedText.contains(u" tranquillo ") || vt.paddedText.contains(u" misterioso ")) {
                hasGentleText = true;
                break;
            }
            if (vt.paddedText.contains(u" dolce ") || vt.paddedText.contains(u" cantabile ")
                || vt.paddedText.contains(u" espress ") || vt.paddedText.contains(u" espressivo ")) {
                hasDolceText = true;
            }
        }

        if (hasGentleText) {
            openingBaseline = 56;
        } else if (hasDolceText) {
            openingBaseline = 62;
        } else if (m1Tempo < 1.15 && earliestExplicitDyn.has_value() && *earliestExplicitDyn <= 56) {
            openingBaseline = 60;
        }

        if (openingBaseline != DEFAULT_BASELINE_VELOCITY) {
            for (const Staff* st : part->staves()) {
                if (!st || !st->isPrimaryStaff()) {
                    continue;
                }
                for (track_idx_t t = st->idx() * VOICES; t < (st->idx() + 1) * VOICES; ++t) {
                    if (t < ntracks) {
                        model->m_trackInitialBaselines[t] = openingBaseline;
                    }
                }
            }
        }
    }

    // Collect Volta restoration points.
    std::vector<VoltaRestorePoint> voltaRestores;
    for (const auto& sp : score->spanner()) {
        const Spanner* s = sp.second;
        if (!s || !s->isVolta() || !s->staff() || !s->staff()->isPrimaryStaff()) {
            continue;
        }
        const Volta* volta = toVolta(s);
        const Measure* startMeasure = volta->startMeasure();
        const Measure* endMeasure = volta->endMeasure();
        if (startMeasure && endMeasure && endMeasure->repeatEnd()) {
            voltaRestores.push_back({
                startMeasure->tick() - Fraction::eps(),
                endMeasure->endTick() - Fraction::eps()
            });
        }
    }
    std::sort(voltaRestores.begin(), voltaRestores.end(),
              [](const VoltaRestorePoint& a, const VoltaRestorePoint& b) {
        return a.targetTick < b.targetTick;
    });

    // 4. Build clean per-track piecewise dynamic/hairpin timelines.
    for (track_idx_t track = 0; track < ntracks; ++track) {
        const Staff* st = score->staff(track / VOICES);
        if (!st || !st->isPrimaryStaff()) {
            continue;
        }

        const int initialBaseline = model->m_trackInitialBaselines[track];
        auto& dynMap = sustainedByTrack[track];
        std::vector<HairpinEvent> hps = std::move(hairpinsByTrack[track]);

        // Sort hairpins by startTick, higher priority first, longer duration first.
        std::sort(hps.begin(), hps.end(), [](const HairpinEvent& a, const HairpinEvent& b) {
            if (a.startTick != b.startTick) {
                return a.startTick < b.startTick;
            }
            if (a.priority != b.priority) {
                return a.priority > b.priority;
            }
            return a.endTick > b.endTick;
        });

        // Deduplicate same-start hairpins and truncate earlier overlapping hairpins.
        std::vector<HairpinEvent> resolvedHps;
        resolvedHps.reserve(hps.size());
        for (const HairpinEvent& hp : hps) {
            if (!resolvedHps.empty() && resolvedHps.back().startTick == hp.startTick) {
                continue;
            }
            if (!resolvedHps.empty() && resolvedHps.back().endTick > hp.startTick) {
                resolvedHps.back().endTick = hp.startTick;
                if (resolvedHps.back().endTick <= resolvedHps.back().startTick) {
                    resolvedHps.pop_back();
                }
            }
            if (hp.endTick > hp.startTick) {
                resolvedHps.push_back(hp);
            }
        }

        // Moderate isolated 1-to-2-measure loud jumps surrounded by quiet contexts.
        if (!dynMap.empty()) {
            struct DynEntry {
                Fraction tick;
                int resolved = DEFAULT_BASELINE_VELOCITY;
            };
            std::vector<DynEntry> entries;
            entries.reserve(dynMap.size());
            int curVel = initialBaseline;
            for (const auto& [tick, ev] : dynMap) {
                const int resolved = resolveSustainedTarget(ev, curVel);
                entries.push_back({ tick, resolved });
                curVel = resolved;
            }

            const int maxExcursionTicks = 10 * Constants::DIVISION;
            const int longCrescTicks = 6 * Constants::DIVISION;
            const int crescSlackTicks = Constants::DIVISION / 4;
            for (size_t k = 0; k < entries.size(); ++k) {
                const int v = entries[k].resolved;
                if (v < 86 || k + 1 >= entries.size()) {
                    continue;
                }
                const int prevVel = (k > 0) ? entries[k - 1].resolved : initialBaseline;
                const int nextVel = entries[k + 1].resolved;
                if (prevVel > 62 || nextVel > 62) {
                    continue;
                }
                if ((entries[k + 1].tick - entries[k].tick).ticks() > maxExcursionTicks) {
                    continue;
                }
                const bool hasLongCresc = std::any_of(
                    resolvedHps.begin(), resolvedHps.end(),
                    [&](const HairpinEvent& hp) {
                    return hp.isCrescendo
                           && hp.endTick <= entries[k].tick
                           && (entries[k].tick - hp.endTick).ticks() <= crescSlackTicks
                           && (hp.endTick - hp.startTick).ticks() >= longCrescTicks;
                });
                if (hasLongCresc) {
                    continue;
                }

                const int contextBase = std::max(prevVel, nextVel);
                const int moderated = std::min(
                    v, std::clamp(contextBase + (v >= 99 ? 24 : 20), 72, (v >= 99 ? 86 : 80)));
                dynMap[entries[k].tick].kind = SustainedEvent::Kind::ABSOLUTE;
                dynMap[entries[k].tick].value = moderated;
                entries[k].resolved = moderated;
            }
        }

        // Split hairpins at any sustained dynamic strictly inside (startTick, endTick).
        std::vector<HairpinEvent> splitHps;
        splitHps.reserve(resolvedHps.size());
        for (const HairpinEvent& hp : resolvedHps) {
            std::vector<Fraction> splitTicks;
            for (auto it = dynMap.upper_bound(hp.startTick); it != dynMap.end() && it->first < hp.endTick; ++it) {
                splitTicks.push_back(it->first);
            }
            if (splitTicks.empty()) {
                splitHps.push_back(hp);
                continue;
            }
            Fraction curStart = hp.startTick;
            for (size_t idx = 0; idx < splitTicks.size(); ++idx) {
                HairpinEvent part = hp;
                part.startTick = curStart;
                part.endTick = splitTicks[idx];
                if (hp.circledTip) {
                    part.circledTip = hp.isCrescendo && (idx == 0);
                }
                if (part.endTick > part.startTick) {
                    splitHps.push_back(part);
                }
                curStart = splitTicks[idx];
            }
            HairpinEvent tail = hp;
            tail.startTick = curStart;
            tail.endTick = hp.endTick;
            if (hp.circledTip) {
                tail.circledTip = !hp.isCrescendo;
            }
            if (tail.endTick > tail.startTick) {
                splitHps.push_back(tail);
            }
        }

        // Precompute endTarget lookup for each split hairpin.
        const staff_idx_t staffIdx = track / VOICES;
        auto findEndTarget = [&](const HairpinEvent& hp, int curVel) -> std::optional<int> {
            auto it = dynMap.lower_bound(hp.endTick);
            if (it == dynMap.end()) {
                return std::nullopt;
            }
            const Fraction maxSlack = Fraction::fromTicks(Constants::DIVISION / 4);
            if (it->first - hp.endTick > maxSlack) {
                return std::nullopt;
            }
            if (it->first > hp.endTick && hasChordOnStaffInRange(score, staffIdx, hp.endTick, it->first)) {
                return std::nullopt;
            }
            return resolveSustainedTarget(it->second, curVel);
        };

        // Merge chronological events: Sustained (order 0), Hairpin (order 1), VoltaRestore (order 2).
        struct ChronoEvent {
            Fraction tick;
            int order = 0;
            SustainedEvent sustained;
            HairpinEvent hairpin;
            size_t hairpinIndex = 0;
            VoltaRestorePoint volta;
        };
        std::vector<ChronoEvent> events;
        events.reserve(dynMap.size() + splitHps.size() + voltaRestores.size());
        for (const auto& [tick, ev] : dynMap) {
            ChronoEvent ce;
            ce.tick = tick;
            ce.order = 0;
            ce.sustained = ev;
            events.push_back(ce);
        }
        for (size_t i = 0; i < splitHps.size(); ++i) {
            ChronoEvent ce;
            ce.tick = splitHps[i].startTick;
            ce.order = 1;
            ce.hairpin = splitHps[i];
            ce.hairpinIndex = i;
            events.push_back(ce);
        }
        for (const VoltaRestorePoint& vr : voltaRestores) {
            ChronoEvent ce;
            ce.tick = vr.targetTick;
            ce.order = 2;
            ce.volta = vr;
            events.push_back(ce);
        }
        std::sort(events.begin(), events.end(), [](const ChronoEvent& a, const ChronoEvent& b) {
            if (a.tick != b.tick) {
                return a.tick < b.tick;
            }
            return a.order < b.order;
        });

        std::vector<TimelineSegment>& segments = model->m_trackTimelines[track];
        int homeVelocity = initialBaseline;
        int currentVelocity = initialBaseline;
        std::vector<bool> pairedSwellDecresc(splitHps.size(), false);

        for (const ChronoEvent& ce : events) {
            if (ce.order == 0) {
                const int resolved = resolveSustainedTarget(ce.sustained, currentVelocity);
                homeVelocity = resolved;
                currentVelocity = resolved;
                segments.push_back({
                    ce.tick,
                    Fraction::max(),
                    resolved,
                    resolved,
                    false,
                    false,
                    ChangeMethod::NORMAL,
                    homeVelocity,
                    currentVelocity
                });
            } else if (ce.order == 2) {
                const auto [restoredHome, restoredCur] = evaluateTimelineState(
                    segments, ce.volta.sourceTick, initialBaseline);
                homeVelocity = restoredHome;
                currentVelocity = restoredCur;
                segments.push_back({
                    ce.tick,
                    Fraction::max(),
                    restoredCur,
                    restoredCur,
                    false,
                    false,
                    ChangeMethod::NORMAL,
                    homeVelocity,
                    currentVelocity
                });
            } else {
                const HairpinEvent& hp = ce.hairpin;
                const bool hasExplicitDynAtStart = (dynMap.find(hp.startTick) != dynMap.end());
                const std::optional<int> endTarget = findEndTarget(hp, currentVelocity);

                int vStart = currentVelocity;
                int vEnd = currentVelocity;

                if (pairedSwellDecresc[ce.hairpinIndex]) {
                    vStart = currentVelocity;
                    vEnd = homeVelocity;
                    currentVelocity = vEnd;
                } else if (hp.circledTip) {
                    if (!hp.isCrescendo) {
                        vStart = currentVelocity;
                        vEnd = HARD_MIN_VELOCITY;
                        currentVelocity = HARD_MIN_VELOCITY;
                    } else {
                        vStart = (currentVelocity > 32 && !hasExplicitDynAtStart) ? HARD_MIN_VELOCITY : currentVelocity;
                        vEnd = endTarget.value_or(std::max(homeVelocity, 56));
                        currentVelocity = vEnd;
                    }
                } else if (endTarget.has_value()) {
                    vStart = currentVelocity;
                    if ((hp.isCrescendo && *endTarget > vStart) || (!hp.isCrescendo && *endTarget < vStart)) {
                        vEnd = *endTarget;
                    } else {
                        const int delta = hp.isCrescendo
                                          ? std::clamp(static_cast<int>(std::lround(0.24 * (108 - vStart))), 8, 14)
                                          : -std::clamp(static_cast<int>(std::lround(0.24 * (vStart - 32))), 6, 12);
                        vEnd = std::clamp(vStart + delta, 34, 108);
                    }
                    currentVelocity = vEnd;
                } else if (hp.isCrescendo && ce.hairpinIndex + 1 < splitHps.size()) {
                    const HairpinEvent& nextHp = splitHps[ce.hairpinIndex + 1];
                    const bool gapOk = nextHp.startTick >= hp.endTick
                                       && (nextHp.startTick - hp.endTick).ticks() <= Constants::DIVISION;
                    auto dynBetween = dynMap.upper_bound(hp.startTick);
                    const bool noDynBetween = (dynBetween == dynMap.end() || dynBetween->first > nextHp.startTick);
                    const bool nextIsUnanchoredDecresc = !nextHp.isCrescendo && !nextHp.circledTip
                                                         && !findEndTarget(nextHp, currentVelocity).has_value();
                    if (gapOk && noDynBetween && nextIsUnanchoredDecresc) {
                        const int swellDelta = std::clamp(
                            static_cast<int>(std::lround(10.0 + 0.08 * (100 - vStart))), 10, 15);
                        vEnd = std::min(106, vStart + swellDelta);
                        currentVelocity = vEnd;
                        pairedSwellDecresc[ce.hairpinIndex + 1] = true;
                    } else {
                        const int rise = std::clamp(
                            static_cast<int>(std::lround(0.24 * (108 - vStart))), 8, 14);
                        vEnd = std::min(106, std::min(homeVelocity + 24, vStart + rise));
                        currentVelocity = vEnd;
                    }
                } else if (hp.isVerbalFade) {
                    vStart = currentVelocity;
                    vEnd = (vStart > 34) ? std::max(34, vStart - 8) : vStart;
                    currentVelocity = vEnd;
                } else if (!hp.isCrescendo) {
                    if (!hasExplicitDynAtStart && currentVelocity <= homeVelocity - 6) {
                        if ((hp.endTick - hp.startTick).ticks() <= 8 * Constants::DIVISION) {
                            vStart = std::min(homeVelocity, currentVelocity + 5);
                            vEnd = std::max(34, std::max(homeVelocity - 14, currentVelocity - 3));
                        } else {
                            vStart = currentVelocity;
                            vEnd = std::max(33, currentVelocity - std::max(3, (currentVelocity - 33) / 2));
                        }
                    } else {
                        vStart = currentVelocity;
                        const int drop = std::clamp(
                            static_cast<int>(std::lround(0.24 * (vStart - 32))), 6, 12);
                        vEnd = std::max(34, std::max(homeVelocity - 16, vStart - drop));
                    }
                    currentVelocity = vEnd;
                } else {
                    vStart = currentVelocity;
                    const int rise = std::clamp(
                        static_cast<int>(std::lround(0.24 * (108 - vStart))), 8, 14);
                    vEnd = std::min(106, std::min(homeVelocity + 24, vStart + rise));
                    currentVelocity = vEnd;
                }

                segments.push_back({
                    hp.startTick,
                    hp.endTick,
                    vStart,
                    vEnd,
                    true,
                    hp.isCrescendo,
                    hp.method,
                    homeVelocity,
                    currentVelocity
                });
            }
        }
    }

    // 5. Collect Slur endpoints and per-track chord sequences for contour.
    std::unordered_set<const ChordRest*> slurStarts;
    std::unordered_set<const ChordRest*> slurEnds;
    for (const auto& sp : score->spanner()) {
        Spanner* s = sp.second;
        if (s && s->isSlur() && s->playSpanner()) {
            slurStarts.insert(s->startCR());
            slurEnds.insert(s->endCR());
        }
    }

    std::vector<std::vector<Chord*> > chordsByTrack(ntracks);
    for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
        for (const Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
            for (track_idx_t t = 0; t < ntracks; ++t) {
                const Staff* st = score->staff(t / VOICES);
                if (!st || !st->isPrimaryStaff()) {
                    continue;
                }
                EngravingItem* el = s->element(t);
                if (el && el->isChord()) {
                    Chord* chord = toChord(el);
                    if (!chord->isGrace() && !chord->notes().empty()) {
                        chordsByTrack[t].push_back(chord);
                    }
                }
            }
        }
    }

    // Precompute 2-to-4-measure phrase arch, phrase-aware pitch contour, and repeated-note motion.
    std::unordered_map<const Chord*, int> contourByChord;
    std::unordered_map<const Chord*, double> rawArchByChord;
    std::unordered_map<const Chord*, int> repeatedBoostByChord;
    for (track_idx_t t = 0; t < ntracks; ++t) {
        const auto& list = chordsByTrack[t];
        const size_t n = list.size();
        if (n == 0) {
            continue;
        }

        // Local 5-chord mean top pitch for each chord.
        std::vector<double> localMean5(n, 0.0);
        for (size_t i = 0; i < n; ++i) {
            const size_t lo = (i >= 2) ? (i - 2) : 0;
            const size_t hi = std::min(n - 1, i + 2);
            double sumPitch = 0.0;
            for (size_t j = lo; j <= hi; ++j) {
                sumPitch += chordTopPitch(list[j]);
            }
            localMean5[i] = sumPitch / static_cast<double>(hi - lo + 1);
        }

        // Identical top-pitch run tracking for repeated-note forward motion.
        size_t runStart = 0;
        for (size_t i = 0; i < n; ++i) {
            const int curPitch = chordTopPitch(list[i]);
            if (i == 0 || curPitch != chordTopPitch(list[i - 1])) {
                runStart = i;
            } else if (i >= 2 && curPitch == chordTopPitch(list[i - 2])) {
                repeatedBoostByChord[list[i]] = static_cast<int>((i - runStart) % 4) - 1;
            }
        }

        // Partition chords into 2-to-4-measure phrases.
        std::vector<std::pair<size_t, size_t> > phrases;
        size_t pStart = 0;
        for (size_t i = 1; i < n; ++i) {
            const int64_t elapsedTicks = (list[i]->tick() - list[pStart]->tick()).ticks();
            if (elapsedTicks < 6 * Constants::DIVISION) {
                continue;
            }
            const int64_t restGap = (list[i]->tick() - (list[i - 1]->tick() + list[i - 1]->actualTicks())).ticks();
            const bool hasRestGap = restGap >= Constants::DIVISION / 2;
            const bool prevLongCadence = list[i - 1]->actualTicks().ticks() >= 2 * Constants::DIVISION;
            const int startMeasureIdx = measureIndexByPtr[list[pStart]->measure()];
            const int curMeasureIdx = measureIndexByPtr[list[i]->measure()];
            const bool reachedFourBars = elapsedTicks >= 16 * Constants::DIVISION
                                         || (list[i]->rtick().ticks() == 0 && (curMeasureIdx - startMeasureIdx) >= 4);
            if (hasRestGap || prevLongCadence || reachedFourBars) {
                phrases.emplace_back(pStart, i - 1);
                pStart = i;
            }
        }
        phrases.emplace_back(pStart, n - 1);

        for (const auto& [ps, pe] : phrases) {
            const size_t count = pe - ps + 1;
            if (count < 4) {
                for (size_t k = ps; k <= pe; ++k) {
                    const int topPitch = chordTopPitch(list[k]);
                    contourByChord[list[k]] = std::clamp(
                        static_cast<int>(std::lround((topPitch - localMean5[k]) * 0.20)), -3, 3);
                    rawArchByChord[list[k]] = 0.0;
                }
                continue;
            }

            const int64_t pSpan = std::max<int64_t>(1, (list[pe]->tick() - list[ps]->tick()).ticks());
            int pMinPitch = std::numeric_limits<int>::max();
            int pMaxPitch = std::numeric_limits<int>::min();
            for (size_t k = ps; k <= pe; ++k) {
                const int tp = chordTopPitch(list[k]);
                pMinPitch = std::min(pMinPitch, tp);
                pMaxPitch = std::max(pMaxPitch, tp);
            }
            const double pMidPitch = 0.5 * (pMinPitch + pMaxPitch);
            const double pHalfRange = std::max(4.0, 0.5 * (pMaxPitch - pMinPitch));

            for (size_t k = ps; k <= pe; ++k) {
                const double u = std::clamp(
                    static_cast<double>((list[k]->tick() - list[ps]->tick()).ticks()) / static_cast<double>(pSpan),
                    0.0, 1.0);
                double archRaw = 0.0;
                if (u <= 0.62) {
                    archRaw = -1.5 + 6.0 * std::sin(HALF_PI * (u / 0.62));
                } else {
                    archRaw = 4.5 - 9.0 * std::pow((u - 0.62) / 0.38, 1.15);
                }
                rawArchByChord[list[k]] = archRaw;

                const int topPitch = chordTopPitch(list[k]);
                const double localContour = (topPitch - localMean5[k]) * 0.20;
                double contourVal = localContour;
                if (pMaxPitch - pMinPitch >= 4) {
                    const double phraseContour = ((topPitch - pMidPitch) / pHalfRange) * 2.2;
                    contourVal = 0.5 * phraseContour + 0.5 * localContour;
                }
                contourByChord[list[k]] = std::clamp(static_cast<int>(std::lround(contourVal)), -3, 3);
            }
        }
    }

    // 6. Analyze per-part, per-measure polyphony, grand-staff balance, and micro-dynamics.
    for (const Part* part : score->parts()) {
        std::vector<const Staff*> primaryStaves;
        for (const Staff* st : part->staves()) {
            if (st && st->isPrimaryStaff()) {
                primaryStaves.push_back(st);
            }
        }
        if (primaryStaves.empty()) {
            continue;
        }

        for (const Measure* m = score->firstMeasure(); m; m = m->nextMeasure()) {
            const int beatTicks = std::max(1, TimeSigFrac(m->timesig()).beatTicks());

            struct StaffMeasureData {
                staff_idx_t staffIdx = 0;
                std::array<std::vector<Chord*>, VOICES> voiceChords;
                std::vector<voice_idx_t> activeVoices;
                std::vector<Chord*> allChords;
                voice_idx_t singingVoice = 0;
                bool hasPolyphony = false;
                bool polySeparationApplies = false;
            };

            std::vector<StaffMeasureData> staffData(primaryStaves.size());
            for (size_t sIdx = 0; sIdx < primaryStaves.size(); ++sIdx) {
                StaffMeasureData& sd = staffData[sIdx];
                sd.staffIdx = primaryStaves[sIdx]->idx();
                for (const Segment* seg = m->first(SegmentType::ChordRest); seg; seg = seg->next(SegmentType::ChordRest)) {
                    for (voice_idx_t v = 0; v < VOICES; ++v) {
                        const track_idx_t t = sd.staffIdx * VOICES + v;
                        EngravingItem* el = seg->element(t);
                        if (el && el->isChord()) {
                            Chord* chord = toChord(el);
                            if (!chord->isGrace() && !chord->notes().empty()) {
                                sd.voiceChords[v].push_back(chord);
                                sd.allChords.push_back(chord);
                            }
                        }
                    }
                }
                for (voice_idx_t v = 0; v < VOICES; ++v) {
                    if (!sd.voiceChords[v].empty()) {
                        sd.activeVoices.push_back(v);
                    }
                }
                if (sd.activeVoices.empty()) {
                    continue;
                }

                sd.singingVoice = sd.activeVoices.front();
                if (sd.activeVoices.size() >= 2) {
                    sd.hasPolyphony = true;
                    int minDyn = 127;
                    int maxDyn = 0;
                    for (voice_idx_t v : sd.activeVoices) {
                        const track_idx_t t = sd.staffIdx * VOICES + v;
                        const int vDyn = evaluateSegments(model->m_trackTimelines[t],
                                                          sd.voiceChords[v].front()->tick(),
                                                          model->m_trackInitialBaselines[t]).vDyn;
                        minDyn = std::min(minDyn, vDyn);
                        maxDyn = std::max(maxDyn, vDyn);
                    }
                    sd.polySeparationApplies = (maxDyn - minDyn < 8);
                    if (sd.polySeparationApplies) {
                        const voice_idx_t upperVoice = sd.activeVoices.front();
                        const double upperMeanDur = chordMeanDuration(sd.voiceChords[upperVoice]);
                        size_t upperNoteCount = 0;
                        for (const Chord* c : sd.voiceChords[upperVoice]) {
                            upperNoteCount += c->notes().size();
                        }
                        if (upperNoteCount >= 6 && upperMeanDur <= static_cast<double>(Constants::DIVISION) / 3.0) {
                            for (size_t i = 1; i < sd.activeVoices.size(); ++i) {
                                const voice_idx_t v = sd.activeVoices[i];
                                if (chordMaxSize(sd.voiceChords[v]) > 1) {
                                    continue;
                                }
                                std::set<int> distinctPitches;
                                size_t noteCount = 0;
                                double totalTicks = 0.0;
                                for (const Chord* c : sd.voiceChords[v]) {
                                    noteCount += c->notes().size();
                                    totalTicks += static_cast<double>(c->actualTicks().ticks());
                                    distinctPitches.insert(chordTopPitch(c));
                                }
                                const double totalBeats = totalTicks / static_cast<double>(Constants::DIVISION);
                                const double meanDur = chordMeanDuration(sd.voiceChords[v]);
                                if (distinctPitches.size() >= 2 && (noteCount >= 2 || totalBeats >= 2.0)
                                    && meanDur >= 2.0 * upperMeanDur) {
                                    sd.singingVoice = v;
                                    break;
                                }
                            }
                        }

                        for (voice_idx_t v : sd.activeVoices) {
                            const bool isSinging = (v == sd.singingVoice);
                            for (Chord* c : sd.voiceChords[v]) {
                                ChordContext& ctx = model->m_chordContexts[c];
                                ctx.isPolySinging = isSinging;
                                ctx.isPolySubordinate = !isSinging;
                                ctx.isMelodyVoice = isSinging;
                            }
                        }
                    } else {
                        for (Chord* c : sd.voiceChords[sd.singingVoice]) {
                            model->m_chordContexts[c].isMelodyVoice = true;
                        }
                    }
                } else {
                    for (Chord* c : sd.voiceChords[sd.singingVoice]) {
                        model->m_chordContexts[c].isMelodyVoice = true;
                    }
                }
            }

            // Grand-staff balance for 2-staff piano parts (including parts carrying an inactive ossia staff).
            bool extraStavesEmpty = true;
            for (size_t sIdx = 2; sIdx < staffData.size(); ++sIdx) {
                if (!staffData[sIdx].activeVoices.empty()) {
                    extraStavesEmpty = false;
                    break;
                }
            }
            if (primaryStaves.size() >= 2 && extraStavesEmpty) {
                const StaffMeasureData& rh = staffData[0];
                const StaffMeasureData& lh = staffData[1];
                const bool rhActive = !rh.activeVoices.empty();
                const bool lhActive = !lh.activeVoices.empty();

                if (!rhActive && lhActive) {
                    for (Chord* c : lh.voiceChords[lh.singingVoice]) {
                        ChordContext& ctx = model->m_chordContexts[c];
                        ctx.grandStaffRole = GrandStaffRole::LH_SOLO;
                        ctx.isMelodyVoice = true;
                    }
                } else if (rhActive && lhActive) {
                    const track_idx_t rhTrack = rh.staffIdx * VOICES + rh.singingVoice;
                    const track_idx_t lhTrack = lh.staffIdx * VOICES + lh.singingVoice;
                    const int rhDyn = evaluateSegments(model->m_trackTimelines[rhTrack],
                                                       rh.voiceChords[rh.singingVoice].front()->tick(),
                                                       model->m_trackInitialBaselines[rhTrack]).vDyn;
                    const int lhDyn = evaluateSegments(model->m_trackTimelines[lhTrack],
                                                       lh.voiceChords[lh.singingVoice].front()->tick(),
                                                       model->m_trackInitialBaselines[lhTrack]).vDyn;

                    if (std::abs(rhDyn - lhDyn) <= 4) {
                        const double rhMeanDur = chordMeanDuration(rh.voiceChords[rh.singingVoice]);
                        const double lhMeanDur = chordMeanDuration(lh.voiceChords[lh.singingVoice]);
                        const int lhMaxSize = chordMaxSize(lh.allChords);
                        const bool lhHasMultiNote = (lhMaxSize >= 2);
                        int rhHigh = 0;
                        for (const Chord* c : rh.allChords) {
                            rhHigh = std::max(rhHigh, chordTopPitch(c));
                        }
                        int lhHigh = 0;
                        for (const Chord* c : lh.allChords) {
                            lhHigh = std::max(lhHigh, chordTopPitch(c));
                        }

                        if (!rh.hasPolyphony && lhMaxSize == 1 && lhMeanDur >= 1.8 * rhMeanDur
                            && isRepetitiveOstinato(rh.allChords)) {
                            for (Chord* c : lh.voiceChords[lh.singingVoice]) {
                                ChordContext& ctx = model->m_chordContexts[c];
                                ctx.grandStaffRole = GrandStaffRole::LH_MELODY;
                                ctx.isMelodyVoice = true;
                            }
                            for (Chord* c : rh.allChords) {
                                ChordContext& ctx = model->m_chordContexts[c];
                                ctx.grandStaffRole = GrandStaffRole::RH_ACCOMP;
                                ctx.isMelodyVoice = false;
                            }
                        } else if (lhHasMultiNote
                                   || (lh.allChords.size() >= rh.allChords.size() && rhHigh > lhHigh)
                                   || rh.hasPolyphony) {
                            for (Chord* c : rh.voiceChords[rh.singingVoice]) {
                                ChordContext& ctx = model->m_chordContexts[c];
                                ctx.grandStaffRole = ctx.isPolySinging
                                                     ? GrandStaffRole::RH_POLY_SINGING
                                                     : GrandStaffRole::RH_MELODY;
                                ctx.isMelodyVoice = true;
                            }
                            for (Chord* c : lh.allChords) {
                                ChordContext& ctx = model->m_chordContexts[c];
                                ctx.isPolySinging = false;
                                ctx.isPolySubordinate = false;
                                ctx.isMelodyVoice = false;
                                ctx.grandStaffRole = GrandStaffRole::LH_ACCOMP;
                                ctx.onBeat = (c->rtick().ticks() % beatTicks) == 0;
                            }
                        } else {
                            for (Chord* c : rh.voiceChords[rh.singingVoice]) {
                                ChordContext& ctx = model->m_chordContexts[c];
                                ctx.grandStaffRole = GrandStaffRole::EQUAL_RH;
                                ctx.isMelodyVoice = true;
                            }
                            for (Chord* c : lh.voiceChords[lh.singingVoice]) {
                                ChordContext& ctx = model->m_chordContexts[c];
                                ctx.grandStaffRole = GrandStaffRole::EQUAL_LH;
                                ctx.isMelodyVoice = false;
                            }
                        }
                    }
                }
            }

            // Compute metric, agogic, contour, repeated-note motion, phrase arch, and slur flags.
            for (const StaffMeasureData& sd : staffData) {
                for (Chord* c : sd.allChords) {
                    ChordContext& ctx = model->m_chordContexts[c];
                    const int metric = computeMetricPulse(m, c);
                    int agogic = 0;
                    if (ctx.isMelodyVoice) {
                        const int dur = c->actualTicks().ticks();
                        if (dur >= 2 * Constants::DIVISION) {
                            agogic = 2;
                        } else if (dur <= Constants::DIVISION / 4) {
                            agogic = -1;
                        }
                    }
                    const auto contourIt = contourByChord.find(c);
                    const int contour = (contourIt != contourByChord.end()) ? contourIt->second : 0;
                    const auto repIt = repeatedBoostByChord.find(c);
                    const int repeatedBoost = (repIt != repeatedBoostByChord.end()) ? repIt->second : 0;
                    const auto archIt = rawArchByChord.find(c);
                    const double rawArch = (archIt != rawArchByChord.end()) ? archIt->second : 0.0;

                    ctx.startsSlur = slurStarts.count(c) > 0;
                    ctx.endsSlur = slurEnds.count(c) > 0;
                    ctx.baseMicroDelta = metric + agogic + contour + repeatedBoost;
                    ctx.phraseArchDelta = static_cast<int>(
                        std::lround(ctx.isMelodyVoice ? rawArch : 0.70 * rawArch));
                }
            }
        }
    }

    return model;
}

bool PianomaniaVelocityModel::measureHasDynamicOrHairpin(track_idx_t track, Fraction tick) const
{
    if (track >= m_trackTimelines.size() || m_measureSpans.empty()) {
        return false;
    }
    auto it = std::upper_bound(m_measureSpans.begin(), m_measureSpans.end(), tick,
                               [](Fraction t, const MeasureSpan& span) {
        return t < span.startTick;
    });
    if (it == m_measureSpans.begin()) {
        return false;
    }
    const MeasureSpan& span = *std::prev(it);
    if (tick >= span.endTick || track >= span.trackHasEvents.size()) {
        return false;
    }
    return span.trackHasEvents[track];
}

Fraction PianomaniaVelocityModel::resolveEvalTick(track_idx_t track, Fraction nonUnwoundTick,
                                                  int measureRepeatTickOffset) const
{
    if (measureRepeatTickOffset == 0) {
        return nonUnwoundTick;
    }
    const Fraction writtenTick = nonUnwoundTick + Fraction::fromTicks(measureRepeatTickOffset);
    if (measureHasDynamicOrHairpin(track, writtenTick)) {
        return writtenTick;
    }
    return nonUnwoundTick;
}

PianomaniaVelocityModel::DynEvaluation PianomaniaVelocityModel::evaluateDynamic(
    track_idx_t track, Fraction tick) const
{
    if (track >= m_trackTimelines.size()) {
        return {};
    }
    const int initialBaseline = (track < m_trackInitialBaselines.size())
                                ? m_trackInitialBaselines[track]
                                : DEFAULT_BASELINE_VELOCITY;
    return evaluateSegments(m_trackTimelines[track], tick, initialBaseline);
}

int PianomaniaVelocityModel::transientDynamicBoost(track_idx_t track, Fraction tick, int vDyn,
                                                   bool& isDoubleSff) const
{
    isDoubleSff = false;
    if (track >= m_transientDynamics.size()) {
        return 0;
    }
    const auto& map = m_transientDynamics[track];
    const auto it = map.find(tick.ticks());
    if (it == map.end()) {
        return 0;
    }
    const TransientDynamic& td = it->second;
    isDoubleSff = td.isDoubleSff;
    if (td.kind == TransientDynamic::Kind::BOOST_FORMULA) {
        return std::max(0, static_cast<int>(std::lround(td.baseBoost - td.slope * std::max(0, vDyn - 50))));
    }
    const int target = std::clamp(std::max(vDyn + td.addAboveDyn, td.minTarget), td.clampLo, td.clampHi);
    return std::max(0, target - vDyn);
}

int PianomaniaVelocityModel::computeArticulationBoost(const Chord* chord, int vDyn, bool& hasStrongOrStandardAccent)
{
    hasStrongOrStandardAccent = false;
    if (!chord) {
        return 0;
    }
    int maxBoost = 0;
    for (const Articulation* a : chord->articulations()) {
        if (!a || !a->playArticulation()) {
            continue;
        }
        int boost = 0;
        const SymId sym = a->symId();
        const String name = a->articulationName();
        switch (sym) {
        case SymId::articMarcatoAbove:
        case SymId::articMarcatoBelow:
        case SymId::articMarcatoStaccatoAbove:
        case SymId::articMarcatoStaccatoBelow:
        case SymId::articMarcatoTenutoAbove:
        case SymId::articMarcatoTenutoBelow:
        case SymId::articAccentStaccatoAbove:
        case SymId::articAccentStaccatoBelow:
        case SymId::articTenutoAccentAbove:
        case SymId::articTenutoAccentBelow:
        case SymId::dynamicSforzato:
        case SymId::dynamicSforzando:
            boost = static_cast<int>(std::lround(14.0 - 0.08 * std::max(0, vDyn - 50)));
            hasStrongOrStandardAccent = true;
            break;
        case SymId::articAccentAbove:
        case SymId::articAccentBelow:
            boost = static_cast<int>(std::lround(10.0 - 0.06 * std::max(0, vDyn - 50)));
            hasStrongOrStandardAccent = true;
            break;
        case SymId::articTenutoAbove:
        case SymId::articTenutoBelow:
        case SymId::articTenutoStaccatoAbove:
        case SymId::articTenutoStaccatoBelow:
            boost = 2;
            break;
        case SymId::articStaccatoAbove:
        case SymId::articStaccatoBelow:
        case SymId::articStaccatissimoAbove:
        case SymId::articStaccatissimoBelow:
        case SymId::articStaccatissimoStrokeAbove:
        case SymId::articStaccatissimoStrokeBelow:
        case SymId::articStaccatissimoWedgeAbove:
        case SymId::articStaccatissimoWedgeBelow:
        case SymId::tremoloDivisiDots2:
        case SymId::tremoloDivisiDots3:
        case SymId::tremoloDivisiDots4:
        case SymId::tremoloDivisiDots6:
            boost = 1;
            break;
        default:
            if (name == u"marcato" || name == u"marcatoStaccato" || name == u"marcatoTenuto"
                || name == u"sforzatoStaccato" || name == u"sforzatoTenuto" || name == u"sforzato") {
                boost = static_cast<int>(std::lround(14.0 - 0.08 * std::max(0, vDyn - 50)));
                hasStrongOrStandardAccent = true;
            } else if (name == u"accent") {
                boost = static_cast<int>(std::lround(10.0 - 0.06 * std::max(0, vDyn - 50)));
                hasStrongOrStandardAccent = true;
            } else if (name == u"tenuto" || name == u"portato") {
                boost = 2;
            } else if (name == u"staccato" || name == u"staccatissimo") {
                boost = 1;
            }
            break;
        }
        maxBoost = std::max(maxBoost, boost);
    }
    return maxBoost;
}

int PianomaniaVelocityModel::computeVoiceDelta(const ChordContext* ctx, int vDyn, int notePitch) const
{
    if (!ctx) {
        return 0;
    }
    int delta = 0;
    if (ctx->isPolySinging) {
        delta += (vDyn < 60) ? 7 : 5;
    } else if (ctx->isPolySubordinate) {
        delta += (vDyn < 60) ? -6 : -5;
    }

    switch (ctx->grandStaffRole) {
    case GrandStaffRole::RH_POLY_SINGING:
        delta += 1;
        break;
    case GrandStaffRole::RH_MELODY:
        delta += 4;
        break;
    case GrandStaffRole::RH_ACCOMP:
        delta += -4;
        break;
    case GrandStaffRole::LH_MELODY:
        delta += 5;
        break;
    case GrandStaffRole::LH_ACCOMP:
        if (ctx->onBeat && notePitch <= 50) {
            delta += -2;
        } else if (ctx->onBeat) {
            delta += -4;
        } else {
            delta += -5;
        }
        break;
    case GrandStaffRole::EQUAL_RH:
        delta += 2;
        break;
    case GrandStaffRole::EQUAL_LH:
        delta += -2;
        break;
    case GrandStaffRole::LH_SOLO:
        delta += 2;
        break;
    case GrandStaffRole::NONE:
        break;
    }
    return delta;
}

int PianomaniaVelocityModel::computeChordDelta(const Chord* chord, const Note* note, bool isMelodyVoice)
{
    if (!chord || !note || chord->notes().size() < 2) {
        return 0;
    }
    const auto& notes = chord->notes();
    const Note* minNote = notes.front();
    const Note* maxNote = notes.front();
    for (const Note* n : notes) {
        if (n->pitch() < minNote->pitch()) {
            minNote = n;
        }
        if (n->pitch() > maxNote->pitch()) {
            maxNote = n;
        }
    }

    if (isMelodyVoice) {
        if (note == maxNote) {
            return (notes.size() >= 3) ? 4 : 3;
        }
        if (note == minNote && notes.size() >= 3) {
            return (note->pitch() <= 48) ? -1 : -2;
        }
        return -4;
    }

    if (note == minNote && note->pitch() <= 50) {
        return 0;
    }
    return -3;
}

int PianomaniaVelocityModel::computeMicroDelta(const ChordContext* ctx, bool inActiveHairpin,
                                               bool inCrescendo, int accentBoost) const
{
    if (!ctx) {
        return 0;
    }
    int slur = 0;
    if (ctx->startsSlur) {
        slur += 1;
    }
    if (ctx->endsSlur && accentBoost == 0 && !inCrescendo) {
        slur -= 2;
    }
    const int arch = inActiveHairpin
                     ? static_cast<int>(std::lround(0.25 * ctx->phraseArchDelta))
                     : ctx->phraseArchDelta;
    return std::clamp(ctx->baseMicroDelta + arch + slur, -8, 8);
}

int PianomaniaVelocityModel::computePrincipalNoteVelocity(const Note* note, const Chord* chord,
                                                          Fraction noteEvalTick, Fraction chordEvalTick) const
{
    const track_idx_t track = note->track();
    const DynEvaluation dyn = evaluateDynamic(track, noteEvalTick);
    bool isDoubleSff = false;
    const int dynBoost = transientDynamicBoost(track, chordEvalTick, dyn.vDyn, isDoubleSff);
    bool hasStrongOrStandardAccent = false;
    const int artBoost = computeArticulationBoost(chord, dyn.vDyn, hasStrongOrStandardAccent);
    const int accentBoost = std::max(dynBoost, artBoost)
                            + static_cast<int>(std::lround(0.25 * std::min(dynBoost, artBoost)));
    const bool hasRealAccent = (dynBoost > 0) || hasStrongOrStandardAccent;

    const auto ctxIt = m_chordContexts.find(chord);
    const ChordContext* ctx = (ctxIt != m_chordContexts.end()) ? &ctxIt->second : nullptr;
    const bool isMelodyVoice = ctx ? ctx->isMelodyVoice : false;

    const int voiceDelta = computeVoiceDelta(ctx, dyn.vDyn, note->pitch());
    const int chordDelta = computeChordDelta(chord, note, isMelodyVoice);
    const int microDelta = computeMicroDelta(
        ctx, dyn.inActiveHairpin, dyn.inActiveHairpin && dyn.isCrescendo, hasRealAccent ? accentBoost : 0);

    int raw = dyn.vDyn + voiceDelta + chordDelta + microDelta + accentBoost;

    if (hasRealAccent && dyn.vDyn <= 76) {
        raw = std::min(raw, dyn.vDyn + (isDoubleSff ? 30 : 26));
    }

    const auto [bandLo, bandHi] = touchBandBounds(dyn.vDyn);
    const bool crossesLo = dyn.inActiveHairpin && (dyn.vDyn <= bandLo + 2)
                           && (std::min(dyn.hairpinStart, dyn.hairpinEnd) < bandLo
                               && std::max(dyn.hairpinStart, dyn.hairpinEnd) >= bandLo);
    const bool crossesHi = dyn.inActiveHairpin && (dyn.vDyn >= bandHi - 2)
                           && (std::min(dyn.hairpinStart, dyn.hairpinEnd) <= bandHi
                               && std::max(dyn.hairpinStart, dyn.hairpinEnd) > bandHi);

    const int maxCap = (dyn.vDyn >= 109 && hasRealAccent) ? 118 : 116;
    const int floor = (dyn.vDyn >= BAND1_MIN_VELOCITY) ? BAND1_MIN_VELOCITY : HARD_MIN_VELOCITY;

    if (raw > 106 && (hasRealAccent || crossesLo || crossesHi || dyn.vDyn <= 106)) {
        raw = 106 + static_cast<int>(std::lround(0.42 * (raw - 106)));
    }

    if (!hasRealAccent && !crossesLo && !crossesHi) {
        const bool isSubordinateNote = !isMelodyVoice
                                       || (chord && chord->notes().size() >= 2 && note->pitch() < chordTopPitch(chord));
        int lo = HARD_MIN_VELOCITY;
        int hi = bandHi;
        if (isSubordinateNote) {
            lo = std::max(dyn.vDyn >= 34 ? 32 : HARD_MIN_VELOCITY, dyn.vDyn - 16);
            hi = std::max(lo, std::min(bandHi - 1, (dyn.vDyn >= 85) ? (dyn.vDyn - 2) : dyn.vDyn));
        } else {
            if (dyn.vDyn <= 30) {
                lo = HARD_MIN_VELOCITY;
                hi = 30;
            } else if (dyn.vDyn <= 60) {
                lo = 34;
                hi = (dyn.vDyn <= 58) ? 59 : 60;
            } else if (dyn.vDyn <= 85) {
                lo = (dyn.vDyn >= 63) ? 61 : 58;
                hi = (dyn.vDyn <= 82) ? 89 : 90;
            } else if (dyn.vDyn <= 106) {
                lo = 84;
                hi = (dyn.vDyn <= 90) ? 98 : 109;
            } else if (dyn.vDyn <= 110) {
                lo = 91;
                hi = 110;
            } else {
                lo = 111;
                hi = 116;
            }
        }
        raw = std::clamp(raw, lo, hi);
    }

    return std::clamp(raw, floor, maxCap);
}

int PianomaniaVelocityModel::noteVelocity(const Note* note, Fraction nonUnwoundTick,
                                          bool isGeneratedOrnamentSubNote, int eventIndex,
                                          int measureRepeatTickOffset) const
{
    if (!note || !note->chord()) {
        return DEFAULT_BASELINE_VELOCITY;
    }

    const Chord* sourceChord = note->chord();
    if (sourceChord->isGrace()) {
        const EngravingObject* parentObj = sourceChord->explicitParent();
        const Chord* parentChord = (parentObj && parentObj->isChord()) ? toChord(parentObj) : nullptr;
        if (!parentChord || parentChord->notes().empty()) {
            const Fraction evalTick = resolveEvalTick(note->track(), nonUnwoundTick, measureRepeatTickOffset);
            return evaluateDynamic(note->track(), evalTick).vDyn;
        }

        const Fraction parentEvalTick = resolveEvalTick(parentChord->track(), parentChord->tick(), measureRepeatTickOffset);
        const DynEvaluation parentDyn = evaluateDynamic(parentChord->track(), parentEvalTick);

        bool graceHasStrongAccent = false;
        const int graceArtBoost = computeArticulationBoost(sourceChord, parentDyn.vDyn, graceHasStrongAccent);
        if (graceHasStrongAccent) {
            const auto ctxIt = m_chordContexts.find(parentChord);
            const ChordContext* ctx = (ctxIt != m_chordContexts.end()) ? &ctxIt->second : nullptr;
            const bool isMelodyVoice = ctx ? ctx->isMelodyVoice : false;
            const int voiceDelta = computeVoiceDelta(ctx, parentDyn.vDyn, note->pitch());
            const int chordDelta = computeChordDelta(sourceChord, note, isMelodyVoice);
            const int microDelta = computeMicroDelta(
                ctx, parentDyn.inActiveHairpin, parentDyn.inActiveHairpin && parentDyn.isCrescendo, graceArtBoost);
            int raw = parentDyn.vDyn + voiceDelta + chordDelta + microDelta + graceArtBoost;
            if (parentDyn.vDyn <= 76) {
                raw = std::min(raw, parentDyn.vDyn + 26);
            }
            if (raw > 106) {
                raw = 106 + static_cast<int>(std::lround(0.42 * (raw - 106)));
            }
            const int floor = (parentDyn.vDyn >= BAND1_MIN_VELOCITY) ? BAND1_MIN_VELOCITY : HARD_MIN_VELOCITY;
            const int maxCap = (parentDyn.vDyn >= 109) ? 118 : 116;
            return std::clamp(raw, floor, maxCap);
        }

        const Note* principalNote = parentChord->notes().front();
        int bestDist = std::numeric_limits<int>::max();
        for (const Note* pn : parentChord->notes()) {
            const int dist = std::abs(pn->pitch() - note->pitch());
            if (dist < bestDist || (dist == bestDist && pn->pitch() > principalNote->pitch())) {
                bestDist = dist;
                principalNote = pn;
            }
        }

        const int vPrincipal = computePrincipalNoteVelocity(principalNote, parentChord, parentEvalTick, parentEvalTick);
        const bool isShort = sourceChord->isGraceAfter()
                             || CompatMidiRendererInternal::graceNotesBeforeAreShort(parentChord);
        if (isShort) {
            const auto& group = sourceChord->isGraceAfter()
                                ? parentChord->graceNotesAfter()
                                : parentChord->graceNotesBefore();
            int idx = 0;
            for (size_t i = 0; i < group.size(); ++i) {
                if (group[i] == sourceChord) {
                    idx = static_cast<int>(i);
                    break;
                }
            }
            const int step = (group.size() > 1) ? std::min(idx, 3) : 0;
            const int floor = (parentDyn.vDyn >= BAND1_MIN_VELOCITY) ? BAND1_MIN_VELOCITY : HARD_MIN_VELOCITY;
            return std::clamp(vPrincipal - 5 + step, floor, 112);
        }

        const int appoggCap = (parentDyn.vDyn <= 60) ? 60 : ((parentDyn.vDyn <= 85) ? 90 : 114);
        return std::clamp(vPrincipal + 3, 32, appoggCap);
    }

    if (isGeneratedOrnamentSubNote) {
        const Fraction evalTick = resolveEvalTick(note->track(), nonUnwoundTick, measureRepeatTickOffset);
        const DynEvaluation dyn = evaluateDynamic(note->track(), evalTick);
        const auto ctxIt = m_chordContexts.find(sourceChord);
        const ChordContext* ctx = (ctxIt != m_chordContexts.end()) ? &ctxIt->second : nullptr;
        const int voiceDelta = computeVoiceDelta(ctx, dyn.vDyn, note->pitch());
        const int ornFloor = std::max(HARD_MIN_VELOCITY,
                                      (dyn.vDyn >= BAND1_MIN_VELOCITY ? BAND1_MIN_VELOCITY : HARD_MIN_VELOCITY));
        const int vOrn = dyn.vDyn + voiceDelta - ((eventIndex % 2 == 0) ? 5 : 7);
        return std::clamp(vOrn, ornFloor, 108);
    }

    const Fraction evalTick = resolveEvalTick(note->track(), nonUnwoundTick, measureRepeatTickOffset);
    const Fraction chordEvalTick = resolveEvalTick(sourceChord->track(), sourceChord->tick(), measureRepeatTickOffset);
    return computePrincipalNoteVelocity(note, sourceChord, evalTick, chordEvalTick);
}
} // namespace mu::engraving
