/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited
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
#include "pianomaniaexport.h"
#include "pianomaniacompatibility.generated.h"
#include "notationcompatibility.h"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>

#include <QFile>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "engraving/dom/chord.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/fret.h"
#include "engraving/dom/harmony.h"
#include "engraving/dom/instrument.h"
#include "engraving/dom/ornament.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/select.h"
#include "engraving/dom/tie.h"
#include "engraving/editing/editpart.h"
#include "engraving/rw/xmlreader.h"
#include "engraving/pm/pmlayout.h"
#include "engraving/pm/pmstyle.h"
#include "engraving/dom/engravingitem.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/part.h"
#include "engraving/dom/repeatlist.h"
#include "engraving/dom/score.h"
#include "engraving/dom/staff.h"
#include "engraving/dom/spanner.h"
#include "engraving/dom/volta.h"
#include "importexport/mei/pmmeiexport.h"
#include "importexport/midi/internal/midiexport/exportmidi.h"
#include "importexport/midi/internal/midishared/midifile.h"
#include "types/ret.h"

#include "log.h"

using namespace mu::project::pianomania;

void mu::project::pianomania::prepareComposerScore(mu::engraving::MasterScore* score)
{
    using namespace mu::engraving;
    pm::stripHeaderFramesAndFooters(score);
    pm::applyPianomaniaStyle(score);
    if (score->nstaves() == 1) {
        Staff* top = score->staff(0);
        KeyList keys = score->keyList();
        Staff* bass = Factory::createStaff(top->part());
        bass->setDefaultClefType(ClefTypeList(ClefType::F));
        score->undoInsertStaff(bass, 1, true);
        score->adjustKeySigs(1, 2, keys);
        top->setBracketType(0, BracketType::BRACE);
        top->setBracketSpan(0, 2);
        top->setBarLineSpan(1);
    } else if (score->nstaves() == 2 && score->staff(0)->bracketType(0) == BracketType::NO_BRACKET) {
        Staff* top = score->staff(0);
        top->setBracketType(0, BracketType::BRACE);
        top->setBracketSpan(0, 2);
        top->setBarLineSpan(1);
    }
    score->setUpTempoMap();
    score->setPlaylistDirty();
    pm::applyPianomaniaAutoLayout(score);
}

namespace {
struct MeasureRange {
    int startIndex = 0;
    int endIndex = 0;
};

constexpr int MIN_GAMEPLAY_STAFF = 1;
constexpr int MAX_GAMEPLAY_STAFF = 2;

bool isVisibleScoreNote(const mu::engraving::Note* note)
{
    const mu::engraving::Staff* staff = note ? note->staff() : nullptr;
    const mu::engraving::Part* part = staff ? staff->part() : nullptr;
    return note && note->visible() && staff && staff->show() && part && part->show();
}

ExportProblem::PartRef partRef(const mu::engraving::Part* part)
{
    return { part->id().toStdString(), part->partName().toStdString(), !part->show() };
}

bool isKeyboardPart(const mu::engraving::Part* part)
{
    const mu::engraving::String family = part->instrument()->family();
    return family == u"keyboards" || family == u"organs";
}

size_t shownStaffCount(const mu::engraving::Part* part)
{
    if (!part->show()) {
        return 0;
    }
    return static_cast<size_t>(std::count_if(part->staves().begin(), part->staves().end(),
                                             [](const mu::engraving::Staff* staff) { return staff && staff->show(); }));
}

// The parts Composer keeps when it removes the others: the first shown keyboard
// part, or the first two when each holds one hand on one staff.
std::vector<const mu::engraving::Part*> pianoParts(const std::vector<const mu::engraving::Part*>& shown)
{
    std::vector<const mu::engraving::Part*> keyboards;
    std::copy_if(shown.begin(), shown.end(), std::back_inserter(keyboards), isKeyboardPart);
    if (keyboards.empty()) {
        return { shown.front() };
    }
    if (keyboards.size() >= 2 && keyboards[0]->nstaves() == 1 && keyboards[1]->nstaves() == 1) {
        return { keyboards[0], keyboards[1] };
    }
    return { keyboards.front() };
}

double averagePitch(const mu::engraving::Score* score, const mu::engraving::Staff* staff)
{
    double total = 0;
    int count = 0;
    const mu::engraving::track_idx_t firstTrack = staff->idx() * mu::engraving::VOICES;
    for (const mu::engraving::Segment* segment = score->firstSegment(mu::engraving::SegmentType::ChordRest);
         segment; segment = segment->next1(mu::engraving::SegmentType::ChordRest)) {
        for (mu::engraving::track_idx_t track = firstTrack; track < firstTrack + mu::engraving::VOICES; ++track) {
            const mu::engraving::EngravingItem* item = segment->element(track);
            if (!item || !item->isChord()) {
                continue;
            }
            for (const mu::engraving::Note* note : mu::engraving::toChord(item)->notes()) {
                total += note->pitch();
                ++count;
            }
        }
    }
    return count ? total / count : 0;
}

// The export plays one shown part with one or two shown staves, numbered 1 and 2.
std::optional<ExportProblem> scoreShapeProblem(const mu::engraving::Score* score)
{
    if (!score) {
        ExportProblem problem;
        problem.reason = "Coordinated Pianomania export requires a score";
        return problem;
    }

    std::vector<const mu::engraving::Part*> shown;
    int visibleStaffCount = 0;
    std::vector<int> visibleStaffIdentities;
    for (const mu::engraving::Part* part : score->parts()) {
        const size_t staves = part ? shownStaffCount(part) : 0;
        if (staves == 0) {
            continue;
        }
        shown.push_back(part);
        for (const mu::engraving::Staff* staff : part->staves()) {
            if (staff && staff->show()) {
                ++visibleStaffCount;
                visibleStaffIdentities.push_back(static_cast<int>(staff->idx()) + 1);
            }
        }
    }

    if (shown.empty()) {
        ExportProblem problem;
        problem.kind = ExportProblem::Kind::NoNotes;
        problem.reason = "Coordinated Pianomania export requires exactly one visible score part; found 0";
        return problem;
    }

    const bool identitiesSupported = std::all_of(visibleStaffIdentities.begin(), visibleStaffIdentities.end(), [](int identity) {
        return identity >= MIN_GAMEPLAY_STAFF && identity <= MAX_GAMEPLAY_STAFF;
    });
    if (shown.size() == 1 && visibleStaffCount <= MAX_GAMEPLAY_STAFF && identitiesSupported) {
        return std::nullopt;
    }

    const std::vector<const mu::engraving::Part*> keep = pianoParts(shown);
    std::vector<const mu::engraving::Part*> others;
    for (const mu::engraving::Part* part : score->parts()) {
        if (std::find(keep.begin(), keep.end(), part) == keep.end()) {
            others.push_back(part);
        }
    }
    // A hidden part below the piano is harmless; one above it moves the piano's staff numbers.
    const mu::engraving::staff_idx_t pianoTop = keep.front()->staff(0)->idx();
    const bool partAbovePiano = std::any_of(others.begin(), others.end(), [pianoTop](const mu::engraving::Part* part) {
        return part->nstaves() > 0 && part->staff(0)->idx() < pianoTop;
    });
    const bool blockingOthers = shown.size() > keep.size() || partAbovePiano;

    ExportProblem problem;
    if (shown.size() > 1) {
        problem.reason = "Coordinated Pianomania export requires exactly one visible score part; found "
                         + std::to_string(shown.size());
    } else if (visibleStaffCount > MAX_GAMEPLAY_STAFF) {
        problem.reason = "Coordinated Pianomania export requires one or two visible score staves; found "
                         + std::to_string(visibleStaffCount);
    } else {
        const auto unsupported = std::find_if(visibleStaffIdentities.begin(), visibleStaffIdentities.end(), [](int identity) {
            return identity < MIN_GAMEPLAY_STAFF || identity > MAX_GAMEPLAY_STAFF;
        });
        problem.reason = "Coordinated Pianomania export visible staff identity is outside the supported set {1,2}: staff="
                         + std::to_string(*unsupported);
    }

    if (blockingOthers && !others.empty()) {
        problem.kind = ExportProblem::Kind::OtherInstruments;
        for (const mu::engraving::Part* part : others) {
            problem.parts.push_back(partRef(part));
        }
        for (const mu::engraving::Part* part : keep) {
            problem.keep.push_back(partRef(part));
        }
        return problem;
    }
    if (keep.size() == 2) {
        const bool lowerFirst = averagePitch(score, keep[0]->staff(0)) < averagePitch(score, keep[1]->staff(0));
        problem.kind = ExportProblem::Kind::HandParts;
        problem.parts = { partRef(keep[lowerFirst ? 1 : 0]), partRef(keep[lowerFirst ? 0 : 1]) };
        return problem;
    }
    if (shown.size() == 1 && visibleStaffCount > MAX_GAMEPLAY_STAFF) {
        problem.kind = ExportProblem::Kind::ExtraStaves;
        problem.parts = { partRef(shown.front()) };
        problem.staffCount = visibleStaffCount;
        return problem;
    }
    problem.kind = ExportProblem::Kind::Unsupported;
    return problem;
}

// The coordinated MEI exposes visible written notes only. During its paired
// MIDI render, visible notation is therefore authoritative: legacy invisible
// playback-realization voices are muted and explicitly disabled visible notes
// are rendered by current MuseScore ornament/arpeggio/grace behavior. Chord
// symbols are muted too: their sound has no written note in the MEI, and the
// game doesn't show them. Restore the authored flags before returning so export
// never mutates the source score.
class ScopedCanonicalNotePlayback
{
public:
    explicit ScopedCanonicalNotePlayback(mu::engraving::Score* score)
    {
        if (!score) {
            return;
        }
        // Score::scanElements skips staves that are not shown, so hidden parts
        // would keep their authored playback and leak into the MIDI timeline.
        // Canonical playback authority covers every written note, visible or not.
        std::vector<mu::engraving::Note*> notes;
        auto collectChord = [&notes](const mu::engraving::Chord* chord) {
            if (!chord) {
                return;
            }
            for (mu::engraving::Note* note : chord->notes()) {
                notes.push_back(note);
            }
        };
        for (const mu::engraving::Segment* segment = score->firstSegment(mu::engraving::SegmentType::ChordRest);
             segment; segment = segment->next1(mu::engraving::SegmentType::ChordRest)) {
            for (mu::engraving::EngravingItem* item : segment->elist()) {
                if (!item || !item->isChord()) {
                    continue;
                }
                const mu::engraving::Chord* chord = mu::engraving::toChord(item);
                for (const mu::engraving::Chord* grace : chord->graceNotes()) {
                    collectChord(grace);
                }
                collectChord(chord);
            }
        }
        for (mu::engraving::Note* note : notes) {
            const bool shouldPlay = isVisibleScoreNote(note);
            if (note->play() == shouldPlay) {
                continue;
            }
            m_changedNotes.push_back({ note, note->play() });
            note->setPlay(shouldPlay);
        }
        for (const mu::engraving::Segment* segment = score->firstSegment(mu::engraving::SegmentType::ChordRest);
             segment; segment = segment->next1(mu::engraving::SegmentType::ChordRest)) {
            for (mu::engraving::EngravingItem* annotation : segment->annotations()) {
                mu::engraving::Harmony* harmony = nullptr;
                if (annotation && annotation->isHarmony()) {
                    harmony = mu::engraving::toHarmony(annotation);
                } else if (annotation && annotation->isFretDiagram()) {
                    harmony = mu::engraving::toFretDiagram(annotation)->harmony();
                }
                if (harmony && harmony->play()) {
                    m_mutedChordSymbols.push_back(harmony);
                    harmony->setProperty(mu::engraving::Pid::PLAY, false);
                }
            }
        }
    }

