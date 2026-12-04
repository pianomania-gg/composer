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
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "global/io/path.h"
#include "types/retval.h"

namespace mu::engraving {
class MasterScore;
class Score;
}

namespace mu::project::pianomania {
struct RepeatExportInfo {
    bool hasRepeats = false;
    bool hasMultipleEndings = false;
    int finalEndingNumber = 0;
    // The score has a jump (D.C., D.S., with or without a coda or Fine). The repeat-off MIDI follows it.
    bool hasJumps = false;

    // The repeat-off MIDI is played from a copy of the score: see buildNoRepeatScore.
    bool needsNoRepeatScore() const { return hasJumps || (hasMultipleEndings && finalEndingNumber > 0); }
};

struct MidiExportedFile {
    enum class Kind {
        Base,
        Repeats
    };

    Kind kind = Kind::Base;
    muse::io::path_t path;
    bool expandRepeats = false;
    std::string traversalId;

    struct Locator {
        int track = 0;
        int eventOrdinal = 0;
        int absoluteTick = 0;
        int status = 0;
        int channel = 0;
        std::vector<int> data;
    };

    struct Origin {
        std::string scoreEventId;
        bool nonVisualOrnament = false;
        int scoreTick = 0;
        int sourceStartTick = 0;
        int sourceEndTick = 0;
        size_t sourceSequence = 0;
    };

    struct AudibleEvent {
        int heardMidiKey = 0;
        int channel = 0;
        int startTick = 0;
        int endTick = 0;
        int noteOnVelocity = 0;
        int noteOffVelocity = 0;
        Locator noteOn;
        Locator noteOff;
        std::vector<Origin> origins;
    };

    // Source ticks are canonical score ticks; the unfolded start is a tick in
    // this file's MIDI timeline.
    struct TraversalSegment {
        std::string repeatSegmentId;
        int sourceStartTick = 0;
        int sourceEndTick = 0;
        int unfoldedStartTick = 0;
        int traversalOrdinal = 0;
        std::string endingId;
    };

    // A canonical event this variant plays. Its position is the canonical
    // event's score tick.
    struct VariantCanonicalEvent {
        std::string scoreEventId;
    };

    std::vector<AudibleEvent> audibleEvents;
    std::vector<TraversalSegment> traversalSegments;
    std::vector<VariantCanonicalEvent> variantCanonicalEvents;
};

struct CanonicalEvent {
    std::string scoreEventId;
    std::string chordId;
    std::string eventType;
    int heardMidiKey = 0;
    int idx = 0;
    int scoreTick = 0;
    std::string measureId;
    std::string measureNumber;
    double beat = 0.0;
    int staff = 0;
    int voice = 0;
    std::string simultaneousGroupId;
    std::string aliasOf;
    std::string aliasReason;
};

// Why a score can't be exported, in terms of what the player wrote, so
// Composer can name the cause, the bar and the fix.
struct ExportProblem {
    enum class Kind {
        NoNotes,
        // Two one-staff keyboard parts, one per hand (MIDI with a channel per hand).
        HandParts,
        // Parts beside the piano: shown, or hidden above it.
        OtherInstruments,
        // One part with more than two shown staves.
        ExtraStaves,
        TieIntoEnding,
        TieOverRepeat,
        LongGraceNote,
        GraceNoteAfter,
        // One ending bracket that covers several passes, such as "1, 2".
        SharedEnding,
        // A trill or another ornament on a chord of several notes.
        OrnamentOnChord,
        // The notation-compatibility admission refused the score: explanation says why and what to change.
        CompatibilityRejected,
        // Any other refusal. The bar is named when it is known.
        Unsupported,
    };

    struct PartRef {
        std::string id;
        std::string name;
        bool hidden = false;
    };

    Kind kind = Kind::Unsupported;
    // The bar the player sees, counted as Composer numbers bars. 0 when the cause is the whole score.
    int bar = 0;
    // The bar's position among the score's measures, from 0; -1 with no bar.
    int measureIndex = -1;
    // HandParts: the upper part, then the lower. OtherInstruments: the parts to remove.
    // ExtraStaves: the part.
    std::vector<PartRef> parts;
    // OtherInstruments: the piano part, or the two hand parts, that stay.
    std::vector<PartRef> keep;
    int staffCount = 0;
    // OrnamentOnChord: the ornament's name, such as "Trill". SharedEnding: the bracket's text, such as "1, 2.".
    std::string label;
    // CompatibilityRejected: the report's first refusal as one sentence, its cause and then its fix.
    std::string explanation;
    // The internal cause, for the log only.
    std::string reason;
};

struct PianomaniaExportResult {
    std::string source;
    muse::io::path_t basePath;
    muse::io::path_t meiPath;
    RepeatExportInfo repeatInfo;
    std::vector<CanonicalEvent> canonicalEvents;
    std::vector<MidiExportedFile> files;
    std::string manifestJson;
    // Set when the export fails.
    std::optional<ExportProblem> problem;
};

RepeatExportInfo analyzeRepeatExportInfo(mu::engraving::Score* score);
void prepareComposerScore(mu::engraving::MasterScore* score);
std::unique_ptr<mu::engraving::MasterScore> buildNoRepeatScore(mu::engraving::Score* score, const RepeatExportInfo& repeatInfo);
bool writeMidiFile(mu::engraving::Score* score, const muse::io::path_t& path, bool expandRepeats, bool exportRpns);
muse::RetVal<PianomaniaExportResult> exportPianomaniaBundle(mu::engraving::Score* score,
                                                            const muse::io::path_t& sourcePath,
                                                            const muse::io::path_t& basePath,
                                                            const muse::io::path_t& meiPath,
                                                            bool exportRpns);
bool writePianomaniaManifest(const muse::io::path_t& path, const PianomaniaExportResult& result);

// One line for logs: the kind, the bar and the parts.
std::string describeExportProblem(const ExportProblem& problem);

// Runs the Composer export on a prepared copy of the score and writes nothing the
// player keeps. Returns why the score can't be exported, or nothing when it can.
std::optional<ExportProblem> checkComposerExport(mu::engraving::MasterScore* score);

// Moves the lower hand part's staff into the upper hand part, below its staff, and
// removes the lower part. The caller owns the undo step.
bool combineHandParts(mu::engraving::Score* score, const ExportProblem& problem);
}