    ~ScopedCanonicalNotePlayback()
    {
        for (const auto& [note, play] : m_changedNotes) {
            note->setPlay(play);
        }
        for (mu::engraving::Harmony* harmony : m_mutedChordSymbols) {
            harmony->setProperty(mu::engraving::Pid::PLAY, true);
        }
    }

private:
    std::vector<std::pair<mu::engraving::Note*, bool> > m_changedNotes;
    std::vector<mu::engraving::Harmony*> m_mutedChordSymbols;
};

void mergeMeasureRanges(std::vector<MeasureRange>& ranges)
{
    if (ranges.empty()) {
        return;
    }

    std::sort(ranges.begin(), ranges.end(), [](const MeasureRange& a, const MeasureRange& b) {
        return a.startIndex < b.startIndex;
    });

    std::vector<MeasureRange> merged;
    merged.reserve(ranges.size());

    for (const auto& range : ranges) {
        if (merged.empty() || range.startIndex > merged.back().endIndex + 1) {
            merged.push_back(range);
        } else {
            merged.back().endIndex = std::max(merged.back().endIndex, range.endIndex);
        }
    }

    ranges.swap(merged);
}

void removeNonFinalEndings(mu::engraving::MasterScore* score, int finalEndingNumber)
{
    if (!score || finalEndingNumber <= 0) {
        return;
    }

    std::vector<mu::engraving::Measure*> measures;
    for (auto* measure = score->firstMeasure(); measure; measure = measure->nextMeasure()) {
        measures.push_back(measure);
    }

    std::unordered_map<mu::engraving::Measure*, int> measureIndex;
    measureIndex.reserve(measures.size());
    for (size_t i = 0; i < measures.size(); ++i) {
        measureIndex.emplace(measures[i], static_cast<int>(i));
    }

    std::vector<MeasureRange> rangesToRemove;
    std::vector<mu::engraving::Volta*> voltasToRemove;

    for (const auto& entry : score->spannerMap().map()) {
        auto* spanner = entry.second;
        if (!spanner || !spanner->isVolta() || !spanner->playSpanner()) {
            continue;
        }

        auto* volta = mu::engraving::toVolta(spanner);
        if (!volta->hasEnding(finalEndingNumber)) {
            mu::engraving::Measure* startMeasure = volta->startMeasure();
            mu::engraving::Measure* endMeasure = volta->endMeasure();
            if (!startMeasure) {
                startMeasure = volta->findStartMeasure();
            }
            if (!endMeasure) {
                endMeasure = volta->findEndMeasure();
            }

            auto startIt = measureIndex.find(startMeasure);
            auto endIt = measureIndex.find(endMeasure);
            if (startIt != measureIndex.end() && endIt != measureIndex.end()) {
                int startIndex = startIt->second;
                int endIndex = endIt->second;
                if (startIndex > endIndex) {
                    std::swap(startIndex, endIndex);
                }
                rangesToRemove.push_back({ startIndex, endIndex });
            }

            voltasToRemove.push_back(volta);
        }
    }

    for (auto* volta : voltasToRemove) {
        score->removeSpanner(volta);
    }

    if (rangesToRemove.empty()) {
        return;
    }

    mergeMeasureRanges(rangesToRemove);

    for (auto it = rangesToRemove.rbegin(); it != rangesToRemove.rend(); ++it) {
        int startIndex = it->startIndex;
        int endIndex = it->endIndex;
        if (startIndex < 0 || endIndex < 0
            || startIndex >= static_cast<int>(measures.size())
            || endIndex >= static_cast<int>(measures.size())) {
            continue;
        }

        score->deleteMeasures(measures[startIndex], measures[endIndex]);
    }
}

// Leaves jumps and their markers as the only instructions that send playback
// somewhere else: no measure starts or ends a repeat, and no volta chooses a
// pass. Unwinding the result plays each section once and still takes a D.C. or
// D.S., so a piece printed as opening, middle and "D.C. al Fine" ends on its
// opening. Call after removeNonFinalEndings: a volta left then is a final ending.
void removeRepeatSigns(mu::engraving::MasterScore* score)
{
    if (!score) {
        return;
    }
    for (mu::engraving::Measure* measure = score->firstMeasure(); measure; measure = measure->nextMeasure()) {
        measure->setRepeatStart(false);
        measure->setRepeatEnd(false);
    }
    std::vector<mu::engraving::Spanner*> voltas;
    for (const auto& entry : score->spannerMap().map()) {
        if (entry.second && entry.second->isVolta()) {
            voltas.push_back(entry.second);
        }
    }
    for (mu::engraving::Spanner* volta : voltas) {
        score->removeSpanner(volta);
    }
    score->setPlaylistDirty();
}

bool hasJump(const mu::engraving::Score* score)
{
    for (const mu::engraving::Measure* measure = score->firstMeasure(); measure; measure = measure->nextMeasure()) {
        for (const mu::engraving::EngravingItem* item : measure->el()) {
            if (item->isJump() && (!item->systemFlag() || item->isTopSystemObject())) {
                return true;
            }
        }
    }
    return false;
}

std::string midiKindName(MidiExportedFile::Kind kind)
{
    switch (kind) {
    case MidiExportedFile::Kind::Base:
        return "base";
    case MidiExportedFile::Kind::Repeats:
        return "repeats";
    }
    return {};
}

std::string manifestFileName(const muse::io::path_t& path)
{
    return QFileInfo(path.toQString()).fileName().toStdString();
}

std::string stableXmlId(const mu::engraving::EngravingItem* item)
{
    if (!item) {
        return {};
    }
    const mu::engraving::EID eid = item->eid();
    if (!eid.isValid()) {
        return {};
    }
    muse::String encoded = muse::String::fromStdString(eid.toStdString());
    return "mscore-" + encoded.replace('/', '.').replace('+', '-').toStdString();
}

bool isIdentityTokenCharacter(char value)
{
    return std::isalnum(static_cast<unsigned char>(value)) || value == '.' || value == '_' || value == '-';
}

bool isMuseScoreIdentity(const std::string& value)
{
    static const std::regex pattern(R"(^mscore-[A-Za-z0-9._-]+$)");
    return std::regex_match(value, pattern);
}

std::string publicIdentity(size_t ordinal)
{
    std::ostringstream stream;
    stream << "pm-score-" << std::setw(6) << std::setfill('0') << ordinal;
    return stream.str();
}

std::string replaceIdentityTokens(const std::string& value,
                                  const std::map<std::string, std::string>& replacements)
{
    std::string result;
    result.reserve(value.size());
    size_t cursor = 0;
    while (cursor < value.size()) {
        const size_t start = value.find("mscore-", cursor);
        if (start == std::string::npos) {
            result.append(value, cursor, std::string::npos);
            break;
        }
        result.append(value, cursor, start - cursor);
        size_t end = start + 7;
        while (end < value.size() && isIdentityTokenCharacter(value[end])) {
            ++end;
        }
        const std::string token = value.substr(start, end - start);
        const auto replacement = replacements.find(token);
        result += replacement == replacements.end() ? token : replacement->second;
        cursor = end;
    }
    return result;
}

bool containsMuseScoreIdentity(const std::string& value)
{
    size_t cursor = 0;
    while ((cursor = value.find("mscore-", cursor)) != std::string::npos) {
        size_t end = cursor + 7;
        while (end < value.size() && isIdentityTokenCharacter(value[end])) {
            ++end;
        }
        if (isMuseScoreIdentity(value.substr(cursor, end - cursor))) {
            return true;
        }
        cursor = end;
    }
    return false;
}

bool containsMuseScoreMeiIdentity(const std::string& value)
{
    static const std::regex declarationPattern(R"(xml:id="mscore-[A-Za-z0-9._-]+")");
    static const std::regex referencePattern(R"(#mscore-[A-Za-z0-9._-]+)");
    static const std::regex pianomaniaReferencePattern(
        R"((?:pm:covered-id|pm:covered-ids|pm:coveredUuids|pm:terminal-ids|pm:post-terminal-ids|pm:piano-symbol-owner)="[^"]*mscore-[^"]*")");
    return std::regex_search(value, declarationPattern)
           || std::regex_search(value, referencePattern)
           || std::regex_search(value, pianomaniaReferencePattern);
}

std::string xmlAttribute(const std::string& tag, const std::string& name)
{
    const std::regex pattern(name + R"REGEX(="([^"]*)")REGEX");
    std::smatch match;
    return std::regex_search(tag, match, pattern) ? match[1].str() : std::string {};
}

// A gradual tempo change (rit., rall., accel.) plays through the MIDI tempo map.
// Its MEI directive only shows the marking, so it owns no musical identity.
bool isGradualTempoChangeText(const std::string& tag)
{
    return tag.rfind("<dir", 0) == 0
           && xmlAttribute(tag, "type").rfind("mscore-gradual-tempo-change", 0) == 0;
}

bool isDerivedPianoVisual(const std::string& tag)
{
    const bool genericSymbol = tag.rfind("<ornam", 0) == 0
                               && xmlAttribute(tag, "pm:piano-symbol-kind") == "symbol";
    const bool spannerText = tag.rfind("<dir", 0) == 0
                             && xmlAttribute(tag, "type") == "pm-piano-spanner-text";
    return genericSymbol || spannerText || isGradualTempoChangeText(tag);
}

std::string derivedPianoVisualIdentity(const std::string& ownerPublic,
                                       const std::string& sourceIdentity,
                                       const std::string& sourceOwner,
                                       const std::string& role,
                                       const std::string& kind,
                                       size_t ownerOrdinal)
{
    std::string suffix;
    if (!sourceOwner.empty() && sourceIdentity.rfind(sourceOwner + "-", 0) == 0) {
        suffix = sourceIdentity.substr(sourceOwner.size() + 1);
    } else {
        suffix = (role.empty() ? kind : role) + "-" + std::to_string(ownerOrdinal);
    }
    return "pm-symbol-" + ownerPublic + "-" + suffix;
}

bool canonicalizePublicIdentityGraph(std::string& meiData, PianomaniaExportResult& result,
                                    QHash<QString, QString>* sourceToCanonical)
{
    static const std::regex declarationPattern(R"REGEX(<[^>]*\bxml:id="(mscore-[A-Za-z0-9._-]+)"[^>]*>)REGEX");
    static const std::regex publicDeclarationPattern(R"REGEX(xml:id="(pm-(?:score|symbol)-[A-Za-z0-9._-]+)")REGEX");
    static const std::regex referencePattern(R"(#(mscore-[A-Za-z0-9._-]+))");
    static const std::regex pianomaniaReferencePattern(
        R"REGEX((?:pm:covered-id|pm:covered-ids|pm:coveredUuids|pm:terminal-ids|pm:post-terminal-ids|pm:piano-symbol-owner)="([^"]*)")REGEX");

    struct Declaration {
        std::string identity;
        std::string tag;
        bool derived = false;
    };

    std::map<std::string, std::string> replacements;
    std::set<std::string> generated;
    std::set<std::string> primaryIdentities;
    std::set<std::string> declaredSourceIdentities;
    std::vector<Declaration> declarations;
    size_t ordinal = 0;
    for (std::sregex_iterator it(meiData.begin(), meiData.end(), declarationPattern), end; it != end; ++it) {
        const std::string tag = (*it)[0].str();
        const std::string identity = (*it)[1].str();
        if (!declaredSourceIdentities.insert(identity).second) {
            LOGE() << "Coordinated Pianomania MEI contains duplicate score identities";
            return false;
        }
        declarations.push_back({identity, tag, isDerivedPianoVisual(tag)});
    }
    for (const Declaration& declaration : declarations) {
        if (declaration.derived) {
            continue;
        }
        const std::string replacement = publicIdentity(++ordinal);
        if (!replacements.emplace(declaration.identity, replacement).second || !generated.insert(replacement).second) {
            LOGE() << "Coordinated Pianomania MEI contains duplicate score identities";
            return false;
        }
        primaryIdentities.insert(declaration.identity);
    }
    if (replacements.empty()) {
        LOGE() << "Coordinated Pianomania MEI contains no MuseScore identity declarations";
        return false;
    }
    std::set<std::string> existingPublic;
    for (std::sregex_iterator it(meiData.begin(), meiData.end(), publicDeclarationPattern), end; it != end; ++it) {
        const std::string identity = (*it)[1].str();
        if (!existingPublic.insert(identity).second || generated.count(identity)) {
            LOGE() << "Coordinated Pianomania public score identity collides";
            return false;
        }
    }
    // Single-note chords have no public MEI chord element. Keep their
    // manifest identities after the identities declared by the canonical MEI.
    for (const CanonicalEvent& event : result.canonicalEvents) {
        if (isMuseScoreIdentity(event.chordId) && !replacements.count(event.chordId)) {
            const std::string replacement = publicIdentity(++ordinal);
            if (!replacements.emplace(event.chordId, replacement).second
                || !generated.insert(replacement).second || existingPublic.count(replacement)) {
                LOGE() << "Coordinated Pianomania private chord identity collides";
                return false;
            }
        }
    }

    // Visual-only fragments get owner-based identities after every primary
    // score declaration and private single-note chord identity is fixed. They
    // therefore cannot perturb the public musical identity sequence.
    std::map<std::string, size_t> derivedOrdinals;
    for (const Declaration& declaration : declarations) {
        if (!declaration.derived) {
            continue;
        }
        const std::string owner = xmlAttribute(declaration.tag, "pm:piano-symbol-owner");
        const std::string role = xmlAttribute(declaration.tag, "pm:piano-symbol-role");
        if (owner.empty() != role.empty()
            || (!role.empty() && role != "begin" && role != "end" && role != "continue")) {
            LOGE() << "Coordinated Pianomania derived piano visual has an incomplete owner declaration";
            return false;
        }
        const std::string start = xmlAttribute(declaration.tag, "startid");
        const std::string resolvedOwner = !owner.empty() ? owner
            : start.size() > 1 && start.front() == '#' ? start.substr(1) : std::string {};
        if (!isMuseScoreIdentity(resolvedOwner) || !primaryIdentities.count(resolvedOwner)
            || !replacements.count(resolvedOwner)) {
            LOGE() << "Coordinated Pianomania derived piano visual has an undeclared primary owner";
            return false;
        }
        const size_t ownerOrdinal = ++derivedOrdinals[resolvedOwner];
        const std::string replacement = derivedPianoVisualIdentity(
            replacements.at(resolvedOwner), declaration.identity, owner, role,
            isGradualTempoChangeText(declaration.tag) ? "tempo-change" : "symbol", ownerOrdinal);
        if (!replacements.emplace(declaration.identity, replacement).second
            || !generated.insert(replacement).second || existingPublic.count(replacement)) {
            LOGE() << "Coordinated Pianomania derived piano visual identity collides";
            return false;
        }
    }

    for (std::sregex_iterator it(meiData.begin(), meiData.end(), referencePattern), end; it != end; ++it) {
        if (!replacements.count((*it)[1].str())) {
            LOGE() << "Coordinated Pianomania MEI contains an undeclared MuseScore reference";
            return false;
        }
    }
    for (std::sregex_iterator it(meiData.begin(), meiData.end(), pianomaniaReferencePattern), end; it != end; ++it) {
        std::istringstream tokens((*it)[1].str());
        std::string identity;
        while (tokens >> identity) {
            if (isMuseScoreIdentity(identity) && !replacements.count(identity)) {
                LOGE() << "Coordinated Pianomania MEI contains an undeclared spanner identity";
                return false;
            }
        }
    }

    if (sourceToCanonical) {
        for (const auto& [sourceId, canonicalId] : replacements) {
            sourceToCanonical->insert(QString::fromStdString(sourceId.substr(7)), QString::fromStdString(canonicalId));
        }
    }
    meiData = replaceIdentityTokens(meiData, replacements);
    if (containsMuseScoreMeiIdentity(meiData)) {
        LOGE() << "Coordinated Pianomania MEI retains an internal MuseScore identity";
        return false;
    }

    const auto rewrite = [&replacements](std::string& value) {
        value = replaceIdentityTokens(value, replacements);
        return !containsMuseScoreIdentity(value);
    };
    for (CanonicalEvent& event : result.canonicalEvents) {
        if (!rewrite(event.scoreEventId) || !rewrite(event.chordId) || !rewrite(event.measureId)
            || !rewrite(event.simultaneousGroupId) || !rewrite(event.aliasOf)) {
            LOGE() << "Coordinated Pianomania canonical event retains an internal identity";
            return false;
        }
    }
    for (MidiExportedFile& file : result.files) {
        for (MidiExportedFile::TraversalSegment& segment : file.traversalSegments) {
            if (!rewrite(segment.repeatSegmentId) || !rewrite(segment.endingId)) {
                LOGE() << "Coordinated Pianomania traversal retains an internal identity";
                return false;
            }
        }
        for (MidiExportedFile::VariantCanonicalEvent& event : file.variantCanonicalEvents) {
            if (!rewrite(event.scoreEventId)) {
                LOGE() << "Coordinated Pianomania variant retains an internal identity";
                return false;
            }
        }
        for (MidiExportedFile::AudibleEvent& event : file.audibleEvents) {
            for (MidiExportedFile::Origin& origin : event.origins) {
                if (!rewrite(origin.scoreEventId)) {
                    LOGE() << "Coordinated Pianomania MIDI provenance retains an internal identity";
                    return false;
                }
            }
        }
    }
    return true;
}

std::string endingIdForSegment(mu::engraving::Score* score, const mu::engraving::RepeatSegment* segment)
{
    if (!score || !segment) {
        return {};
    }
    for (const auto& entry : score->spannerMap().map()) {
        const mu::engraving::Spanner* spanner = entry.second;
        if (!spanner || !spanner->isVolta() || !spanner->playSpanner()) {
            continue;
        }
        const mu::engraving::Volta* volta = mu::engraving::toVolta(spanner);
        const mu::engraving::Measure* start = volta->startMeasure();
        const mu::engraving::Measure* end = volta->endMeasure();
        if (!start || !end || !volta->hasEnding(segment->playbackCount)) {
            continue;
        }
        if (segment->tick < start->tick().ticks() || segment->tick > end->endTick().ticks()) {
            continue;
        }
        std::string id = stableXmlId(volta);
        if (!id.empty()) {
            return id;
        }
        return "ending:" + std::to_string(start->tick().ticks()) + "-" + std::to_string(end->endTick().ticks());
    }
    return {};
}

// Every traversal segment names canonical score ticks as its source range and
// the selected MIDI's ticks as its unfolded start. The repeats MIDI plays the
// canonical score through MuseScore's unwound repeat list, so each repeat
// segment already carries canonical source ticks.
std::vector<MidiExportedFile::TraversalSegment> repeatTraversalSegments(mu::engraving::Score* score)
{
    std::vector<MidiExportedFile::TraversalSegment> result;
    if (!score) {
        return result;
    }
    const mu::engraving::RepeatList& repeatList = score->repeatList(true, false);
    result.reserve(repeatList.size());
    int ordinal = 0;
    for (const mu::engraving::RepeatSegment* segment : repeatList) {
        if (!segment || segment->isEmpty()) {
            continue;
        }
        ++ordinal;
        const int sourceEndTick = segment->tick + segment->len();
        const std::string endingId = endingIdForSegment(score, segment);
        std::string segmentId = "segment:" + std::to_string(segment->tick) + "-" + std::to_string(sourceEndTick)
                                + ":pass:" + std::to_string(segment->playbackCount);
        if (!endingId.empty()) {
            segmentId += ":" + endingId;
        }
        result.push_back({ segmentId, segment->tick, sourceEndTick, segment->utick, ordinal, endingId });
    }
    if (result.empty()) {
        LOGE() << "Pianomania repeats traversal contains no segments";
    }
    return result;
}

// The base MIDI plays its score without repeats. For a score with several
// endings that score is a copy without the non-final endings, so its own ticks
// are not canonical score ticks. Each run of played measures that follows one
// run of consecutive canonical measures becomes one segment: its source range
// is that canonical run and its unfolded start is where the run begins in the
// base MIDI. The copy keeps the canonical measure identities that the
// canonical MEI publishes, so measures are matched by identity.
//
// A score with a jump is played from a copy that keeps the jump and nothing
// else (see buildNoRepeatScore), unwound: a D.C. plays the opening again, so a
// canonical measure may be played more than once and each return is a segment
// of its own. Without a jump every canonical measure is played at most once.
std::vector<MidiExportedFile::TraversalSegment> baseTraversalSegments(mu::engraving::Score* canonicalScore,
                                                                      mu::engraving::Score* playedScore,
                                                                      bool followsJumps)
{
    std::vector<MidiExportedFile::TraversalSegment> result;
    if (!canonicalScore || !playedScore) {
        return result;
    }
    std::map<std::string, const mu::engraving::Measure*> canonicalMeasures;
    for (const mu::engraving::Measure* measure = canonicalScore->firstMeasure(); measure;
         measure = measure->nextMeasure()) {
        const std::string id = stableXmlId(measure);
        if (id.empty() || !canonicalMeasures.emplace(id, measure).second) {
            LOGE() << "Pianomania base traversal requires one identity per canonical measure";
            return {};
        }
    }

    // Every measure the base MIDI plays, in order, with the tick it starts at in that MIDI.
    std::vector<std::pair<const mu::engraving::Measure*, int> > played;
    if (followsJumps) {
        for (const mu::engraving::RepeatSegment* segment : playedScore->repeatList(true, false)) {
            if (!segment || segment->isEmpty()) {
                continue;
            }
            for (const mu::engraving::Measure* measure : segment->measureList()) {
                played.emplace_back(measure, segment->utick + measure->tick().ticks() - segment->tick);
            }
        }
    } else {
        for (const mu::engraving::Measure* measure = playedScore->firstMeasure(); measure;
             measure = measure->nextMeasure()) {
            played.emplace_back(measure, measure->tick().ticks());
        }
    }

    std::set<const mu::engraving::Measure*> playedCanonicalMeasures;
    std::map<std::pair<int, int>, int> passesByRange;
    const mu::engraving::Measure* runFirst = nullptr;
    const mu::engraving::Measure* runLast = nullptr;
    int runUnfoldedStart = 0;
    int nextUnfoldedTick = 0;
    const auto closeRun = [&]() {
        const int start = runFirst->tick().ticks();
        const int end = runLast->endTick().ticks();
        const int pass = ++passesByRange[{ start, end }];
        result.push_back({ "segment:" + std::to_string(start) + "-" + std::to_string(end) + ":pass:"
                           + std::to_string(pass),
                           start, end, runUnfoldedStart, static_cast<int>(result.size()) + 1, {} });
    };
    for (const auto& [measure, unfoldedTick] : played) {
        const auto canonical = canonicalMeasures.find(stableXmlId(measure));
        const bool firstTime = canonical != canonicalMeasures.end()
                               && playedCanonicalMeasures.insert(canonical->second).second;
        if (canonical == canonicalMeasures.end() || canonical->second->ticks() != measure->ticks()
            || (!firstTime && !followsJumps)) {
            LOGE() << "Pianomania base MIDI measure does not play exactly one canonical measure: "
                   << stableXmlId(measure);
            return {};
        }
        if (runLast && runLast->nextMeasure() == canonical->second && unfoldedTick == nextUnfoldedTick) {
            runLast = canonical->second;
            nextUnfoldedTick = unfoldedTick + measure->ticks().ticks();
            continue;
        }
        if (runFirst) {
            closeRun();
        }
        runFirst = runLast = canonical->second;
        runUnfoldedStart = unfoldedTick;
        nextUnfoldedTick = unfoldedTick + measure->ticks().ticks();
    }
    if (!runFirst) {
        LOGE() << "Pianomania base traversal contains no measures";
        return {};
    }
    closeRun();
    return result;
}

MidiExportedFile::Locator stableLocator(const mu::iex::midi::ExportedMidiEventLocator& locator)
{
    return { locator.track, locator.eventOrdinal, locator.absoluteTick, locator.status, locator.channel, locator.data };
}

bool stabilizeProvenance(const mu::iex::midi::ExportedMidiProvenance& source, MidiExportedFile& destination)
{
    destination.audibleEvents.clear();
    destination.audibleEvents.reserve(source.audibleEvents.size());
    for (const mu::iex::midi::ExportedMidiAudibleEvent& event : source.audibleEvents) {
        MidiExportedFile::AudibleEvent stable;
        stable.heardMidiKey = event.pitch;
        stable.channel = event.channel;
        stable.startTick = event.startTick;
        stable.endTick = event.endTick;
        stable.noteOnVelocity = event.noteOnVelocity;
        stable.noteOffVelocity = event.noteOffVelocity;
        stable.noteOn = stableLocator(event.noteOn);
        stable.noteOff = stableLocator(event.noteOff);
        stable.origins.reserve(event.origins.size());
        for (const mu::iex::midi::MidiNoteOrigin& origin : event.origins) {
            const std::string scoreEventId = stableXmlId(origin.note);
            const mu::engraving::Chord* chord = origin.note ? origin.note->chord() : nullptr;
            if (scoreEventId.empty() || !chord) {
                LOGE() << "Pianomania MIDI origin has no stable score identity";
                return false;
            }
            stable.origins.push_back({ scoreEventId, origin.nonVisualOrnament, chord->tick().ticks(),
                                       origin.sourceStartTick, origin.sourceEndTick, origin.sourceSequence });
        }
        destination.audibleEvents.push_back(std::move(stable));
    }
    return true;
}

bool locatorMatches(const mu::iex::midi::MidiFile& midi, const MidiExportedFile::Locator& locator)
{
    if (locator.track < 0 || locator.track >= static_cast<int>(midi.tracks().size())) {
        return false;
    }
    const auto& events = midi.tracks()[locator.track].events();
    if (locator.eventOrdinal < 0 || locator.eventOrdinal >= static_cast<int>(events.size())) {
        return false;
    }
    auto it = events.cbegin();
    std::advance(it, locator.eventOrdinal);
    const mu::iex::midi::MidiEvent& event = it->second;
    const int status = event.type() | event.channel();
    return it->first == locator.absoluteTick
           && status == locator.status
           && event.channel() == locator.channel
           && locator.data.size() == 2
           && event.dataA() == locator.data[0]
           && event.dataB() == locator.data[1];
}

bool verifyWrittenMidi(const MidiExportedFile& file)
{
    QFile input(file.path.toQString());
    if (!input.open(QIODevice::ReadOnly)) {
        LOGE() << "Cannot reopen Pianomania MIDI for locator verification: " << file.path.toQString();
        return false;
    }
    mu::iex::midi::MidiFile midi;
    if (!midi.read(&input)) {
        LOGE() << "Cannot parse Pianomania MIDI for locator verification: " << file.path.toQString();
        return false;
    }
    for (const MidiExportedFile::AudibleEvent& event : file.audibleEvents) {
        if (!locatorMatches(midi, event.noteOn) || !locatorMatches(midi, event.noteOff)) {
            LOGE() << "Pianomania MIDI locator does not reproduce exported file: " << file.path.toQString();
            return false;
        }
    }
    return true;
}

const mu::engraving::Note* tieChainRoot(const mu::engraving::Note* note)
{
    std::set<const mu::engraving::Note*> visited;
    while (note && note->tieBack() && note->tieBack()->startNote()) {
        if (!visited.insert(note).second) {
            return nullptr;
        }
        note = note->tieBack()->startNote();
    }
    return note;
}

bool buildCanonicalEvents(const std::vector<mu::iex::mei::PmMeiNoteRecord>& records,
                          std::vector<CanonicalEvent>& destination)
{
    destination.clear();
    destination.reserve(records.size());
    std::map<std::pair<int, int>, std::vector<size_t> > eventsByLocator;
    std::map<const mu::engraving::Note*, size_t> eventIndexByNote;
    std::set<std::string> identities;

    for (const mu::iex::mei::PmMeiNoteRecord& record : records) {
        const mu::engraving::Note* note = record.note;
        const mu::engraving::Chord* chord = note ? note->chord() : nullptr;
        const mu::engraving::Measure* measure = chord ? chord->measure() : nullptr;
        if (!note || !chord || !measure || record.scoreEventId.empty()
            || record.chordId.empty() || record.measureId.empty()) {
            LOGE() << "Coordinated Pianomania MEI record is missing score identity";
            return false;
        }
        if (stableXmlId(note) != record.scoreEventId || stableXmlId(chord) != record.chordId
            || stableXmlId(measure) != record.measureId) {
            LOGE() << "Coordinated Pianomania MEI identities do not match score EIDs";
            return false;
        }
        if (!identities.insert(record.scoreEventId).second) {
            LOGE() << "Duplicate coordinated Pianomania score event identity: " << record.scoreEventId;
            return false;
        }

        bool beatOk = false;
        const double beat = QString::fromStdString(record.beat).toDouble(&beatOk);
        if (!beatOk) {
            LOGE() << "Coordinated Pianomania MEI beat is not numeric: " << record.beat;
            return false;
        }

        CanonicalEvent event;
        event.scoreEventId = record.scoreEventId;
        event.chordId = record.chordId;
        event.eventType = chord->isGrace() ? "written_grace" : "written";
        event.heardMidiKey = note->ppitch();
        event.idx = record.idx;
        event.scoreTick = chord->tick().ticks();
        event.measureId = record.measureId;
        event.measureNumber = std::to_string(measure->no() + 1);
        event.beat = beat;
        event.staff = static_cast<int>(note->staffIdx()) + 1;
        if (event.staff < MIN_GAMEPLAY_STAFF || event.staff > MAX_GAMEPLAY_STAFF) {
            LOGE() << "Coordinated Pianomania canonical event staff is outside the supported set {1,2}: "
                   << event.scoreEventId << ", staff=" << event.staff;
            return false;
        }
        event.voice = static_cast<int>(note->voice()) + 1;
        event.simultaneousGroupId = chord->notes().size() > 1
                                        ? record.chordId
                                        : record.measureId + "@" + record.beat;

        const size_t eventIndex = destination.size();
        if (!eventIndexByNote.emplace(note, eventIndex).second) {
            LOGE() << "Duplicate coordinated Pianomania note record: " << event.scoreEventId;
            return false;
        }
        eventsByLocator[{ event.heardMidiKey, event.idx }].push_back(eventIndex);
        destination.push_back(std::move(event));
    }

    for (const auto& [locator, eventIndices] : eventsByLocator) {
        std::map<size_t, size_t> rootIndexByEvent;
        std::set<size_t> rootIndices;
        for (const size_t eventIndex : eventIndices) {
            const mu::engraving::Note* root = tieChainRoot(records[eventIndex].note);
            if (!root) {
                LOGE() << "Canonical locator encounters a cyclic tie chain: "
                       << destination[eventIndex].scoreEventId;
                return false;
            }
            const auto rootRecord = eventIndexByNote.find(root);
            if (rootRecord == eventIndexByNote.end()) {
                LOGE() << "Canonical tie root is missing from coordinated MEI records: "
                       << destination[eventIndex].scoreEventId;
                return false;
            }
            const CanonicalEvent& rootEvent = destination[rootRecord->second];
            if (std::pair<int, int>(rootEvent.heardMidiKey, rootEvent.idx) != locator) {
                LOGE() << "Canonical tie root does not share its continuation locator: "
                       << destination[eventIndex].scoreEventId;
                return false;
            }
            rootIndexByEvent.emplace(eventIndex, rootRecord->second);
            rootIndices.insert(rootRecord->second);
        }

        const size_t primaryIndex = *rootIndices.cbegin();
        const CanonicalEvent& primary = destination[primaryIndex];
        for (const size_t rootIndex : rootIndices) {
            const CanonicalEvent& root = destination[rootIndex];
            if (root.scoreTick != primary.scoreTick
                || root.eventType != primary.eventType
                || root.measureId != primary.measureId
                || root.measureNumber != primary.measureNumber
                || root.beat != primary.beat) {
                LOGE() << "Canonical locator has incompatible attack roots: "
                       << root.scoreEventId;
                return false;
            }
        }

        for (const size_t eventIndex : eventIndices) {
            if (eventIndex == primaryIndex) {
                continue;
            }
            CanonicalEvent& event = destination[eventIndex];
            event.aliasOf = primary.scoreEventId;
            event.aliasReason = eventIndex == rootIndexByEvent.at(eventIndex)
                                    ? "same_onset"
                                    : "tie_continuation";
        }
    }
    return !destination.empty();
}

std::vector<MidiExportedFile::VariantCanonicalEvent> variantCanonicalEvents(
    const std::vector<mu::iex::mei::PmMeiNoteRecord>& records)
{
    std::vector<MidiExportedFile::VariantCanonicalEvent> result;
    result.reserve(records.size());
    for (const mu::iex::mei::PmMeiNoteRecord& record : records) {
        if (!record.note || record.scoreEventId.empty()) {
            return {};
        }
        result.push_back({ record.scoreEventId });
    }
    return result;
}

QJsonObject locatorJson(const MidiExportedFile::Locator& locator)
{
    QJsonArray data;
    for (int value : locator.data) {
        data.append(value);
    }
    QJsonObject object;
    object["track"] = locator.track;
    object["event_ordinal"] = locator.eventOrdinal;
    object["absolute_tick"] = locator.absoluteTick;
    object["status"] = locator.status;
    object["channel"] = locator.channel;
    object["data"] = data;
    return object;
}

QJsonValue nullableString(const std::string& value)
{
    return value.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(QString::fromStdString(value));
}

struct BuiltOccurrence {
    std::string occurrenceId;
    std::string identity;
    int traversalOrdinal = 0;
    std::string repeatSegmentId;
    std::string endingId;
    std::string audibleEventId;
};

struct BuiltAudibleEvent {
    const MidiExportedFile::AudibleEvent* source = nullptr;
    std::string audibleEventId;
    std::string eventType;
    int idx = -1;
    std::vector<std::string> occurrenceIds;
    std::set<std::string> aliasIds;
    std::string ornamentDefinitionId;
};

struct BuiltOrnamentDefinition {
    std::string ornamentDefinitionId;
    std::string targetScoreEventId;
    int heardMidiKey = 0;
    int playbackOrdinal = 0;
};

struct BuiltFile {
    const MidiExportedFile* source = nullptr;
    std::vector<BuiltAudibleEvent> audibleEvents;
    std::vector<BuiltOccurrence> visualOccurrences;
    std::vector<BuiltOccurrence> ornamentOccurrences;
};

std::vector<const MidiExportedFile::TraversalSegment*> segmentsForTick(const MidiExportedFile& file, int scoreTick)
{
    std::vector<const MidiExportedFile::TraversalSegment*> result;
    for (const MidiExportedFile::TraversalSegment& segment : file.traversalSegments) {
        if (scoreTick >= segment.sourceStartTick && scoreTick < segment.sourceEndTick) {
            result.push_back(&segment);
        }
    }
    return result;
}

// Where coordinated manifest assembly stopped, and the score events it was checking.
struct ManifestFailure {
    enum class Stage {
        None,
        OrnamentTargets,
        MissingTraversal,
        OccurrenceCount,
        UnresolvedAlias,
        Other,
    };
    Stage stage = Stage::None;
    std::vector<std::string> scoreEventIds;
};

bool buildManifestModel(const PianomaniaExportResult& result,
                        std::vector<BuiltOrnamentDefinition>& ornamentDefinitions,
                        std::vector<BuiltFile>& builtFiles,
                        ManifestFailure& failure)
{
    std::map<std::string, const CanonicalEvent*> canonical;
    for (const CanonicalEvent& event : result.canonicalEvents) {
        canonical.emplace(event.scoreEventId, &event);
    }

    const MidiExportedFile* baseFile = nullptr;
    for (const MidiExportedFile& file : result.files) {
        if (file.kind == MidiExportedFile::Kind::Base) {
            baseFile = &file;
            break;
        }
    }
    if (!baseFile) {
        LOGE() << "Pianomania manifest v3 requires a base MIDI file";
        return false;
    }

    std::map<std::string, std::vector<const MidiExportedFile::AudibleEvent*> > baseOrnamentsByTarget;
    for (const MidiExportedFile::AudibleEvent& event : baseFile->audibleEvents) {
        if (event.noteOffVelocity != 127) {
            continue;
        }
        if (event.origins.size() != 1 || !event.origins.front().nonVisualOrnament) {
            std::string origins;
            for (const MidiExportedFile::Origin& origin : event.origins) {
                if (!origins.empty()) {
                    origins += ",";
                }
                origins += origin.scoreEventId + "@" + std::to_string(origin.scoreTick)
                           + (origin.nonVisualOrnament ? ":ornament" : ":visual");
            }
            LOGE() << "Each score-declared ornament attack must have one stable target origin: key="
                   << event.heardMidiKey << ", start=" << event.startTick
                   << ", origins=[" << origins << "]";
            failure.stage = ManifestFailure::Stage::OrnamentTargets;
            for (const MidiExportedFile::Origin& origin : event.origins) {
                failure.scoreEventIds.push_back(origin.scoreEventId);
            }
            return false;
        }
        baseOrnamentsByTarget[event.origins.front().scoreEventId].push_back(&event);
    }
    std::map<std::string, std::vector<const BuiltOrnamentDefinition*> > definitionsByTarget;
    for (const auto& [target, events] : baseOrnamentsByTarget) {
        if (!canonical.count(target)) {
            LOGE() << "Ornament target is not a canonical score event: " << target;
            return false;
        }
        int ordinal = 0;
        for (const MidiExportedFile::AudibleEvent* event : events) {
            BuiltOrnamentDefinition definition;
            definition.targetScoreEventId = target;
            definition.heardMidiKey = event->heardMidiKey;
            definition.playbackOrdinal = ordinal;
            definition.ornamentDefinitionId = "ornament:" + target + ":" + std::to_string(ordinal++);
            ornamentDefinitions.push_back(std::move(definition));
        }
    }
    for (const BuiltOrnamentDefinition& definition : ornamentDefinitions) {
        definitionsByTarget[definition.targetScoreEventId].push_back(&definition);
    }

    for (const MidiExportedFile& file : result.files) {
        BuiltFile built;
        built.source = &file;
        const std::string kind = midiKindName(file.kind);
        built.audibleEvents.reserve(file.audibleEvents.size());
        for (size_t i = 0; i < file.audibleEvents.size(); ++i) {
            const MidiExportedFile::AudibleEvent& event = file.audibleEvents[i];
            BuiltAudibleEvent audible;
            audible.source = &event;
            audible.audibleEventId = kind + ":audible:" + std::to_string(i);
            const bool ornament = event.noteOffVelocity == 127;
            if (event.origins.empty()) {
                LOGE() << "Every exported audible event must have score provenance";
                return false;
            }
            for (const MidiExportedFile::Origin& origin : event.origins) {
                if (origin.nonVisualOrnament != ornament) {
                    LOGE() << "Audible event origin classification disagrees with reserved note-off velocity";
                    return false;
                }
            }
            if (ornament) {
                audible.eventType = "nonvisual_ornament";
            }
            built.audibleEvents.push_back(std::move(audible));
        }

        // The variant score decides membership. Positions come from the
        // canonical score, the coordinate system of every traversal segment.
        std::map<std::string, int> variantTicks;
        for (const MidiExportedFile::VariantCanonicalEvent& event : file.variantCanonicalEvents) {
            const auto canonicalEvent = canonical.find(event.scoreEventId);
            if (canonicalEvent == canonical.end()) {
                LOGE() << "Variant contains a noncanonical score event identity: " << event.scoreEventId;
                return false;
            }
            if (!variantTicks.emplace(event.scoreEventId, canonicalEvent->second->scoreTick).second) {
                LOGE() << "Variant repeats a canonical event definition: " << event.scoreEventId;
                return false;
            }
        }

        std::map<std::string, std::vector<size_t> > visualAudibleByScoreId;
        std::map<std::string, std::vector<size_t> > ornamentAudibleByTarget;
        for (size_t audibleIndex = 0; audibleIndex < file.audibleEvents.size(); ++audibleIndex) {
            const MidiExportedFile::AudibleEvent& event = file.audibleEvents[audibleIndex];
            std::set<std::string> seenOrigins;
            for (const MidiExportedFile::Origin& origin : event.origins) {
                if (!seenOrigins.insert(origin.scoreEventId).second) {
                    continue;
                }
                if (origin.nonVisualOrnament) {
                    ornamentAudibleByTarget[origin.scoreEventId].push_back(audibleIndex);
                } else {
                    visualAudibleByScoreId[origin.scoreEventId].push_back(audibleIndex);
                }
            }
        }

        std::map<std::string, std::vector<size_t> > occurrenceAudiblesByScoreId;
        std::vector<const CanonicalEvent*> pendingSharedAttackAliases;
        for (const CanonicalEvent& event : result.canonicalEvents) {
            auto tickIt = variantTicks.find(event.scoreEventId);
            if (tickIt == variantTicks.end()) {
                continue;
            }
            const auto segments = segmentsForTick(file, tickIt->second);
            if (segments.empty()) {
                LOGE() << "Variant canonical event has no traversal segment: " << event.scoreEventId;
                failure = { ManifestFailure::Stage::MissingTraversal, { event.scoreEventId } };
                return false;
            }
            auto audibleIt = visualAudibleByScoreId.find(event.scoreEventId);
            const std::vector<size_t> direct = audibleIt == visualAudibleByScoreId.end()
                                                       ? std::vector<size_t>() : audibleIt->second;
            if (direct.empty() && !event.aliasOf.empty()) {
                pendingSharedAttackAliases.push_back(&event);
                continue;
            }
            if (direct.size() != segments.size()) {
                LOGE() << "Canonical event playback occurrence count disagrees with traversal: "
                       << event.scoreEventId << ", playback=" << direct.size()
                       << ", traversal=" << segments.size()
                       << ", nonvisual_attacks=" << ornamentAudibleByTarget[event.scoreEventId].size();
                for (size_t audibleIndex : direct) {
                    const MidiExportedFile::AudibleEvent& source = file.audibleEvents[audibleIndex];
                    LOGE() << "Direct attack detail: key=" << source.heardMidiKey
                           << ", start=" << source.startTick << ", end=" << source.endTick;
                }
                failure = { ManifestFailure::Stage::OccurrenceCount, { event.scoreEventId } };
                return false;
            }
            for (size_t i = 0; i < segments.size(); ++i) {
                const size_t audibleIndex = direct[i];
                BuiltAudibleEvent& audible = built.audibleEvents[audibleIndex];
                const MidiExportedFile::AudibleEvent& source = *audible.source;
                if (source.heardMidiKey != event.heardMidiKey || source.noteOffVelocity == 127) {
                    LOGE() << "Visual playback event disagrees with canonical score identity";
                    return false;
                }
                if (audible.eventType.empty()) {
                    audible.eventType = event.eventType;
                    audible.idx = event.idx;
                } else if (audible.eventType != event.eventType || audible.idx != event.idx) {
                    LOGE() << "Same attack merges incompatible canonical visual identities";
                    return false;
                }
                if (!event.aliasOf.empty()) {
                    audible.aliasIds.insert(event.scoreEventId);
                }
                BuiltOccurrence occurrence;
                occurrence.occurrenceId = kind + ":visual:" + event.scoreEventId + ":"
                                          + std::to_string(segments[i]->traversalOrdinal);
                occurrence.identity = event.scoreEventId;
                occurrence.traversalOrdinal = segments[i]->traversalOrdinal;
                occurrence.repeatSegmentId = segments[i]->repeatSegmentId;
                occurrence.endingId = segments[i]->endingId;
                occurrence.audibleEventId = audible.audibleEventId;
                audible.occurrenceIds.push_back(occurrence.occurrenceId);
                occurrenceAudiblesByScoreId[event.scoreEventId].push_back(audibleIndex);
                built.visualOccurrences.push_back(std::move(occurrence));
            }
        }

        for (const CanonicalEvent* event : pendingSharedAttackAliases) {
            auto tickIt = variantTicks.find(event->scoreEventId);
            const auto segments = tickIt == variantTicks.end() ? std::vector<const MidiExportedFile::TraversalSegment*>()
                                                                : segmentsForTick(file, tickIt->second);
            auto targetIt = occurrenceAudiblesByScoreId.find(event->aliasOf);
            if (segments.empty() || targetIt == occurrenceAudiblesByScoreId.end()
                || targetIt->second.size() != segments.size()) {
                LOGE() << "Canonical alias cannot resolve its shared audible attack: "
                       << event->scoreEventId;
                failure = { ManifestFailure::Stage::UnresolvedAlias, { event->scoreEventId } };
                return false;
            }
            for (size_t i = 0; i < segments.size(); ++i) {
                BuiltAudibleEvent& audible = built.audibleEvents[targetIt->second[i]];
                audible.aliasIds.insert(event->scoreEventId);
                BuiltOccurrence occurrence;
                occurrence.occurrenceId = kind + ":visual:" + event->scoreEventId + ":"
                                          + std::to_string(segments[i]->traversalOrdinal);
                occurrence.identity = event->scoreEventId;
                occurrence.traversalOrdinal = segments[i]->traversalOrdinal;
                occurrence.repeatSegmentId = segments[i]->repeatSegmentId;
                occurrence.endingId = segments[i]->endingId;
                occurrence.audibleEventId = audible.audibleEventId;
                audible.occurrenceIds.push_back(occurrence.occurrenceId);
                occurrenceAudiblesByScoreId[event->scoreEventId].push_back(targetIt->second[i]);
                built.visualOccurrences.push_back(std::move(occurrence));
            }
        }

        for (const auto& [target, audibleIndices] : ornamentAudibleByTarget) {
            auto definitionsIt = definitionsByTarget.find(target);
            auto tickIt = variantTicks.find(target);
            if (definitionsIt == definitionsByTarget.end() || tickIt == variantTicks.end()) {
                LOGE() << "Ornament playback cannot resolve target/definition: " << target;
                return false;
            }
            const auto segments = segmentsForTick(file, tickIt->second);
            const auto& definitions = definitionsIt->second;
            if (segments.empty() || audibleIndices.size() != segments.size() * definitions.size()) {
                LOGE() << "Ornament occurrence count disagrees with traversal for target " << target;
                failure = { ManifestFailure::Stage::Other, { target } };
                return false;
            }
            for (size_t occurrenceIndex = 0; occurrenceIndex < segments.size(); ++occurrenceIndex) {
                for (size_t definitionIndex = 0; definitionIndex < definitions.size(); ++definitionIndex) {
                    const size_t flatIndex = occurrenceIndex * definitions.size() + definitionIndex;
                    BuiltAudibleEvent& audible = built.audibleEvents[audibleIndices[flatIndex]];
                    const BuiltOrnamentDefinition& definition = *definitions[definitionIndex];
                    if (audible.source->heardMidiKey != definition.heardMidiKey
                        || audible.source->noteOffVelocity != 127 || !audible.occurrenceIds.empty()) {
                        LOGE() << "Ornament occurrence does not reproduce its base definition";
                        return false;
                    }
                    audible.ornamentDefinitionId = definition.ornamentDefinitionId;
                    BuiltOccurrence occurrence;
                    occurrence.occurrenceId = kind + ":ornament:" + definition.ornamentDefinitionId + ":"
                                              + std::to_string(segments[occurrenceIndex]->traversalOrdinal);
                    occurrence.identity = definition.ornamentDefinitionId;
                    occurrence.traversalOrdinal = segments[occurrenceIndex]->traversalOrdinal;
                    occurrence.repeatSegmentId = segments[occurrenceIndex]->repeatSegmentId;
                    occurrence.endingId = segments[occurrenceIndex]->endingId;
                    occurrence.audibleEventId = audible.audibleEventId;
                    audible.occurrenceIds.push_back(occurrence.occurrenceId);
                    built.ornamentOccurrences.push_back(std::move(occurrence));
                }
            }
        }

        for (const BuiltAudibleEvent& audible : built.audibleEvents) {
            if (audible.eventType.empty() || audible.occurrenceIds.empty()) {
                LOGE() << "Exported audible event is not fully classified in manifest v3";
                return false;
            }
        }
        builtFiles.push_back(std::move(built));
    }
    return true;
}

QJsonObject occurrenceJson(const BuiltOccurrence& occurrence, bool ornament)
{
    QJsonObject object;
    object["occurrence_id"] = QString::fromStdString(occurrence.occurrenceId);
    object[ornament ? "ornament_definition_id" : "score_event_id"] = QString::fromStdString(occurrence.identity);
    object["traversal_ordinal"] = occurrence.traversalOrdinal;
    object["repeat_segment_id"] = QString::fromStdString(occurrence.repeatSegmentId);
    object["ending_id"] = nullableString(occurrence.endingId);
    object["audible_event_id"] = QString::fromStdString(occurrence.audibleEventId);
    return object;
}

bool buildManifestJson(PianomaniaExportResult& result, ManifestFailure& failure)
{
    std::vector<BuiltOrnamentDefinition> ornamentDefinitions;
    std::vector<BuiltFile> files;
    if (!buildManifestModel(result, ornamentDefinitions, files, failure)) {
        return false;
    }

    QJsonObject score;
    score["source"] = QString::fromStdString(result.source);
    score["base_path"] = QString::fromStdString(manifestFileName(result.basePath));
    QJsonObject mei;
    mei["path"] = QString::fromStdString(manifestFileName(result.meiPath));
    score["mei"] = mei;

    QJsonObject repeatMetadata;
    repeatMetadata["has_repeats"] = result.repeatInfo.hasRepeats;
    repeatMetadata["has_multiple_endings"] = result.repeatInfo.hasMultipleEndings;
    repeatMetadata["final_ending_number"] = result.repeatInfo.finalEndingNumber;

    std::map<std::string, QJsonArray> memberships;
    for (const MidiExportedFile& file : result.files) {
        for (const MidiExportedFile::VariantCanonicalEvent& event : file.variantCanonicalEvents) {
            memberships[event.scoreEventId].append(QString::fromStdString(midiKindName(file.kind)));
        }
    }

    QJsonArray canonicalEvents;
    for (const CanonicalEvent& event : result.canonicalEvents) {
        QJsonObject object;
        object["score_event_id"] = QString::fromStdString(event.scoreEventId);
        object["chord_id"] = QString::fromStdString(event.chordId);
        object["event_type"] = QString::fromStdString(event.eventType);
        object["heard_midi_key"] = event.heardMidiKey;
        object["idx"] = event.idx;
        object["score_tick"] = event.scoreTick;
        object["measure_id"] = QString::fromStdString(event.measureId);
        object["measure_number"] = QString::fromStdString(event.measureNumber);
        object["beat"] = event.beat;
        object["staff"] = event.staff;
        object["voice"] = event.voice;
        object["simultaneous_group_id"] = QString::fromStdString(event.simultaneousGroupId);
        object["alias_of"] = nullableString(event.aliasOf);
        object["alias_reason"] = nullableString(event.aliasReason);
        object["variant_membership"] = memberships[event.scoreEventId];
        canonicalEvents.append(object);
    }

    QJsonArray ornamentJson;
    for (const BuiltOrnamentDefinition& definition : ornamentDefinitions) {
        QJsonObject object;
        object["ornament_definition_id"] = QString::fromStdString(definition.ornamentDefinitionId);
        object["target_score_event_id"] = QString::fromStdString(definition.targetScoreEventId);
        object["heard_midi_key"] = definition.heardMidiKey;
        object["playback_ordinal"] = definition.playbackOrdinal;
        object["ornament_provenance"] = "score_declared";
        ornamentJson.append(object);
    }

    QJsonArray traversalJson;
    QJsonArray fileJson;
    for (const BuiltFile& file : files) {
        QJsonObject traversal;
        traversal["traversal_id"] = QString::fromStdString(file.source->traversalId);
        traversal["variant_kind"] = QString::fromStdString(midiKindName(file.source->kind));
        QJsonArray segments;
        for (const MidiExportedFile::TraversalSegment& segment : file.source->traversalSegments) {
            QJsonObject object;
            object["repeat_segment_id"] = QString::fromStdString(segment.repeatSegmentId);
            object["source_start_tick"] = segment.sourceStartTick;
            object["source_end_tick"] = segment.sourceEndTick;
            object["unfolded_start_tick"] = segment.unfoldedStartTick;
            object["traversal_ordinal"] = segment.traversalOrdinal;
            object["ending_id"] = nullableString(segment.endingId);
            segments.append(object);
        }
        traversal["segments"] = segments;
        traversalJson.append(traversal);

        QJsonObject output;
        output["kind"] = QString::fromStdString(midiKindName(file.source->kind));
        output["path"] = QString::fromStdString(manifestFileName(file.source->path));
        output["expand_repeats"] = file.source->expandRepeats;
        output["traversal_id"] = QString::fromStdString(file.source->traversalId);
        QJsonArray visualOccurrences;
        for (const BuiltOccurrence& occurrence : file.visualOccurrences) {
            visualOccurrences.append(occurrenceJson(occurrence, false));
        }
        output["visual_occurrences"] = visualOccurrences;
        QJsonArray ornamentOccurrences;
        for (const BuiltOccurrence& occurrence : file.ornamentOccurrences) {
            ornamentOccurrences.append(occurrenceJson(occurrence, true));
        }
        output["ornament_occurrences"] = ornamentOccurrences;
        QJsonArray audibleEvents;
        for (const BuiltAudibleEvent& audible : file.audibleEvents) {
            QJsonObject object;
            object["audible_event_id"] = QString::fromStdString(audible.audibleEventId);
            object["event_type"] = QString::fromStdString(audible.eventType);
            object["heard_midi_key"] = audible.source->heardMidiKey;
            object["idx"] = audible.idx >= 0 ? QJsonValue(audible.idx) : QJsonValue(QJsonValue::Null);
            QJsonArray occurrenceIds;
            for (const std::string& occurrenceId : audible.occurrenceIds) {
                occurrenceIds.append(QString::fromStdString(occurrenceId));
            }
            object["occurrence_ids"] = occurrenceIds;
            QJsonArray aliasIds;
            for (const std::string& aliasId : audible.aliasIds) {
                aliasIds.append(QString::fromStdString(aliasId));
            }
            object["alias_ids"] = aliasIds;
            object["ornament_definition_id"] = nullableString(audible.ornamentDefinitionId);
            object["ornament_provenance"] = audible.eventType == "nonvisual_ornament"
                                                   ? QJsonValue("score_declared") : QJsonValue(QJsonValue::Null);
            object["note_on_velocity"] = audible.source->noteOnVelocity;
            object["note_off_velocity"] = audible.source->noteOffVelocity;
            object["note_on_locator"] = locatorJson(audible.source->noteOn);
            object["note_off_locator"] = locatorJson(audible.source->noteOff);
            audibleEvents.append(object);
        }
        output["audible_events"] = audibleEvents;
        fileJson.append(output);
    }

    QJsonObject root;
    root["schema_version"] = compatibility::EXPORTER_PROVENANCE_SCHEMA;
    root["score"] = score;
    root["repeat_metadata"] = repeatMetadata;
    root["canonical_events"] = canonicalEvents;
    root["ornament_definitions"] = ornamentJson;
    root["traversals"] = traversalJson;
    root["files"] = fileJson;
    result.manifestJson = QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString() + "\n";
    return true;
}

// The first measure Composer numbers as bar (counted from 1), or null.
const mu::engraving::Measure* measureShowingBar(const mu::engraving::Score* score, int bar)
{
    for (const mu::engraving::Measure* measure = score->firstMeasure(); measure; measure = measure->nextMeasure()) {
        if (measure->no() + 1 == bar) {
            return measure;
        }
    }
    return nullptr;
}

void locateBar(ExportProblem& problem, const mu::engraving::Measure* measure)
{
    if (!measure) {
        return;
    }
    problem.bar = measure->no() + 1;
    int index = 0;
    for (const mu::engraving::Measure* each = measure->score()->firstMeasure(); each && each != measure; each = each->nextMeasure()) {
        ++index;
    }
    problem.measureIndex = index;
}

const mu::engraving::Volta* voltaAt(const mu::engraving::Score* score, const mu::engraving::Fraction& tick)
{
    for (const auto& interval : score->spannerMap().findOverlapping(tick.ticks(), tick.ticks())) {
        const mu::engraving::Spanner* spanner = interval.value;
        if (spanner && spanner->isVolta() && spanner->tick() <= tick && tick < spanner->tick2()) {
            return mu::engraving::toVolta(spanner);
        }
    }
    return nullptr;
}

// The first ending bracket that covers several passes, such as "1, 2.".
const mu::engraving::Volta* sharedEnding(const mu::engraving::Score* score)
{
    const mu::engraving::Volta* first = nullptr;
    for (const auto& [tick, spanner] : score->spannerMap().map()) {
        if (spanner && spanner->isVolta() && mu::engraving::toVolta(spanner)->endings().size() > 1
            && (!first || spanner->tick() < first->tick())) {
            first = mu::engraving::toVolta(spanner);
        }
    }
    return first;
}

// Names the notation the manifest checks stopped at, from the written note they were checking.
// The manifest names notes by their public identities; the records keep the
// MEI export's own, so the failing note is found through the identity map.
ExportProblem classifyManifestFailure(const ManifestFailure& failure,
                                      const std::vector<mu::iex::mei::PmMeiNoteRecord>& records,
                                      const QHash<QString, QString>& sourceToCanonical)
{
    ExportProblem problem;
    const mu::engraving::Note* note = nullptr;
    if (!failure.scoreEventIds.empty()) {
        const QString canonical = QString::fromStdString(failure.scoreEventIds.front());
        const auto record = std::find_if(records.begin(), records.end(),
                                         [&sourceToCanonical, &canonical](const mu::iex::mei::PmMeiNoteRecord& candidate) {
            // The map's keys drop the MEI identity's "mscore-" prefix.
            const QString source = QString::fromStdString(candidate.scoreEventId);
            return source.startsWith(u"mscore-") && sourceToCanonical.value(source.mid(7)) == canonical;
        });
        note = record == records.end() ? nullptr : record->note;
    }
    if (!note) {
        return problem;
    }
    const mu::engraving::Chord* chord = note->chord();
    locateBar(problem, chord->measure());

    switch (failure.stage) {
    case ManifestFailure::Stage::UnresolvedAlias:
        if (const mu::engraving::Tie* tie = note->tieBack(); tie && tie->startNote()) {
            const mu::engraving::Note* start = tie->startNote();
            const mu::engraving::Volta* ending = voltaAt(note->score(), note->tick());
            problem.kind = ending && ending != voltaAt(note->score(), start->tick())
                           ? ExportProblem::Kind::TieIntoEnding : ExportProblem::Kind::TieOverRepeat;
            locateBar(problem, start->chord()->measure());
        }
        break;
    case ManifestFailure::Stage::OccurrenceCount:
        if (chord->isGrace()) {
            problem.kind = chord->isGraceAfter() ? ExportProblem::Kind::GraceNoteAfter : ExportProblem::Kind::LongGraceNote;
        }
        break;
    case ManifestFailure::Stage::MissingTraversal:
        // A shared bracket miscounts the passes, so the note that has no pass
        // can sit in a later ending than the bracket itself.
        if (const mu::engraving::Volta* ending = sharedEnding(note->score())) {
            problem.kind = ExportProblem::Kind::SharedEnding;
            problem.label = ending->beginText().toStdString();
            locateBar(problem, ending->startMeasure());
        }
        break;
    case ManifestFailure::Stage::OrnamentTargets:
        if (const mu::engraving::Ornament* ornament = chord->findOrnament(); ornament && chord->notes().size() > 1) {
            problem.kind = ExportProblem::Kind::OrnamentOnChord;
            problem.label = ornament->subtypeUserName().translated().toStdString();
        }
        break;
    case ManifestFailure::Stage::Other:
    case ManifestFailure::Stage::None:
        break;
    }
    return problem;
}
}

namespace mu::project::pianomania {
bool canonicalizePublicIdentityGraphForTesting(std::string& meiData, PianomaniaExportResult& result)
{
    return canonicalizePublicIdentityGraph(meiData, result, nullptr);
}
}

RepeatExportInfo mu::project::pianomania::analyzeRepeatExportInfo(mu::engraving::Score* score)
{
    RepeatExportInfo info;
    if (!score) {
        return info;
    }

    const auto& repeatList = score->repeatList(true, false);
    info.hasRepeats = repeatList.size() > 1;

    std::set<int> endings;
    for (const auto& entry : score->spannerMap().map()) {
        const mu::engraving::Spanner* spanner = entry.second;
        if (!spanner || !spanner->isVolta() || !spanner->playSpanner()) {
            continue;
        }

        const mu::engraving::Volta* volta = mu::engraving::toVolta(spanner);
        for (int ending : volta->endings()) {
            endings.insert(ending);
        }
    }

    if (!endings.empty()) {
        info.hasRepeats = true;
        info.hasMultipleEndings = endings.size() > 1;
        info.finalEndingNumber = *endings.rbegin();
    }
    info.hasJumps = hasJump(score);

    return info;
}

// The score the repeat-off MIDI is played from, when that is not the score
// itself: a copy without the non-final endings and, for a score with a jump,
// without any repeat sign, so that unwinding it follows the jump and nothing
// else. Write its MIDI unwound when repeatInfo.hasJumps, straight through
// otherwise.
std::unique_ptr<mu::engraving::MasterScore> mu::project::pianomania::buildNoRepeatScore(mu::engraving::Score* score,
                                                                                        const RepeatExportInfo& repeatInfo)
{
    if (!score || !repeatInfo.needsNoRepeatScore()) {
        return nullptr;
    }

    auto* master = score->masterScore();
    if (!master) {
        return nullptr;
    }

    std::unique_ptr<mu::engraving::MasterScore> clone(master->clone());
    if (!clone) {
        return nullptr;
    }

    if (repeatInfo.hasMultipleEndings && repeatInfo.finalEndingNumber > 0) {
        removeNonFinalEndings(clone.get(), repeatInfo.finalEndingNumber);
    }
    if (repeatInfo.hasJumps) {
        removeRepeatSigns(clone.get());
    }
    clone->setUpTempoMap();
    clone->setLayoutAll();
    clone->doLayout();
    return clone;
}

bool mu::project::pianomania::writeMidiFile(mu::engraving::Score* score, const muse::io::path_t& path, bool expandRepeats,
                                            bool exportRpns)
{
    if (!score) {
        return false;
    }

    mu::iex::midi::ExportMidi exportMidi(score);
    const mu::engraving::SynthesizerState synthState = score->synthesizerState();
    mu::engraving::MasterScore* master = score->masterScore();
    bool previousExpandRepeats = master ? master->expandRepeats() : false;

    bool ok = exportMidi.write(path.toQString(), expandRepeats, exportRpns, synthState);

    if (master) {
        master->setExpandRepeats(previousExpandRepeats);
    }

    if (!ok) {
        LOGE() << "Failed to export MIDI: " << path.toQString();
    }

    return ok;
}

namespace {
muse::RetVal<PianomaniaExportResult> exportCoordinatedBundle(mu::engraving::Score* score,
                                                             const muse::io::path_t& sourcePath,
                                                             const muse::io::path_t& basePath,
                                                             const muse::io::path_t& meiPath,
                                                             bool exportRpns)
{
    muse::RetVal<PianomaniaExportResult> rv;
    if (!score || sourcePath.empty() || basePath.empty() || meiPath.empty()) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Pianomania bundle requires score, source, base, and MEI paths"));
        return rv;
    }

    if (!mu::iex::mei::pmValidateTremoloPartnerLinks(score)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Failed to build coordinated Pianomania MEI identities"));
        return rv;
    }

    if (std::optional<ExportProblem> shapeProblem = scoreShapeProblem(score)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError, shapeProblem->reason);
        rv.val.problem = std::move(shapeProblem);
        return rv;
    }

    if (!mu::engraving::pm::staffScale(score)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                "Staff size '" + score->metaTag(muse::String(mu::engraving::pm::STAFF_SCALE_TAG)).toStdString()
                                + "' is not a Pianomania staff size");
        return rv;
    }

    rv.val.source = QFileInfo(sourcePath.toQString()).fileName().toStdString();
    rv.val.basePath = basePath;
    rv.val.meiPath = meiPath;
    rv.val.repeatInfo = analyzeRepeatExportInfo(score);

    std::string meiData;
    std::vector<mu::iex::mei::PmMeiNoteRecord> canonicalRecords;
    bool wroteCanonicalMei = false;
    {
        ScopedCanonicalNotePlayback canonicalNotePlayback(score);
        wroteCanonicalMei = mu::iex::mei::pmWriteMeiToString(score, true, meiData, &canonicalRecords);
    }
    if (!wroteCanonicalMei || !buildCanonicalEvents(canonicalRecords, rv.val.canonicalEvents)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Failed to build coordinated Pianomania MEI identities"));
        if (wroteCanonicalMei && canonicalRecords.empty()) {
            ExportProblem problem;
            problem.kind = ExportProblem::Kind::NoNotes;
            rv.val.problem = problem;
        }
        return rv;
    }
    std::unique_ptr<mu::engraving::MasterScore> noRepeatScore;
    std::vector<mu::iex::mei::PmMeiNoteRecord> noRepeatRecords;
    if (rv.val.repeatInfo.needsNoRepeatScore()) {
        noRepeatScore = buildNoRepeatScore(score, rv.val.repeatInfo);
        if (!noRepeatScore) {
            rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                    std::string("Failed to build the no-repeat score"));
            return rv;
        }
        std::string ignoredMei;
        bool wroteNoRepeatMei = false;
        {
            ScopedCanonicalNotePlayback canonicalNotePlayback(noRepeatScore.get());
            wroteNoRepeatMei = mu::iex::mei::pmWriteMeiToString(noRepeatScore.get(), false, ignoredMei, &noRepeatRecords);
        }
        if (!wroteNoRepeatMei) {
            rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                    std::string("Failed to resolve no-repeat canonical identities"));
            return rv;
        }
    }

    mu::engraving::Score* noRepeatExportScore = noRepeatScore ? noRepeatScore.get() : score;
    const std::vector<mu::iex::mei::PmMeiNoteRecord>& noRepeatVariantRecords = noRepeatScore ? noRepeatRecords : canonicalRecords;

    const auto writeVariant = [&](mu::engraving::Score* exportScore,
                                  const muse::io::path_t& path,
                                  bool expandRepeats,
                                  MidiExportedFile::Kind kind,
                                  const std::vector<mu::iex::mei::PmMeiNoteRecord>& canonicalVariantRecords) -> bool {
        mu::iex::midi::ExportedMidiProvenance provenance;
        const mu::engraving::SynthesizerState synthState = exportScore->synthesizerState();
        mu::engraving::MasterScore* master = exportScore->masterScore();
        const bool previousExpandRepeats = master ? master->expandRepeats() : false;
        bool written = false;
        {
            ScopedCanonicalNotePlayback canonicalNotePlayback(exportScore);
            mu::iex::midi::ExportMidi exporter(exportScore);
            // The base MIDI of a score with a jump is unwound too: its score has no
            // repeat sign left, so unwinding takes the jump and nothing else.
            const bool unwind = expandRepeats || rv.val.repeatInfo.hasJumps;
            written = exporter.write(path.toQString(), unwind, exportRpns, synthState, &provenance);
        }
        if (master) {
            master->setExpandRepeats(previousExpandRepeats);
        }
        if (!written) {
            LOGE() << "Failed to write coordinated Pianomania MIDI: " << path.toQString();
            return false;
        }

        MidiExportedFile file;
        file.kind = kind;
        file.path = path;
        file.expandRepeats = expandRepeats;
        file.traversalId = midiKindName(kind);
        file.traversalSegments = kind == MidiExportedFile::Kind::Base
                                 ? baseTraversalSegments(score, exportScore, rv.val.repeatInfo.hasJumps)
                                 : repeatTraversalSegments(exportScore);
        file.variantCanonicalEvents = variantCanonicalEvents(canonicalVariantRecords);
        if (file.traversalSegments.empty() || file.variantCanonicalEvents.empty()
            || !stabilizeProvenance(provenance, file) || !verifyWrittenMidi(file)) {
            return false;
        }
        rv.val.files.push_back(std::move(file));
        return true;
    };

    // `midi` is the repeat-off gameplay traversal: no repeat is taken, the
    // final ending is the one played, and a jump (D.C., D.S.) is followed. Both
    // MIDI variants use the one canonical MEI; there is no third/legacy
    // no-repeats MIDI role in v3.
    if (!writeVariant(noRepeatExportScore, basePath + ".mid", false, MidiExportedFile::Kind::Base,
                      noRepeatVariantRecords)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Failed to export base Pianomania variant"));
        return rv;
    }
    if (rv.val.repeatInfo.hasRepeats
        && !writeVariant(score, basePath + "-repeats.mid", true,
                         MidiExportedFile::Kind::Repeats, canonicalRecords)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Failed to export repeated Pianomania variant"));
        return rv;
    }

    QHash<QString, QString> sourceToCanonical;
    if (!canonicalizePublicIdentityGraph(meiData, rv.val, &sourceToCanonical)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Failed to finalize coordinated Pianomania public identities"));
        return rv;
    }

    QFile meiFile(meiPath.toQString());
    if (!meiFile.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || meiFile.write(meiData.data(), static_cast<qint64>(meiData.size())) != static_cast<qint64>(meiData.size())) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Failed to write coordinated Pianomania MEI"));
        return rv;
    }
    meiFile.close();

    std::set<std::string> canonicalIds;
    for (const CanonicalEvent& event : rv.val.canonicalEvents) {
        canonicalIds.insert(event.scoreEventId);
    }
    for (const MidiExportedFile& file : rv.val.files) {
        for (const MidiExportedFile::VariantCanonicalEvent& event : file.variantCanonicalEvents) {
            if (!canonicalIds.count(event.scoreEventId)) {
                rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                        std::string("Variant contains a noncanonical score event identity: ")
                                        + event.scoreEventId + ", variant=" + midiKindName(file.kind));
                return rv;
            }
        }
    }

    ManifestFailure manifestFailure;
    if (!buildManifestJson(rv.val, manifestFailure)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Failed to assemble Pianomania export manifest v3"));
        rv.val.problem = classifyManifestFailure(manifestFailure, canonicalRecords, sourceToCanonical);
        return rv;
    }
    if (containsMuseScoreIdentity(rv.val.manifestJson)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                std::string("Coordinated Pianomania manifest retains an internal identity"));
        return rv;
    }
    // MEI export has assigned native IDs and all playback scopes have restored authored flags.
    const auto compatibilitySource = mu::project::notationcompatibility::inventoryScore(score, sourcePath.toQString());
    // Only the existing coordinated manifest-model checks can establish native
    // tremolo ownership. Runtime consumers still require their own verified bridge.
    const auto compatibilityReport = mu::project::notationcompatibility::analyzeMei(
        QByteArray::fromStdString(meiData), compatibilitySource, sourceToCanonical, true);
    if (!mu::project::notationcompatibility::admits(compatibilityReport)) {
        rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
            mu::project::notationcompatibility::fatalSummary(compatibilityReport).toStdString());
        // Every fatal finding carries its sentence; the first is the earliest bar, whole-score ones first.
        const QList<mu::project::notationcompatibility::FatalProblem> refusals
            = mu::project::notationcompatibility::fatalProblems(compatibilityReport);
        ExportProblem problem;
        if (!refusals.isEmpty()) {
            problem.kind = ExportProblem::Kind::CompatibilityRejected;
            problem.explanation = refusals.first().explanation.toStdString();
            if (refusals.first().bar > 0) {
                locateBar(problem, measureShowingBar(score, refusals.first().bar));
            }
        }
        rv.val.problem = problem;
        return rv;
    }
    // Compatibility metadata carries source IDs; canonical identity validation above
    // remains scoped to the unchanged exporter graph and MIDI provenance.
    QJsonObject manifestWithCompatibility = QJsonDocument::fromJson(QByteArray::fromStdString(rv.val.manifestJson)).object();
    // Manifest v3 already permits integrity fields. Bind provenance to the exact
    // final canonical MEI and emitted MIDI, without changing musical identities.
    QJsonObject scoreRecord = manifestWithCompatibility["score"].toObject();
    QJsonObject meiRecord = scoreRecord["mei"].toObject();
    QByteArray canonicalMeiBytes = QByteArray::fromStdString(meiData);
    meiRecord["sha256"] = QString::fromLatin1(QCryptographicHash::hash(canonicalMeiBytes, QCryptographicHash::Sha256).toHex());
    meiRecord["size_bytes"] = static_cast<qint64>(canonicalMeiBytes.size());
    scoreRecord["mei"] = meiRecord;
    manifestWithCompatibility["score"] = scoreRecord;
    QJsonArray fileRecords = manifestWithCompatibility["files"].toArray();
    for (const MidiExportedFile& emitted : rv.val.files) {
        QFile midiFile(emitted.path.toQString());
        if (!midiFile.open(QIODevice::ReadOnly)) {
            rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                    std::string("Failed to read final MIDI for manifest integrity"));
            return rv;
        }
        QByteArray bytes = midiFile.readAll();
        if (midiFile.error() != QFileDevice::NoError) {
            rv.ret = muse::make_ret(muse::Ret::Code::UnknownError,
                                    std::string("Failed to read complete MIDI for manifest integrity"));
            return rv;
        }
        for (qsizetype index = 0; index < fileRecords.size(); ++index) {
            QJsonObject row = fileRecords[index].toObject();
            if (row["kind"].toString() != QString::fromStdString(midiKindName(emitted.kind))) continue;
            row["sha256"] = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
            row["size_bytes"] = static_cast<qint64>(bytes.size());
            fileRecords[index] = row;
        }
    }
    manifestWithCompatibility["files"] = fileRecords;
    manifestWithCompatibility["notation_compatibility"] = compatibilityReport;
    rv.val.manifestJson = QJsonDocument(manifestWithCompatibility).toJson(QJsonDocument::Compact).toStdString();
    rv.ret = muse::make_ret(muse::Ret::Code::Ok);
    return rv;
}
}

muse::RetVal<PianomaniaExportResult> mu::project::pianomania::exportPianomaniaBundle(
    mu::engraving::Score* score,
    const muse::io::path_t& sourcePath,
    const muse::io::path_t& basePath,
    const muse::io::path_t& meiPath,
    bool exportRpns)
{
    muse::RetVal<PianomaniaExportResult> rv = exportCoordinatedBundle(score, sourcePath, basePath, meiPath, exportRpns);
    if (!rv.ret) {
        if (!rv.val.problem) {
            rv.val.problem = ExportProblem();
        }
        if (rv.val.problem->reason.empty()) {
            rv.val.problem->reason = rv.ret.text();
        }
        LOGE() << "Pianomania export refused (" << describeExportProblem(*rv.val.problem) << "): " << rv.val.problem->reason;
    }
    return rv;
}

bool mu::project::pianomania::writePianomaniaManifest(const muse::io::path_t& path,
                                                       const PianomaniaExportResult& result)
{
    if (path.empty() || result.manifestJson.empty()) {
        return false;
    }
    QFile file(path.toQString());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const qint64 expected = static_cast<qint64>(result.manifestJson.size());
    return file.write(result.manifestJson.data(), expected) == expected;
}

std::string mu::project::pianomania::describeExportProblem(const ExportProblem& problem)
{
    static const std::map<ExportProblem::Kind, const char*> names {
        { ExportProblem::Kind::NoNotes, "no_notes" },
        { ExportProblem::Kind::HandParts, "hand_parts" },
        { ExportProblem::Kind::OtherInstruments, "other_instruments" },
        { ExportProblem::Kind::ExtraStaves, "extra_staves" },
        { ExportProblem::Kind::TieIntoEnding, "tie_into_ending" },
        { ExportProblem::Kind::TieOverRepeat, "tie_over_repeat" },
        { ExportProblem::Kind::LongGraceNote, "long_grace_note" },
        { ExportProblem::Kind::GraceNoteAfter, "grace_note_after" },
        { ExportProblem::Kind::SharedEnding, "shared_ending" },
        { ExportProblem::Kind::OrnamentOnChord, "ornament_on_chord" },
        { ExportProblem::Kind::CompatibilityRejected, "compatibility_rejected" },
        { ExportProblem::Kind::Unsupported, "unsupported" },
    };
    std::string text = names.at(problem.kind);
    if (problem.bar > 0) {
        text += " bar=" + std::to_string(problem.bar);
    }
    for (const ExportProblem::PartRef& part : problem.parts) {
        text += " part=\"" + part.name + "\"" + (part.hidden ? "(hidden)" : "");
    }
    for (const ExportProblem::PartRef& part : problem.keep) {
        text += " keep=\"" + part.name + "\"";
    }
    if (problem.staffCount > 0) {
        text += " staves=" + std::to_string(problem.staffCount);
    }
    if (!problem.label.empty()) {
        text += " label=\"" + problem.label + "\"";
    }
    return text;
}

namespace {
// A refusal Composer can't trace to the score, with its cause for the log.
ExportProblem refusalFor(std::string reason)
{
    ExportProblem problem;
    problem.reason = std::move(reason);
    return problem;
}
}

std::optional<ExportProblem> mu::project::pianomania::checkComposerExport(mu::engraving::MasterScore* score)
{
    if (!score) {
        return refusalFor("No score to check");
    }
    // The shape is checked on the player's own score: its fixes edit that score.
    if (std::optional<ExportProblem> shapeProblem = scoreShapeProblem(score)) {
        return shapeProblem;
    }
    std::unique_ptr<mu::engraving::MasterScore> snapshot(score->clone());
    if (!snapshot) {
        return refusalFor("Could not copy the score to check its export");
    }
    prepareComposerScore(snapshot.get());
    QTemporaryDir workspace;
    if (!workspace.isValid()) {
        return refusalFor("Could not create the export check workspace");
    }
    const QString base = workspace.path() + "/song";
    const muse::RetVal<PianomaniaExportResult> result = exportPianomaniaBundle(
        snapshot.get(), muse::io::path_t("composer.mscz"), muse::io::path_t(base), muse::io::path_t(base + ".mei"), false);
    if (!result.ret) {
        return result.val.problem;
    }
    return std::nullopt;
}

bool mu::project::pianomania::combineHandParts(mu::engraving::Score* score, const ExportProblem& problem)
{
    using namespace mu::engraving;
    if (!score || problem.kind != ExportProblem::Kind::HandParts || problem.parts.size() != 2) {
        return false;
    }
    auto partWithId = [score](const std::string& id) -> Part* {
        for (Part* part : score->parts()) {
            if (part->id().toStdString() == id) {
                return part;
            }
        }
        return nullptr;
    };
    Part* upper = partWithId(problem.parts[0].id);
    Part* lower = partWithId(problem.parts[1].id);
    Measure* firstMeasure = score->firstMeasure();
    Segment* start = firstMeasure ? firstMeasure->first(SegmentType::ChordRest) : nullptr;
    if (!upper || !lower || upper == lower || upper->nstaves() != 1 || lower->nstaves() != 1 || !start) {
        return false;
    }

    // Copy the lower hand's music the way Copy does, so its notes, ties, slurs,
    // dynamics and clef changes all come across.
    Staff* source = lower->staff(0);
    score->deselectAll();
    score->selection().setRange(start, nullptr, source->idx(), source->idx() + 1);
    const muse::ByteArray music = score->selection().mimeData();
    score->deselectAll();
    if (music.empty()) {
        return false;
    }

    Staff* added = Factory::createStaff(upper);
    added->setStaffType(Fraction(0, 1), *source->staffType(Fraction(0, 1)));
    added->setDefaultClefType(source->defaultClefType());
    const KeyList keys = *source->keyList();
    score->undoInsertStaff(added, 1, true);
    score->adjustKeySigs(added->idx(), added->idx() + 1, keys);
    upper->instrument()->setClefType(1, source->defaultClefType());

    XmlReader reader(music);
    if (!score->pasteStaff(reader, start, added->idx())) {
        return false;
    }
    score->deselectAll();
    EditPart::removeParts(score, { lower });

    Staff* top = upper->staff(0);
    if (top->bracketType(0) != BracketType::BRACE) {
        score->undoAddBracket(top, 0, BracketType::BRACE, 2);
    }
    score->updateBracesAndBarlines(upper, 1);
    const String name = upper->instrument()->trackName();
    if (!name.isEmpty() && name != upper->partName()) {
        score->undo(new ChangePart(upper, new Instrument(*upper->instrument()), name));
    }
    return true;
}
