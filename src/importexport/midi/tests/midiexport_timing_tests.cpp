/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited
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

#include "testing/qtestsuite.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <tuple>
#include <vector>

#include <QBuffer>
#include <QFile>
#include <QTemporaryDir>

#include "testbase.h"

#include "engraving/compat/mscxcompat.h"
#include "engraving/compat/scoreaccess.h"
#include "engraving/dom/masterscore.h"
#include "engraving/infrastructure/localfileinfoprovider.h"
#include "importexport/midi/internal/midiexport/exportmidi.h"

using namespace mu::engraving;
using namespace mu::iex::midi;

namespace {
struct ExportedMidiNote {
    int channel = 0;
    int pitch = 0;
    int start = 0;
    int end = 0;
    int onVelocity = 0;
    int offVelocity = 0;

    int duration() const { return end - start; }
};

struct OpenNote {
    int start = 0;
    int velocity = 0;
};

static bool isNoteOnEvent(const MidiEvent& event)
{
    return event.type() == ME_NOTEON && event.velo() > 0;
}

static bool isNoteOffEvent(const MidiEvent& event)
{
    return event.type() == ME_NOTEOFF || (event.type() == ME_NOTEON && event.velo() == 0);
}

static int eventPriority(const MidiEvent& event)
{
    if (isNoteOffEvent(event)) {
        return 0;
    }
    if (isNoteOnEvent(event)) {
        return 2;
    }
    return 1;
}

static std::vector<ExportedMidiNote> collectMidiNotes(const MidiFile& midiFile)
{
    std::vector<ExportedMidiNote> notes;
    for (const MidiTrack& track : midiFile.tracks()) {
        std::vector<std::tuple<int, MidiEvent, size_t> > events;
        events.reserve(track.events().size());
        size_t sequence = 0;
        for (const auto& item : track.events()) {
            events.emplace_back(item.first, item.second, sequence++);
        }

        std::stable_sort(events.begin(), events.end(), [](const auto& left, const auto& right) {
            if (std::get<0>(left) != std::get<0>(right)) {
                return std::get<0>(left) < std::get<0>(right);
            }

            int leftPriority = eventPriority(std::get<1>(left));
            int rightPriority = eventPriority(std::get<1>(right));
            if (leftPriority != rightPriority) {
                return leftPriority < rightPriority;
            }

            return std::get<2>(left) < std::get<2>(right);
        });

        std::map<std::pair<int, int>, std::vector<OpenNote> > openNotes;
        for (const auto& item : events) {
            int tick = std::get<0>(item);
            const MidiEvent& event = std::get<1>(item);
            std::pair<int, int> key(event.channel(), event.pitch());

            if (isNoteOnEvent(event)) {
                openNotes[key].push_back({ tick, event.velo() });
            } else if (isNoteOffEvent(event)) {
                auto openIt = openNotes.find(key);
                if (openIt == openNotes.end() || openIt->second.empty()) {
                    continue;
                }

                OpenNote open = openIt->second.back();
                openIt->second.pop_back();
                if (openIt->second.empty()) {
                    openNotes.erase(openIt);
                }

                notes.push_back({ event.channel(), event.pitch(), open.start, tick, open.velocity, event.velo() });
            }
        }
    }

    std::sort(notes.begin(), notes.end(), [](const ExportedMidiNote& left, const ExportedMidiNote& right) {
        return std::tie(left.pitch, left.start, left.end, left.channel)
               < std::tie(right.pitch, right.start, right.end, right.channel);
    });
    return notes;
}

static std::vector<ExportedMidiNote> notesForPitch(const std::vector<ExportedMidiNote>& notes, int pitch)
{
    std::vector<ExportedMidiNote> result;
    std::copy_if(notes.begin(), notes.end(), std::back_inserter(result), [pitch](const ExportedMidiNote& note) {
        return note.pitch == pitch;
    });
    return result;
}

static std::vector<ExportedMidiNote> notesForPitchInRange(const std::vector<ExportedMidiNote>& notes, int pitch, int startTick,
                                                          int endTick)
{
    std::vector<ExportedMidiNote> result;
    std::copy_if(notes.begin(), notes.end(), std::back_inserter(result),
                 [pitch, startTick, endTick](const ExportedMidiNote& note) {
        return note.pitch == pitch && note.start >= startTick && note.start < endTick;
    });
    std::sort(result.begin(), result.end(), [](const ExportedMidiNote& left, const ExportedMidiNote& right) {
        return std::tie(left.start, left.end, left.pitch, left.channel)
               < std::tie(right.start, right.end, right.pitch, right.channel);
    });
    return result;
}

static std::vector<ExportedMidiNote> notesForPitches(const std::vector<ExportedMidiNote>& notes, const std::vector<int>& pitches)
{
    std::vector<ExportedMidiNote> result;
    std::copy_if(notes.begin(), notes.end(), std::back_inserter(result), [&pitches](const ExportedMidiNote& note) {
        return std::find(pitches.begin(), pitches.end(), note.pitch) != pitches.end();
    });
    std::sort(result.begin(), result.end(), [](const ExportedMidiNote& left, const ExportedMidiNote& right) {
        return std::tie(left.start, left.end, left.pitch, left.channel)
               < std::tie(right.start, right.end, right.pitch, right.channel);
    });
    return result;
}

static std::vector<ExportedMidiNote> notesInRange(const std::vector<ExportedMidiNote>& notes, int startTick, int endTick)
{
    std::vector<ExportedMidiNote> result;
    std::copy_if(notes.begin(), notes.end(), std::back_inserter(result), [startTick, endTick](const ExportedMidiNote& note) {
        return note.start >= startTick && note.start < endTick;
    });
    std::sort(result.begin(), result.end(), [](const ExportedMidiNote& left, const ExportedMidiNote& right) {
        return std::tie(left.start, left.end, left.pitch, left.channel)
               < std::tie(right.start, right.end, right.pitch, right.channel);
    });
    return result;
}

static int countNotesWithOffVelocity(const std::vector<ExportedMidiNote>& notes, int offVelocity)
{
    return static_cast<int>(std::count_if(notes.begin(), notes.end(), [offVelocity](const ExportedMidiNote& note) {
        return note.offVelocity == offVelocity;
    }));
}

static bool hasBalancedNotePairs(const MidiFile& midiFile)
{
    for (const MidiTrack& track : midiFile.tracks()) {
        std::vector<std::tuple<int, MidiEvent, size_t> > events;
        events.reserve(track.events().size());
        size_t sequence = 0;
        for (const auto& item : track.events()) {
            events.emplace_back(item.first, item.second, sequence++);
        }

        std::stable_sort(events.begin(), events.end(), [](const auto& left, const auto& right) {
            if (std::get<0>(left) != std::get<0>(right)) {
                return std::get<0>(left) < std::get<0>(right);
            }

            int leftPriority = eventPriority(std::get<1>(left));
            int rightPriority = eventPriority(std::get<1>(right));
            if (leftPriority != rightPriority) {
                return leftPriority < rightPriority;
            }

            return std::get<2>(left) < std::get<2>(right);
        });

        std::map<std::pair<int, int>, int> openCounts;
        for (const auto& item : events) {
            const MidiEvent& event = std::get<1>(item);
            std::pair<int, int> key(event.channel(), event.pitch());
            if (isNoteOnEvent(event)) {
                ++openCounts[key];
            } else if (isNoteOffEvent(event)) {
                auto openIt = openCounts.find(key);
                if (openIt == openCounts.end() || openIt->second == 0) {
                    return false;
                }
                --openIt->second;
                if (openIt->second == 0) {
                    openCounts.erase(openIt);
                }
            }
        }
        if (!openCounts.empty()) {
            return false;
        }
    }

    return true;
}

static bool hasNoteOffBeforeNoteOnAtTick(const MidiFile& midiFile, int pitch, int tick)
{
    for (const MidiTrack& track : midiFile.tracks()) {
        auto range = track.events().equal_range(tick);
        bool sawNoteOff = false;
        for (auto it = range.first; it != range.second; ++it) {
            const MidiEvent& event = it->second;
            if (!isNoteOnEvent(event) && !isNoteOffEvent(event)) {
                continue;
            }
            if (event.pitch() != pitch) {
                continue;
            }
            if (isNoteOffEvent(event)) {
                sawNoteOff = true;
            } else if (isNoteOnEvent(event)) {
                return sawNoteOff;
            }
        }
    }

    return false;
}
}

class MidiExportTimingTests : public QObject, public MTest
{
    Q_OBJECT

private slots:
    void initTestCase();
    void staccatoNotesUseAdaptiveBand();
    void ordinarySixteenthStaccatoStaysShort();
    void heldPitchRestrikesCloseActiveNote();
    void overlappingSamePitchRestrikesInsideHeldChord();
    void samePitchAcciaccaturaRestrikesAfterPreviousNote();
    void measureBoundaryAcciaccaturaGetsDistinctStartTick();
    void exactSameStartUnisonsMergeToLongestDuration();
    void ordinaryNonTrillNotesStaySingleEvents();
    void playedGlissandoMarksGeneratedStepsAsNonvisual();
    void basicTrillAlternatesWithSaneDurations();
    void fastTempoTrillAvoidsTinyArtifacts();
    void slowTempoTrillStaysDenseEnough();
    void tiedTrillContinuesAcrossTie();
    void trillBeforeFollowingNoteTerminatesCleanly();
    void writtenGraceBeforeOrnamentExportsMidiEvents();
    void afterGraceTrillNotesRemainCanonicalNotes();
    void chordTrillUsesExplicitUpperOrnamentAccidental();
    void mordentUsesExplicitLowerOrnamentAccidental();
    void turnUsesExplicitUpperAndLowerOrnamentAccidentals();
    void trillLineUsesExplicitUpperOrnamentAccidental();
    void shortTrillMarksFirstTargetAttackAsLayoutNote();
    void gameplayTrillsStartOnWrittenAnchorAndReturn();
    void gameplayTurnsStartOnWrittenAnchorAndReturn();
    void gameplayTremblementStartsOnWrittenAnchorAndReturn();
    void baroqueShortTrillStartsOnItsUpperNote();
    void acciaccaturaCrushesAtConstantLeadRegardlessOfWrittenValue();
    void appoggiaturaTakesHalfOfTheWrittenNote();
    void trillEndsOnWrittenNoteWithoutGeneratedTurn();
    void acciaccaturaBeforeLeapTakesMoreTime();
    void writtenAfterGraceTurnPlaysAtTrillSpeed();
    void gracePairPlaysBeforeTheBeat();
    void shortWrittenGracePlaysBeforeTheBeat();
    void shortGraceAtScoreStartPlaysOnTheBeat();
    void graceNotesBeforeAnOttavaMarkedToStartAfterThemSoundAsWritten();
    void rolledChordDirectionsRemainOrdinaryWrittenAttacks();
    void bracketsAndPlaybackDisabledRollsAttackSimultaneously();
    void arpeggiatedDisabledNotesHaveNoAttacks();
    void repeatedRollsRetainOrdinaryWrittenAttacks();
    void spanningRollsStaggerEveryCoveredNoteInSignOrder();
    void spanningBracketsAndPlaybackDisabledRollsAttackTogether();
    void bracketedChordsKeepOrdinaryArticulationAndOrnamentPlayback();
    void verbalExpressionAndSameStaffPolyphonySeparateMelodyFromTriplets();
    void contextualSforzandoAndMarcatoProjectWithoutSpikingOrCorruptingBaseline();
    void chainedDecrescendoHairpinsNeverCollapseWhileCircledTipTapersAlNiente();
    void sameTickGrandStaffDynamicsDoNotOverwriteEachOther();
    void unmarkedPassageShapesDynamicsDeterministicallyAndTrillsDoNotInheritAccent();
    void voltaRestorationAndAppoggiaturaPhrasing();
    void briefForteIslandInQuietContextIsModeratedWhileSustainedForteProjects();
    void unmarkedSixteenMeasureMelodyShapesFourBarPhraseArches();
    void pedalsFollowExpandedRepeatsAndVoltas();

private:
    bool exportFixture(const QString& fixtureName, MidiFile& midiFile, std::vector<ExportedMidiNote>& notes);
    bool exportMscxXml(const QByteArray& mscxXml, MidiFile& midiFile, std::vector<ExportedMidiNote>& notes);
};

void MidiExportTimingTests::initTestCase()
{
    setRootDir(QString(iex_midi_tests_DATA_ROOT));
}

void MidiExportTimingTests::rolledChordDirectionsRemainOrdinaryWrittenAttacks()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_arpeggio_play_flags.mscx", midiFile, notes));
    const int measureTicks = 4 * 480;
    for (int measure : { 0, 1, 2, 4, 5 }) {
        const std::vector<ExportedMidiNote> attacks = notesInRange(notes, measure * measureTicks, (measure + 1) * measureTicks);
        QCOMPARE(attacks.size(), size_t(3));
        const bool descending = measure == 2 || measure == 5;
        QCOMPARE(attacks[0].pitch, descending ? 72 : 65);
        QCOMPARE(attacks[1].pitch, 69);
        QCOMPARE(attacks[2].pitch, descending ? 65 : 72);
        QVERIFY(attacks[0].start < attacks[1].start);
        QVERIFY(attacks[1].start < attacks[2].start);
        for (const ExportedMidiNote& attack : attacks) {
            QCOMPARE(attack.offVelocity, 64);
            QVERIFY(attack.duration() > 0);
        }
    }
}

void MidiExportTimingTests::bracketsAndPlaybackDisabledRollsAttackSimultaneously()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_arpeggio_play_flags.mscx", midiFile, notes));
    const int measureTicks = 4 * 480;
    for (int measure : { 3, 6, 8 }) {
        const std::vector<ExportedMidiNote> attacks = notesInRange(notes, measure * measureTicks, (measure + 1) * measureTicks);
        QCOMPARE(attacks.size(), size_t(3));
        QCOMPARE(attacks[0].start, attacks[1].start);
        QCOMPARE(attacks[1].start, attacks[2].start);
        for (const ExportedMidiNote& attack : attacks) {
            QCOMPARE(attack.offVelocity, 64);
        }
    }
}

void MidiExportTimingTests::arpeggiatedDisabledNotesHaveNoAttacks()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_arpeggio_play_flags.mscx", midiFile, notes));
    const int measureTicks = 4 * 480;
    const std::vector<ExportedMidiNote> attacks = notesInRange(notes, 7 * measureTicks, 8 * measureTicks);
    QCOMPARE(attacks.size(), size_t(2));
    QVERIFY(notesForPitch(attacks, 65).empty());
    QCOMPARE(notesForPitch(attacks, 69).size(), size_t(1));
    QCOMPARE(notesForPitch(attacks, 72).size(), size_t(1));
}

void MidiExportTimingTests::repeatedRollsRetainOrdinaryWrittenAttacks()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_arpeggio_repeat_identity.mscx", midiFile, notes));
    QCOMPARE(notes.size(), size_t(8));
    QCOMPARE(notesForPitch(notes, 65).size(), size_t(4));
    QCOMPARE(notesForPitch(notes, 69).size(), size_t(2));
    QCOMPARE(notesForPitch(notes, 72).size(), size_t(2));
    for (const ExportedMidiNote& attack : notes) {
        QCOMPARE(attack.offVelocity, 64);
        QVERIFY(attack.duration() > 0);
    }
    const int measureTicks = 4 * 480;
    const auto first = notesInRange(notes, 0, measureTicks);
    const auto second = notesInRange(notes, measureTicks, 2 * measureTicks);
    QCOMPARE(first.size(), size_t(4));
    QCOMPARE(second.size(), size_t(4));
    for (size_t index = 0; index < first.size(); ++index) {
        QCOMPARE(first[index].pitch, second[index].pitch);
        QCOMPARE(first[index].start + measureTicks, second[index].start);
    }
}

// Test value: Detects a roll whose sign covers other voices or the other staff sounding only the
// chord that owns the sign while the covered chords attack together on the beat.
void MidiExportTimingTests::spanningRollsStaggerEveryCoveredNoteInSignOrder()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_arpeggio_span_staves.mscx", midiFile, notes));
    const int measureTicks = 4 * 480;
    const std::vector<std::pair<int, std::vector<int> > > rolls = {
        { 0, { 48, 55, 72, 76 } },
        { 1, { 76, 72, 55, 48 } },
        { 2, { 65, 72, 76 } },
    };
    for (const auto& [measure, order] : rolls) {
        const std::vector<ExportedMidiNote> attacks = notesInRange(notes, measure * measureTicks, (measure + 1) * measureTicks);
        QCOMPARE(attacks.size(), order.size());
        QCOMPARE(attacks.front().start, measure * measureTicks);
        for (size_t index = 0; index < attacks.size(); ++index) {
            QCOMPARE(attacks[index].pitch, order[index]);
            QCOMPARE(attacks[index].offVelocity, 64);
            QVERIFY(attacks[index].duration() > 0);
            if (index > 0) {
                QVERIFY(attacks[index - 1].start < attacks[index].start);
            }
        }
    }
    // The bass chord in the first roll is written twice as long as the treble chord and keeps its length.
    const std::vector<ExportedMidiNote> longBass = notesForPitchInRange(notes, 48, 0, measureTicks);
    QCOMPARE(longBass.size(), size_t(1));
    QVERIFY(longBass.front().end > 480);
}

// Test value: Detects a bracket or a playback-disabled sign across both staves being performed as a roll.
void MidiExportTimingTests::spanningBracketsAndPlaybackDisabledRollsAttackTogether()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_arpeggio_span_staves.mscx", midiFile, notes));
    const int measureTicks = 4 * 480;
    for (int measure : { 3, 4 }) {
        const std::vector<ExportedMidiNote> attacks = notesInRange(notes, measure * measureTicks, (measure + 1) * measureTicks);
        QCOMPARE(attacks.size(), size_t(4));
        for (const ExportedMidiNote& attack : attacks) {
            QCOMPARE(attack.start, measure * measureTicks);
            QCOMPARE(attack.offVelocity, 64);
        }
    }
}

// Test value: Detects a bracket being treated as a roll after rendering, which skipped the
// staccato length repair and left generated trill notes marked as written attacks.
void MidiExportTimingTests::bracketedChordsKeepOrdinaryArticulationAndOrnamentPlayback()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_arpeggio_bracket_articulations.mscx", midiFile, notes));
    const int measureTicks = 4 * 480;
    for (int pitch : { 72, 76 }) {
        const std::vector<ExportedMidiNote> staccatos = notesForPitchInRange(notes, pitch, 0, measureTicks);
        QCOMPARE(staccatos.size(), size_t(2));
        QCOMPARE(staccatos[0].start, 0);
        QCOMPARE(staccatos[1].start, 480);
        QCOMPARE(staccatos[0].duration(), staccatos[1].duration());
    }
    const std::vector<ExportedMidiNote> bracketed = notesInRange(notes, measureTicks, 2 * measureTicks);
    const std::vector<ExportedMidiNote> plain = notesInRange(notes, 2 * measureTicks, 3 * measureTicks);
    QVERIFY(bracketed.size() > 2);
    QVERIFY(countNotesWithOffVelocity(bracketed, 127) > 0);
    QCOMPARE(bracketed.size(), plain.size());
    for (size_t index = 0; index < bracketed.size(); ++index) {
        QCOMPARE(bracketed[index].pitch, plain[index].pitch);
        QCOMPARE(bracketed[index].start + measureTicks, plain[index].start);
        QCOMPARE(bracketed[index].duration(), plain[index].duration());
        QCOMPARE(bracketed[index].offVelocity, plain[index].offVelocity);
    }
}

bool MidiExportTimingTests::exportFixture(const QString& fixtureName, MidiFile& midiFile, std::vector<ExportedMidiNote>& notes)
{
    MasterScore* score = readScore(QString("midiexport_data/") + fixtureName);
    if (!score) {
        return false;
    }

    QBuffer buffer;
    bool bufferOpen = buffer.open(QIODevice::ReadWrite);
    if (!bufferOpen) {
        delete score;
        return false;
    }

    ExportMidi exportMidi(score);
    bool writeOk = exportMidi.write(&buffer, true, true);
    delete score;
    if (!writeOk) {
        return false;
    }

    buffer.seek(0);
    try {
        if (!midiFile.read(&buffer)) {
            return false;
        }
    } catch (...) {
        return false;
    }

    notes = collectMidiNotes(midiFile);
    return true;
}

bool MidiExportTimingTests::exportMscxXml(const QByteArray& mscxXml, MidiFile& midiFile, std::vector<ExportedMidiNote>& notes)
{
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        return false;
    }

    const QString path = tempDir.filePath("velocity_test.mscx");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(mscxXml) != mscxXml.size()) {
        return false;
    }
    file.close();

    MasterScore* score = compat::ScoreAccess::createMasterScoreWithBaseStyle(nullptr);
    score->setFileInfoProvider(std::make_shared<LocalFileInfoProvider>(path));
    if (!compat::loadMsczOrMscx(score, path, false)) {
        delete score;
        return false;
    }

    for (Score* s : score->scoreList()) {
        s->doLayout();
    }

    QBuffer buffer;
    if (!buffer.open(QIODevice::ReadWrite)) {
        delete score;
        return false;
    }

    ExportMidi exportMidi(score);
    const bool writeOk = exportMidi.write(&buffer, true, true);
    delete score;
    if (!writeOk) {
        return false;
    }

    buffer.seek(0);
    if (!midiFile.read(&buffer)) {
        return false;
    }

    notes = collectMidiNotes(midiFile);
    return true;
}

void MidiExportTimingTests::staccatoNotesUseAdaptiveBand()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_staccato_floor.mscx", midiFile, notes));

    std::vector<ExportedMidiNote> c4 = notesForPitch(notes, 60);
    std::vector<ExportedMidiNote> d4 = notesForPitch(notes, 62);
    std::vector<ExportedMidiNote> e4 = notesForPitch(notes, 64);
    std::vector<ExportedMidiNote> f4 = notesForPitch(notes, 65);

    QCOMPARE(static_cast<int>(c4.size()), 1);
    QCOMPARE(static_cast<int>(d4.size()), 1);
    QCOMPARE(static_cast<int>(e4.size()), 1);
    QCOMPARE(static_cast<int>(f4.size()), 1);

    QCOMPARE(c4.front().duration(), 120);
    QCOMPARE(d4.front().duration(), 60);
    QCOMPARE(e4.front().duration(), 30);
    QCOMPARE(f4.front().duration(), 3);
}

void MidiExportTimingTests::ordinarySixteenthStaccatoStaysShort()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_staccato_16th_contrast.mscx", midiFile, notes));

    std::vector<ExportedMidiNote> staccato = notesForPitch(notes, 60);
    std::vector<ExportedMidiNote> ordinary = notesForPitch(notes, 62);

    QCOMPARE(static_cast<int>(staccato.size()), 1);
    QCOMPARE(static_cast<int>(ordinary.size()), 1);

    QCOMPARE(staccato.front().duration(), 42);
    QVERIFY(ordinary.front().duration() > staccato.front().duration() * 2);
}

void MidiExportTimingTests::heldPitchRestrikesCloseActiveNote()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_held_pitch_restrike.mscx", midiFile, notes));

    std::vector<ExportedMidiNote> fSharp4 = notesForPitch(notes, 66);
    QCOMPARE(static_cast<int>(fSharp4.size()), 3);

    QCOMPARE(fSharp4[0].start, 0);
    QCOMPARE(fSharp4[0].end, 480);
    QCOMPARE(fSharp4[1].start, 480);
    QCOMPARE(fSharp4[1].duration(), 479);
    QCOMPARE(fSharp4[2].start, 960);
    QCOMPARE(fSharp4[2].duration(), 479);
    QVERIFY(hasNoteOffBeforeNoteOnAtTick(midiFile, 66, 480));
}

void MidiExportTimingTests::overlappingSamePitchRestrikesInsideHeldChord()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_overlapping_same_pitch_restrike.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> e4 = notesForPitch(notes, 64);
    std::vector<ExportedMidiNote> g4 = notesForPitch(notes, 67);
    std::vector<ExportedMidiNote> d5 = notesForPitch(notes, 74);
    QCOMPARE(static_cast<int>(e4.size()), 2);
    QCOMPARE(static_cast<int>(g4.size()), 2);
    QCOMPARE(static_cast<int>(d5.size()), 3);

    QCOMPARE(e4[0].start, 0);
    QCOMPARE(e4[0].end, 360);
    QCOMPARE(e4[0].offVelocity, 64);
    QCOMPARE(e4[1].start, 360);
    QCOMPARE(e4[1].duration(), 119);
    QCOMPARE(e4[1].offVelocity, 64);

    QCOMPARE(g4[0].start, 0);
    QCOMPARE(g4[0].end, 240);
    QCOMPARE(g4[0].offVelocity, 64);
    QCOMPARE(g4[1].start, 240);
    QCOMPARE(g4[1].duration(), 119);
    QCOMPARE(g4[1].offVelocity, 64);

    QCOMPARE(d5[0].start, 0);
    QCOMPARE(d5[0].end, 120);
    QCOMPARE(d5[0].offVelocity, 64);
    QCOMPARE(d5[1].start, 120);
    QCOMPARE(d5[1].duration(), 119);
    QCOMPARE(d5[1].offVelocity, 64);
    QCOMPARE(d5[2].start, 240);
    QCOMPARE(d5[2].duration(), 119);
    QCOMPARE(d5[2].offVelocity, 64);

    QVERIFY(hasNoteOffBeforeNoteOnAtTick(midiFile, 74, 120));
    QVERIFY(hasNoteOffBeforeNoteOnAtTick(midiFile, 67, 240));
    QVERIFY(hasNoteOffBeforeNoteOnAtTick(midiFile, 64, 360));
}

void MidiExportTimingTests::samePitchAcciaccaturaRestrikesAfterPreviousNote()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_acciaccatura_same_pitch_restrike.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> e4 = notesForPitch(notes, 64);
    std::vector<ExportedMidiNote> f4 = notesForPitch(notes, 65);
    QCOMPARE(static_cast<int>(e4.size()), 2);
    QCOMPARE(static_cast<int>(f4.size()), 1);

    // The slashed grace is crushed into 65 ms (62 ticks at 120 bpm), taken from the previous
    // note, and the written F stays on the beat.
    QCOMPARE(e4[0].start, 0);
    QCOMPARE(e4[0].end, 177);
    QCOMPARE(e4[0].offVelocity, 64);
    QCOMPARE(e4[1].start, 178);
    QCOMPARE(e4[1].end, 239);
    QCOMPARE(e4[1].offVelocity, 64);
    QCOMPARE(f4.front().start, 240);
    QCOMPARE(f4.front().offVelocity, 64);
    QCOMPARE(e4[0].end, e4[1].start - 1);
}

void MidiExportTimingTests::measureBoundaryAcciaccaturaGetsDistinctStartTick()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_acciaccatura_measure_boundary_same_pitch.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> e4 = notesForPitch(notes, 64);
    std::vector<ExportedMidiNote> f4 = notesForPitch(notes, 65);
    QCOMPARE(static_cast<int>(e4.size()), 2);
    QCOMPARE(static_cast<int>(f4.size()), 1);

    QCOMPARE(e4[0].start, 1200);
    QCOMPARE(e4[0].end, 1377);
    QCOMPARE(e4[0].offVelocity, 64);
    QCOMPARE(e4[1].start, 1378);
    QCOMPARE(e4[1].end, 1439);
    QCOMPARE(e4[1].offVelocity, 64);
    QCOMPARE(f4.front().start, 1440);
    QCOMPARE(f4.front().offVelocity, 64);
}

void MidiExportTimingTests::exactSameStartUnisonsMergeToLongestDuration()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_same_start_unison.mscx", midiFile, notes));

    std::vector<ExportedMidiNote> c4 = notesForPitch(notes, 60);
    QCOMPARE(static_cast<int>(c4.size()), 1);
    QCOMPARE(c4.front().start, 0);
    QCOMPARE(c4.front().end, 959);
}

void MidiExportTimingTests::ordinaryNonTrillNotesStaySingleEvents()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_ordinary_notes.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> c4 = notesForPitch(notes, 60);
    std::vector<ExportedMidiNote> d4 = notesForPitch(notes, 62);

    QCOMPARE(static_cast<int>(c4.size()), 1);
    QCOMPARE(static_cast<int>(d4.size()), 1);
    QCOMPARE(c4.front().start, 0);
    QCOMPARE(c4.front().end, 479);
    QCOMPARE(d4.front().start, 480);
    QCOMPARE(d4.front().end, 959);
}

void MidiExportTimingTests::playedGlissandoMarksGeneratedStepsAsNonvisual()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_played_chromatic_glissando.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));
    QCOMPARE(static_cast<int>(notes.size()), 13);

    std::vector<ExportedMidiNote> playedOrder = notes;
    std::sort(playedOrder.begin(), playedOrder.end(), [](const ExportedMidiNote& left, const ExportedMidiNote& right) {
        return std::tie(left.start, left.pitch, left.end) < std::tie(right.start, right.pitch, right.end);
    });

    QCOMPARE(playedOrder.front().pitch, 51);
    QCOMPARE(playedOrder.front().offVelocity, 64);
    for (int index = 1; index < 12; ++index) {
        QCOMPARE(playedOrder[index].pitch, 51 - index);
        QCOMPARE(playedOrder[index].offVelocity, 127);
    }
    QCOMPARE(playedOrder.back().pitch, 39);
    QCOMPARE(playedOrder.back().start, 960);
    QCOMPARE(playedOrder.back().offVelocity, 64);
}

void MidiExportTimingTests::basicTrillAlternatesWithSaneDurations()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_basic_line.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> trillNotes = notesForPitches(notes, { 60, 62 });
    QVERIFY(static_cast<int>(trillNotes.size()) >= 24);
    QVERIFY(static_cast<int>(trillNotes.size()) <= 34);

    for (size_t i = 1; i < std::min<size_t>(trillNotes.size(), 10); ++i) {
        QVERIFY(trillNotes[i].start > trillNotes[i - 1].start);
        QVERIFY(trillNotes[i].pitch != trillNotes[i - 1].pitch);
    }

    bool sawOrnamentNoteOff = false;
    for (const ExportedMidiNote& note : trillNotes) {
        QVERIFY(note.duration() >= 50);
        QVERIFY(note.duration() <= 140);
        if (note.pitch == 62 && note.offVelocity == 127) {
            sawOrnamentNoteOff = true;
        }
    }
    QVERIFY(sawOrnamentNoteOff);
}

void MidiExportTimingTests::fastTempoTrillAvoidsTinyArtifacts()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_fast_tempo.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> trillNotes = notesForPitches(notes, { 60, 62 });
    QVERIFY(static_cast<int>(trillNotes.size()) >= 10);
    QVERIFY(static_cast<int>(trillNotes.size()) <= 16);

    for (const ExportedMidiNote& note : trillNotes) {
        QVERIFY(note.duration() >= 100);
    }
}

void MidiExportTimingTests::slowTempoTrillStaysDenseEnough()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_slow_tempo.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> trillNotes = notesForPitches(notes, { 60, 62 });
    QVERIFY(static_cast<int>(trillNotes.size()) >= 70);
    QVERIFY(static_cast<int>(trillNotes.size()) <= 90);

    for (const ExportedMidiNote& note : trillNotes) {
        QVERIFY(note.duration() >= 16);
    }
}

void MidiExportTimingTests::tiedTrillContinuesAcrossTie()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_tied_span.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> trillNotes = notesForPitches(notes, { 60, 62 });
    QVERIFY(static_cast<int>(trillNotes.size()) >= 50);
    QVERIFY(static_cast<int>(trillNotes.size()) <= 68);

    int latestEnd = 0;
    for (const ExportedMidiNote& note : trillNotes) {
        latestEnd = std::max(latestEnd, note.end);
        QVERIFY(note.end < 3840);
    }
    QVERIFY(latestEnd > 3000);
}

void MidiExportTimingTests::trillBeforeFollowingNoteTerminatesCleanly()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_before_following_note.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> d4 = notesForPitch(notes, 62);
    auto following = std::find_if(d4.begin(), d4.end(), [](const ExportedMidiNote& note) {
        return note.start == 960;
    });
    QVERIFY(following != d4.end());
    QCOMPARE(following->duration(), 479);

    for (const ExportedMidiNote& note : d4) {
        if (note.start < 960) {
            QVERIFY(note.end < 960);
        }
    }
}

void MidiExportTimingTests::writtenGraceBeforeOrnamentExportsMidiEvents()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_grace_ornament_accidental_export.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> g4Grace = notesForPitchInRange(notes, 67, 0, 480);
    std::vector<ExportedMidiNote> a4Grace = notesForPitchInRange(notes, 69, 0, 480);
    QCOMPARE(static_cast<int>(g4Grace.size()), 1);
    QCOMPARE(static_cast<int>(a4Grace.size()), 1);
    QVERIFY(g4Grace.front().start < 480);
    QVERIFY(a4Grace.front().start < 480);
    QCOMPARE(g4Grace.front().offVelocity, 64);
    QCOMPARE(a4Grace.front().offVelocity, 64);
}

void MidiExportTimingTests::afterGraceTrillNotesRemainCanonicalNotes()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_after_grace_canonical.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> c4 = notesForPitchInRange(notes, 60, 0, 1920);
    std::vector<ExportedMidiNote> d4 = notesForPitchInRange(notes, 62, 0, 1920);

    QCOMPARE(countNotesWithOffVelocity(c4, 64), 2);
    QCOMPARE(countNotesWithOffVelocity(d4, 64), 1);
    QVERIFY(countNotesWithOffVelocity(c4, 127) >= 1);
    QVERIFY(countNotesWithOffVelocity(d4, 127) >= 1);
}

void MidiExportTimingTests::chordTrillUsesExplicitUpperOrnamentAccidental()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_grace_ornament_accidental_export.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> cSharp4 = notesForPitchInRange(notes, 61, 480, 960);
    std::vector<ExportedMidiNote> dNatural4 = notesForPitchInRange(notes, 62, 480, 960);
    QVERIFY(static_cast<int>(cSharp4.size()) >= 1);
    QCOMPARE(static_cast<int>(dNatural4.size()), 0);
}

void MidiExportTimingTests::mordentUsesExplicitLowerOrnamentAccidental()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_grace_ornament_accidental_export.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> cSharp4 = notesForPitchInRange(notes, 61, 1920, 2400);
    std::vector<ExportedMidiNote> cNatural4 = notesForPitchInRange(notes, 60, 1920, 2400);
    QCOMPARE(static_cast<int>(cSharp4.size()), 1);
    QCOMPARE(static_cast<int>(cNatural4.size()), 0);
}

void MidiExportTimingTests::turnUsesExplicitUpperAndLowerOrnamentAccidentals()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_grace_ornament_accidental_export.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> eFlat4 = notesForPitchInRange(notes, 63, 3840, 4320);
    std::vector<ExportedMidiNote> cSharp4 = notesForPitchInRange(notes, 61, 3840, 4320);
    std::vector<ExportedMidiNote> eNatural4 = notesForPitchInRange(notes, 64, 3840, 4320);
    std::vector<ExportedMidiNote> cNatural4 = notesForPitchInRange(notes, 60, 3840, 4320);
    QCOMPARE(static_cast<int>(eFlat4.size()), 1);
    QCOMPARE(static_cast<int>(cSharp4.size()), 1);
    QCOMPARE(static_cast<int>(eNatural4.size()), 0);
    QCOMPARE(static_cast<int>(cNatural4.size()), 0);
}

void MidiExportTimingTests::trillLineUsesExplicitUpperOrnamentAccidental()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_grace_ornament_accidental_export.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> eFlat4 = notesForPitchInRange(notes, 63, 5760, 7680);
    std::vector<ExportedMidiNote> eNatural4 = notesForPitchInRange(notes, 64, 5760, 7680);
    QVERIFY(static_cast<int>(eFlat4.size()) >= 4);
    QCOMPARE(static_cast<int>(eNatural4.size()), 0);
}

void MidiExportTimingTests::shortTrillMarksFirstTargetAttackAsLayoutNote()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_grace_ornament_accidental_export.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    std::vector<ExportedMidiNote> gSharp4 = notesForPitchInRange(notes, 68, 9600, 10080);
    std::vector<ExportedMidiNote> a4 = notesForPitchInRange(notes, 69, 9600, 10080);
    QCOMPARE(static_cast<int>(gSharp4.size()), 2);
    QCOMPARE(static_cast<int>(a4.size()), 1);

    QCOMPARE(gSharp4[0].offVelocity, 64);
    QCOMPARE(a4.front().offVelocity, 127);
    QCOMPARE(gSharp4[1].offVelocity, 127);
    QVERIFY(gSharp4[1].duration() > gSharp4[0].duration());
}

void MidiExportTimingTests::gameplayTrillsStartOnWrittenAnchorAndReturn()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_gameplay_trill_anchor_return.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const auto verifyTrill = [&notes](int startTick, int nextWrittenTick, int upperPitch, int followingPitch) {
        const std::vector<ExportedMidiNote> f4 = notesForPitchInRange(notes, 65, startTick, nextWrittenTick);
        const std::vector<ExportedMidiNote> upper = notesForPitchInRange(notes, upperPitch, startTick, nextWrittenTick);
        const std::vector<ExportedMidiNote> following = notesForPitchInRange(notes, followingPitch, nextWrittenTick,
                                                                              nextWrittenTick + 1);

        QCOMPARE(static_cast<int>(f4.size()), 2);
        QCOMPARE(static_cast<int>(upper.size()), 1);
        QCOMPARE(static_cast<int>(following.size()), 1);
        QCOMPARE(f4[0].start, startTick);
        QCOMPARE(f4[0].offVelocity, 64);
        QCOMPARE(upper.front().offVelocity, 127);
        QCOMPARE(f4[1].offVelocity, 127);
        QCOMPARE(following.front().offVelocity, 64);
        QVERIFY(upper.front().start > f4[0].start);
        QVERIFY(f4[1].start > upper.front().start);
        QVERIFY(f4[1].start < nextWrittenTick);
    };

    verifyTrill(0, 60, 67, 60);
    QCOMPARE(static_cast<int>(notesForPitchInRange(notes, 66, 0, 60).size()), 0);

    verifyTrill(1920, 1980, 67, 62);
    QCOMPARE(static_cast<int>(notesForPitchInRange(notes, 66, 1920, 1980).size()), 0);

    verifyTrill(3840, 3900, 66, 64);
    QCOMPARE(static_cast<int>(notesForPitchInRange(notes, 67, 3840, 3900).size()), 0);

    verifyTrill(5760, 5790, 67, 60);

    const std::vector<ExportedMidiNote> longAnchor = notesForPitchInRange(notes, 65, 7680, 8160);
    const std::vector<ExportedMidiNote> longUpper = notesForPitchInRange(notes, 67, 7680, 8160);
    QVERIFY(longAnchor.size() > longUpper.size());
    QVERIFY(longAnchor.size() > 2);
    QCOMPARE(longAnchor.front().start, 7680);
    QCOMPARE(longAnchor.front().offVelocity, 64);
    for (auto it = std::next(longAnchor.cbegin()); it != longAnchor.cend(); ++it) {
        QCOMPARE(it->offVelocity, 127);
    }
    for (const ExportedMidiNote& attack : longUpper) {
        QCOMPARE(attack.offVelocity, 127);
    }
    QVERIFY(longAnchor.back().start > longUpper.back().start);

    const std::vector<ExportedMidiNote> chordC = notesForPitchInRange(notes, 60, 9600, 10080);
    const std::vector<ExportedMidiNote> chordD = notesForPitchInRange(notes, 62, 9600, 10080);
    const std::vector<ExportedMidiNote> chordE = notesForPitchInRange(notes, 64, 9600, 10080);
    const std::vector<ExportedMidiNote> chordF = notesForPitchInRange(notes, 65, 9600, 10080);
    QCOMPARE(countNotesWithOffVelocity(chordC, 64), 1);
    QCOMPARE(countNotesWithOffVelocity(chordE, 64), 1);
    QVERIFY(countNotesWithOffVelocity(chordC, 127) >= 1);
    QVERIFY(countNotesWithOffVelocity(chordD, 127) >= 1);
    QVERIFY(countNotesWithOffVelocity(chordE, 127) >= 1);
    QVERIFY(countNotesWithOffVelocity(chordF, 127) >= 1);
    QCOMPARE(static_cast<int>(notesForPitchInRange(notes, 61, 9600, 10080).size()), 0);
}

void MidiExportTimingTests::gameplayTurnsStartOnWrittenAnchorAndReturn()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_gameplay_turn_anchor_return.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const auto verifyTurn = [&notes](int startTick, int endTick, const std::vector<int>& expectedPitches) {
        const std::vector<ExportedMidiNote> attacks = notesInRange(notes, startTick, endTick);
        QCOMPARE(static_cast<int>(attacks.size()), static_cast<int>(expectedPitches.size()));
        for (size_t i = 0; i < attacks.size(); ++i) {
            QCOMPARE(attacks[i].pitch, expectedPitches[i]);
            QCOMPARE(attacks[i].offVelocity, i == 0 ? 64 : 127);
        }
        QCOMPARE(attacks.front().start, startTick);
        QCOMPARE(attacks.front().pitch, expectedPitches.front());
        QCOMPARE(attacks.back().pitch, expectedPitches.back());
    };

    verifyTurn(0, 1920, { 72, 74, 72, 70, 72 });
    verifyTurn(1920, 3840, { 72, 70, 72, 74, 72 });
}

void MidiExportTimingTests::gameplayTremblementStartsOnWrittenAnchorAndReturn()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_gameplay_tremblement_anchor_return.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const std::vector<ExportedMidiNote> attacks = notesInRange(notes, 0, 1920);
    const std::vector<int> expectedPitches = { 52, 53, 52, 53, 52 };
    QCOMPARE(static_cast<int>(attacks.size()), static_cast<int>(expectedPitches.size()));
    for (size_t i = 0; i < attacks.size(); ++i) {
        QCOMPARE(attacks[i].pitch, expectedPitches[i]);
        QCOMPARE(attacks[i].offVelocity, i == 0 ? 64 : 127);
    }
    QCOMPARE(attacks.front().start, 0);
    QCOMPARE(attacks.front().pitch, 52);
    QCOMPARE(attacks.back().pitch, 52);
}

void MidiExportTimingTests::baroqueShortTrillStartsOnItsUpperNote()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_baroque_short_trill_upper_start.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    constexpr int measureTicks = 1920;

    // Upper, written, upper, written: the upper note takes the beat, the written note is the
    // second attack and the only one that keeps a normal note-off, and the group ends on the
    // written pitch where the next written note begins.
    const auto verifyUpperStart = [&notes](int startTick, int noteTicks, int writtenPitch, int upperPitch) {
        const std::vector<ExportedMidiNote> attacks = notesInRange(notes, startTick, startTick + noteTicks);
        const std::vector<int> expectedPitches = { upperPitch, writtenPitch, upperPitch, writtenPitch };
        QCOMPARE(static_cast<int>(attacks.size()), static_cast<int>(expectedPitches.size()));
        for (size_t i = 0; i < attacks.size(); ++i) {
            QCOMPARE(attacks[i].pitch, expectedPitches[i]);
            QCOMPARE(attacks[i].offVelocity, i == 1 ? 64 : 127);
            QVERIFY(attacks[i].duration() > 0);
            if (i > 0) {
                // Each attack follows the one before; a per-mille share of a very short note
                // can round a tick away.
                QVERIFY(attacks[i].start > attacks[i - 1].end);
                QVERIFY(attacks[i].start <= attacks[i - 1].end + 2);
            }
        }
        QCOMPARE(attacks.front().start, startTick);
        QVERIFY(attacks.back().end < startTick + noteTicks);
        QVERIFY(attacks.back().end >= startTick + noteTicks - 2);

        const std::vector<ExportedMidiNote> following = notesInRange(notes, startTick + noteTicks, startTick + noteTicks + 1);
        QCOMPARE(static_cast<int>(following.size()), 1);
        QCOMPARE(following.front().pitch, 72);
        QCOMPARE(following.front().offVelocity, 64);
    };

    // A quarter and an eighth at 120 bpm: thirty-second notes, and the last one holds the rest.
    verifyUpperStart(0, 480, 71, 72);
    const std::vector<ExportedMidiNote> quarter = notesInRange(notes, 0, 480);
    QCOMPARE(quarter[1].start, 60);
    QCOMPARE(quarter[2].start, 120);
    QCOMPARE(quarter[3].start, 180);

    verifyUpperStart(measureTicks, 240, 74, 76);
    const std::vector<ExportedMidiNote> eighth = notesInRange(notes, measureTicks, measureTicks + 240);
    QCOMPARE(eighth[1].start, measureTicks + 60);
    QCOMPARE(eighth[2].start, measureTicks + 120);
    QCOMPARE(eighth[3].start, measureTicks + 180);

    // A sixteenth has no room for thirty-seconds, so its four notes share it.
    verifyUpperStart(2 * measureTicks, 120, 71, 72);

    // A sixty-fourth is shorter than the ornament table allows; it still gets its four notes.
    verifyUpperStart(3 * measureTicks, 30, 71, 72);

    // A short trill with no style starts on the written note, as before.
    const std::vector<ExportedMidiNote> plain = notesInRange(notes, 4 * measureTicks, 4 * measureTicks + 240);
    QCOMPARE(static_cast<int>(plain.size()), 3);
    QCOMPARE(plain[0].pitch, 71);
    QCOMPARE(plain[0].start, 4 * measureTicks);
    QCOMPARE(plain[0].offVelocity, 64);
    QCOMPARE(plain[1].pitch, 72);
    QCOMPARE(plain[1].offVelocity, 127);
    QCOMPARE(plain[2].pitch, 71);
    QCOMPARE(plain[2].offVelocity, 127);

    // A tr marked Baroque is left as it was: published scores carry that mark and start on
    // the written note.
    const std::vector<ExportedMidiNote> trill = notesInRange(notes, 5 * measureTicks, 5 * measureTicks + 240);
    QVERIFY(trill.size() >= 3);
    QCOMPARE(trill.front().pitch, 71);
    QCOMPARE(trill.front().start, 5 * measureTicks);
    QCOMPARE(trill.front().offVelocity, 64);
    QCOMPARE(trill.back().pitch, 71);
    for (size_t i = 1; i < trill.size(); ++i) {
        QCOMPARE(trill[i].offVelocity, 127);
    }
}

void MidiExportTimingTests::acciaccaturaCrushesAtConstantLeadRegardlessOfWrittenValue()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_acciaccatura_crush_lead.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    // A slashed eighth before the F takes 65 ms (62 ticks at 120 bpm) from the previous quarter.
    const std::vector<ExportedMidiNote> e4 = notesForPitchInRange(notes, 64, 0, 480);
    const std::vector<ExportedMidiNote> d4Single = notesForPitchInRange(notes, 62, 0, 480);
    const std::vector<ExportedMidiNote> f4 = notesForPitchInRange(notes, 65, 480, 960);
    QCOMPARE(static_cast<int>(e4.size()), 1);
    QCOMPARE(static_cast<int>(d4Single.size()), 1);
    QCOMPARE(static_cast<int>(f4.size()), 1);
    QCOMPARE(e4.front().end, 417);
    QCOMPARE(d4Single.front().start, 418);
    QCOMPARE(d4Single.front().end, 479);
    QCOMPARE(d4Single.front().offVelocity, 64);
    QCOMPARE(f4.front().start, 480);

    // Two slashed graces take 65 ms each, in written order, and the written E stays on the beat.
    const std::vector<ExportedMidiNote> c4 = notesForPitchInRange(notes, 60, 480, 960);
    const std::vector<ExportedMidiNote> d4Pair = notesForPitchInRange(notes, 62, 480, 960);
    const std::vector<ExportedMidiNote> e4Main = notesForPitchInRange(notes, 64, 960, 1440);
    QCOMPARE(static_cast<int>(c4.size()), 1);
    QCOMPARE(static_cast<int>(d4Pair.size()), 1);
    QCOMPARE(static_cast<int>(e4Main.size()), 1);
    QCOMPARE(f4.front().end, 834);
    QCOMPARE(c4.front().start, 835);
    QCOMPARE(c4.front().end, 897);
    QCOMPARE(d4Pair.front().start, 898);
    QCOMPARE(d4Pair.front().end, 959);
    QCOMPARE(e4Main.front().start, 960);
    QCOMPARE(e4Main.front().end, 1439);
}

void MidiExportTimingTests::acciaccaturaBeforeLeapTakesMoreTime()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_acciaccatura_leap_lead.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    // The hand has to travel from B-flat 4 up to F6 (19 semitones), so the crush widens from
    // 65 ms to 125 ms (120 ticks at 120 bpm). The written F stays on the beat.
    const std::vector<ExportedMidiNote> c5 = notesForPitchInRange(notes, 72, 0, 480);
    const std::vector<ExportedMidiNote> bFlat4 = notesForPitchInRange(notes, 70, 0, 480);
    const std::vector<ExportedMidiNote> f6 = notesForPitchInRange(notes, 89, 480, 960);
    QCOMPARE(static_cast<int>(c5.size()), 1);
    QCOMPARE(static_cast<int>(bFlat4.size()), 1);
    QCOMPARE(static_cast<int>(f6.size()), 1);
    QCOMPARE(c5.front().end, 359);
    QCOMPARE(bFlat4.front().start, 360);
    QCOMPARE(bFlat4.front().end, 479);
    QCOMPARE(bFlat4.front().offVelocity, 64);
    QCOMPARE(f6.front().start, 480);
}

void MidiExportTimingTests::gracePairPlaysBeforeTheBeat()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_grace_pair_before_beat.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    // Two unslashed sixteenth graces before an eighth E are a pre-beat turn: each takes 65 ms
    // (62 ticks at 120 bpm) from the previous quarter, and the written E stays on the beat.
    const std::vector<ExportedMidiNote> g4 = notesForPitchInRange(notes, 67, 0, 480);
    const std::vector<ExportedMidiNote> e5Grace = notesForPitchInRange(notes, 76, 0, 480);
    const std::vector<ExportedMidiNote> f5Grace = notesForPitchInRange(notes, 77, 0, 480);
    const std::vector<ExportedMidiNote> e5Main = notesForPitchInRange(notes, 76, 480, 720);
    const std::vector<ExportedMidiNote> d5 = notesForPitchInRange(notes, 74, 720, 960);
    QCOMPARE(static_cast<int>(g4.size()), 1);
    QCOMPARE(static_cast<int>(e5Grace.size()), 1);
    QCOMPARE(static_cast<int>(f5Grace.size()), 1);
    QCOMPARE(static_cast<int>(e5Main.size()), 1);
    QCOMPARE(static_cast<int>(d5.size()), 1);
    QCOMPARE(g4.front().end, 354);
    QCOMPARE(e5Grace.front().start, 355);
    QCOMPARE(e5Grace.front().end, 417);
    QCOMPARE(e5Grace.front().offVelocity, 64);
    QCOMPARE(f5Grace.front().start, 418);
    QCOMPARE(f5Grace.front().end, 479);
    QCOMPARE(f5Grace.front().offVelocity, 64);
    QCOMPARE(e5Main.front().start, 480);
    QCOMPARE(e5Main.front().end, 719);
    QCOMPARE(d5.front().start, 720);
}

void MidiExportTimingTests::shortWrittenGracePlaysBeforeTheBeat()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_short_grace_before_beat.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    // A single unslashed grace written as a sixteenth is a short grace: it is crushed into
    // the previous note and the written C stays on the beat.
    const std::vector<ExportedMidiNote> e5 = notesForPitchInRange(notes, 76, 0, 480);
    const std::vector<ExportedMidiNote> d5Grace = notesForPitchInRange(notes, 74, 0, 480);
    const std::vector<ExportedMidiNote> c5 = notesForPitchInRange(notes, 72, 480, 720);
    const std::vector<ExportedMidiNote> b4 = notesForPitchInRange(notes, 71, 720, 960);
    QCOMPARE(static_cast<int>(e5.size()), 1);
    QCOMPARE(static_cast<int>(d5Grace.size()), 1);
    QCOMPARE(static_cast<int>(c5.size()), 1);
    QCOMPARE(static_cast<int>(b4.size()), 1);
    QCOMPARE(e5.front().end, 417);
    QCOMPARE(d5Grace.front().start, 418);
    QCOMPARE(d5Grace.front().end, 479);
    QCOMPARE(d5Grace.front().offVelocity, 64);
    QCOMPARE(c5.front().start, 480);
    QCOMPARE(c5.front().end, 719);
    QCOMPARE(b4.front().start, 720);

    // The same holds for a palette appoggiatura whose written value was shortened to a
    // sixteenth: the written value decides, not the palette item.
    const std::vector<ExportedMidiNote> a4 = notesForPitchInRange(notes, 69, 960, 1440);
    const std::vector<ExportedMidiNote> f5Grace = notesForPitchInRange(notes, 77, 960, 1440);
    const std::vector<ExportedMidiNote> e5Main = notesForPitchInRange(notes, 76, 1440, 1680);
    const std::vector<ExportedMidiNote> d5 = notesForPitchInRange(notes, 74, 1680, 1920);
    QCOMPARE(static_cast<int>(a4.size()), 1);
    QCOMPARE(static_cast<int>(f5Grace.size()), 1);
    QCOMPARE(static_cast<int>(e5Main.size()), 1);
    QCOMPARE(static_cast<int>(d5.size()), 1);
    QCOMPARE(a4.front().end, 1377);
    QCOMPARE(f5Grace.front().start, 1378);
    QCOMPARE(f5Grace.front().end, 1439);
    QCOMPARE(e5Main.front().start, 1440);
    QCOMPARE(e5Main.front().end, 1679);
    QCOMPARE(d5.front().start, 1680);
}

// Test value: Detects small notes before a chord being raised by an 8va that the score starts on the
// chord's main note, after them (Chopin, Ballade No. 3, bar 118), and an 8va that starts before its
// small notes no longer raising them.
void MidiExportTimingTests::graceNotesBeforeAnOttavaMarkedToStartAfterThemSoundAsWritten()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_ottava_start_after_grace_notes.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const auto pitchesStartingIn = [&notes](int startTick, int endTick) {
        std::vector<int> pitches;
        for (const ExportedMidiNote& note : notes) {
            if (note.start >= startTick && note.start < endTick) {
                pitches.push_back(note.pitch);
            }
        }
        std::sort(pitches.begin(), pitches.end());
        return pitches;
    };

    // Bar 1: the 8va is marked to start after the small notes C5 and E5, so they sound as
    // written before beat 2; the G5 it starts on sounds as G6, the small A5 after the G5 is
    // under the 8va (A6), and beat 3's G4 is past its end.
    QCOMPARE(pitchesStartingIn(0, 480), (std::vector<int> { 67, 72, 76 }));
    QCOMPARE(pitchesStartingIn(480, 960), (std::vector<int> { 91, 93 }));
    QCOMPARE(pitchesStartingIn(960, 1920), (std::vector<int> { 67 }));

    // Bar 2: the same notes under an unmarked 8va: the small notes before the G5 sound an octave up too.
    QCOMPARE(pitchesStartingIn(1920, 2400), (std::vector<int> { 67, 84, 88 }));
    QCOMPARE(pitchesStartingIn(2400, 2880), (std::vector<int> { 91, 93 }));
    QCOMPARE(pitchesStartingIn(2880, 3840), (std::vector<int> { 67 }));

    // The mark changes only what the small notes sound: both bars keep the same timing.
    const std::vector<ExportedMidiNote> markedC5 = notesForPitchInRange(notes, 72, 0, 480);
    const std::vector<ExportedMidiNote> unmarkedC5 = notesForPitchInRange(notes, 84, 1920, 2400);
    const std::vector<ExportedMidiNote> markedE5 = notesForPitchInRange(notes, 76, 0, 480);
    const std::vector<ExportedMidiNote> unmarkedE5 = notesForPitchInRange(notes, 88, 1920, 2400);
    QCOMPARE(static_cast<int>(markedC5.size()), 1);
    QCOMPARE(static_cast<int>(unmarkedC5.size()), 1);
    QCOMPARE(static_cast<int>(markedE5.size()), 1);
    QCOMPARE(static_cast<int>(unmarkedE5.size()), 1);
    QCOMPARE(markedC5.front().start + 1920, unmarkedC5.front().start);
    QCOMPARE(markedC5.front().end + 1920, unmarkedC5.front().end);
    QCOMPARE(markedE5.front().start + 1920, unmarkedE5.front().start);
    QCOMPARE(markedE5.front().end + 1920, unmarkedE5.front().end);
}

// Test value: Detects a short grace on the first chord of a score being squeezed into zero
// length at tick 0, which wrote its note-off before its note-on and failed the export.
void MidiExportTimingTests::shortGraceAtScoreStartPlaysOnTheBeat()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_grace_before_beat_at_score_start.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));
    for (const ExportedMidiNote& note : notes) {
        QVERIFY(note.duration() > 0);
    }

    // Nothing sounds before the first chord, so the slashed G has no time to take before the
    // beat. It keeps its 65 ms crush but starts on the beat, and the written C follows it
    // 61 ticks later (the crush in whole thousandths of the written quarter at 120 bpm).
    const std::vector<ExportedMidiNote> g4Grace = notesForPitchInRange(notes, 67, 0, 480);
    const std::vector<ExportedMidiNote> c5 = notesForPitchInRange(notes, 72, 0, 480);
    QCOMPARE(static_cast<int>(g4Grace.size()), 1);
    QCOMPARE(static_cast<int>(c5.size()), 1);
    QCOMPARE(g4Grace.front().start, 0);
    QCOMPARE(g4Grace.front().end, 60);
    QCOMPARE(g4Grace.front().offVelocity, 64);
    QCOMPARE(c5.front().start, 61);
    QCOMPARE(c5.front().end, 416);
    QCOMPARE(c5.front().offVelocity, 64);

    // The next slashed grace has the C to take its time from, so it plays before the beat as
    // usual and the written D stays on the beat.
    const std::vector<ExportedMidiNote> b4Grace = notesForPitchInRange(notes, 71, 0, 480);
    const std::vector<ExportedMidiNote> d5 = notesForPitchInRange(notes, 74, 480, 960);
    QCOMPARE(static_cast<int>(b4Grace.size()), 1);
    QCOMPARE(static_cast<int>(d5.size()), 1);
    QCOMPARE(b4Grace.front().start, 418);
    QCOMPARE(b4Grace.front().end, 479);
    QCOMPARE(d5.front().start, 480);

    // A pair of graces at the start keeps its order and spacing: the first grace on the beat,
    // each grace 65 ms, and the written G after both.
    const std::vector<ExportedMidiNote> e3Grace = notesForPitchInRange(notes, 52, 0, 960);
    const std::vector<ExportedMidiNote> f3Grace = notesForPitchInRange(notes, 53, 0, 960);
    const std::vector<ExportedMidiNote> g3 = notesForPitchInRange(notes, 55, 0, 960);
    QCOMPARE(static_cast<int>(e3Grace.size()), 1);
    QCOMPARE(static_cast<int>(f3Grace.size()), 1);
    QCOMPARE(static_cast<int>(g3.size()), 1);
    QCOMPARE(e3Grace.front().start, 0);
    QCOMPARE(e3Grace.front().end, 61);
    QCOMPARE(f3Grace.front().start, 62);
    QCOMPARE(f3Grace.front().end, 123);
    QCOMPARE(g3.front().start, 124);
    QCOMPARE(g3.front().end, 958);
    QCOMPARE(e3Grace.front().offVelocity, 64);
    QCOMPARE(f3Grace.front().offVelocity, 64);

    // A grace whose stored play events give it no length of its own, as MusicXML import can
    // write, is placed the same way. The octave leap widens its crush to 90 ms (86 ticks).
    const std::vector<ExportedMidiNote> c3Grace = notesForPitchInRange(notes, 48, 0, 960);
    const std::vector<ExportedMidiNote> c2 = notesForPitchInRange(notes, 36, 0, 960);
    QCOMPARE(static_cast<int>(c3Grace.size()), 1);
    QCOMPARE(static_cast<int>(c2.size()), 1);
    QCOMPARE(c3Grace.front().start, 0);
    QCOMPARE(c3Grace.front().end, 85);
    QCOMPARE(c3Grace.front().offVelocity, 64);
    QCOMPARE(c2.front().start, 86);
    QCOMPARE(c2.front().end, 958);
}

void MidiExportTimingTests::appoggiaturaTakesHalfOfTheWrittenNote()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_appoggiatura_half_value.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    // A written-eighth appoggiatura before an eighth takes half: the C is a sixteenth on the
    // beat and the written B is the second sixteenth, ending where it is written.
    const std::vector<ExportedMidiNote> c5 = notesForPitchInRange(notes, 72, 0, 480);
    const std::vector<ExportedMidiNote> b4 = notesForPitchInRange(notes, 71, 0, 480);
    const std::vector<ExportedMidiNote> a4 = notesForPitchInRange(notes, 69, 0, 480);
    QCOMPARE(static_cast<int>(c5.size()), 1);
    QCOMPARE(static_cast<int>(b4.size()), 1);
    QCOMPARE(static_cast<int>(a4.size()), 1);
    QCOMPARE(c5.front().start, 0);
    QCOMPARE(c5.front().end, 119);
    QCOMPARE(c5.front().offVelocity, 64);
    QCOMPARE(b4.front().start, 120);
    QCOMPARE(b4.front().end, 239);
    QCOMPARE(b4.front().offVelocity, 64);
    QCOMPARE(a4.front().start, 240);

    // Before a dotted quarter the written eighth is shorter than two thirds, so it keeps its
    // written value and the dotted note ends where it is written.
    const std::vector<ExportedMidiNote> d5 = notesForPitchInRange(notes, 74, 1920, 2640);
    const std::vector<ExportedMidiNote> c5Dotted = notesForPitchInRange(notes, 72, 1920, 2640);
    const std::vector<ExportedMidiNote> b4Next = notesForPitchInRange(notes, 71, 2640, 2880);
    QCOMPARE(static_cast<int>(d5.size()), 1);
    QCOMPARE(static_cast<int>(c5Dotted.size()), 1);
    QCOMPARE(static_cast<int>(b4Next.size()), 1);
    QCOMPARE(d5.front().start, 1920);
    QVERIFY(d5.front().end >= 2157 && d5.front().end <= 2159);
    QVERIFY(c5Dotted.front().start >= 2158 && c5Dotted.front().start <= 2160);
    QVERIFY(c5Dotted.front().end >= 2637 && c5Dotted.front().end <= 2639);
    QCOMPARE(b4Next.front().start, 2640);
}

void MidiExportTimingTests::trillEndsOnWrittenNoteWithoutGeneratedTurn()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_closing_turn.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const std::vector<ExportedMidiNote> trill = notesInRange(notes, 0, 960);
    QVERIFY(static_cast<int>(trill.size()) >= 10);
    QVERIFY(static_cast<int>(trill.size()) <= 14);

    // The written note is the scored first attack; everything after it is ornament playback.
    QCOMPARE(trill.front().pitch, 72);
    QCOMPARE(trill.front().start, 0);
    QCOMPARE(trill.front().offVelocity, 64);
    for (size_t i = 1; i < trill.size(); ++i) {
        QCOMPARE(trill[i].offVelocity, 127);
        QVERIFY(trill[i].start > trill[i - 1].start);
        QVERIFY(trill[i].pitch != trill[i - 1].pitch);
    }

    // No closing turn is generated: the alternation simply comes home to the written note,
    // which holds until the next written note.
    for (const ExportedMidiNote& note : trill) {
        QVERIFY(note.pitch == 72 || note.pitch == 74);
    }
    QCOMPARE(trill[trill.size() - 2].pitch, 74);
    QCOMPARE(trill.back().pitch, 72);
    QVERIFY(trill.back().end < 960);
    QVERIFY(trill.back().end >= 940);
    QVERIFY(trill.back().duration() > trill[trill.size() - 2].duration());

    const std::vector<ExportedMidiNote> following = notesForPitchInRange(notes, 71, 960, 961);
    QCOMPARE(static_cast<int>(following.size()), 1);
    QCOMPARE(following.front().duration(), 479);
    QCOMPARE(following.front().offVelocity, 64);
}

void MidiExportTimingTests::writtenAfterGraceTurnPlaysAtTrillSpeed()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_trill_written_after_grace_turn.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const std::vector<ExportedMidiNote> span = notesInRange(notes, 0, 960);
    QVERIFY(static_cast<int>(span.size()) >= 10);

    // The two written after-grace notes are the closing turn: written notes, in written order,
    // each one trill step long, ending where the trilled note ends.
    std::vector<ExportedMidiNote> written;
    for (const ExportedMidiNote& note : span) {
        if (note.offVelocity == 64 && note.start > 0) {
            written.push_back(note);
        }
    }
    QCOMPARE(static_cast<int>(written.size()), 2);
    QCOMPARE(written[0].pitch, 71);
    QCOMPARE(written[1].pitch, 72);
    QVERIFY(written[0].start > 700);
    QVERIFY(written[1].start > written[0].start);
    QVERIFY(written[1].end < 960);
    QVERIFY(written[0].duration() >= 60 && written[0].duration() <= 110);
    QVERIFY(written[1].duration() >= 60 && written[1].duration() <= 110);

    // No generated turn is added; the alternation ends on the written note and hands over to
    // the written turn.
    ExportedMidiNote lastGenerated = span.front();
    for (const ExportedMidiNote& note : span) {
        QVERIFY(!(note.pitch == 71 && note.offVelocity == 127));
        if (note.offVelocity == 127 && note.start >= lastGenerated.start) {
            lastGenerated = note;
        }
    }
    QCOMPARE(lastGenerated.pitch, 72);
    QVERIFY(lastGenerated.end < written[0].start);
}

void MidiExportTimingTests::verbalExpressionAndSameStaffPolyphonySeparateMelodyFromTriplets()
{
    const QByteArray xml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <Staff id="2"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <clef staff="2">F</clef>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Expression><text>sempre pianissimo e senza sordini</text></Expression>
          <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes><baseNote>eighth</baseNote></Tuplet>
          <Chord><durationType>eighth</durationType><Note><pitch>56</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>61</pitch><tpc>21</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <endTuplet/>
          <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes><baseNote>eighth</baseNote></Tuplet>
          <Chord><durationType>eighth</durationType><Note><pitch>56</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>61</pitch><tpc>21</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <endTuplet/>
          <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes><baseNote>eighth</baseNote></Tuplet>
          <Chord><durationType>eighth</durationType><Note><pitch>56</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>61</pitch><tpc>21</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <endTuplet/>
          <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes><baseNote>eighth</baseNote></Tuplet>
          <Chord><durationType>eighth</durationType><Note><pitch>56</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>61</pitch><tpc>21</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <endTuplet/>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Dynamic><subtype>pp</subtype><velocity>33</velocity></Dynamic>
          <Chord><durationType>half</durationType><dots>1</dots><Note><pitch>68</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>68</pitch><tpc>22</tpc></Note></Chord>
        </voice>
        <voice>
          <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes><baseNote>eighth</baseNote></Tuplet>
          <Chord><durationType>eighth</durationType><Note><pitch>56</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>61</pitch><tpc>21</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <endTuplet/>
          <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes><baseNote>eighth</baseNote></Tuplet>
          <Chord><durationType>eighth</durationType><Note><pitch>56</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>61</pitch><tpc>21</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <endTuplet/>
          <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes><baseNote>eighth</baseNote></Tuplet>
          <Chord><durationType>eighth</durationType><Note><pitch>56</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>61</pitch><tpc>21</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <endTuplet/>
          <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes><baseNote>eighth</baseNote></Tuplet>
          <Chord><durationType>eighth</durationType><Note><pitch>56</pitch><tpc>22</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>61</pitch><tpc>21</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <endTuplet/>
        </voice>
      </Measure>
    </Staff>
    <Staff id="2">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Chord><durationType>whole</durationType><Note><pitch>37</pitch><tpc>21</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>whole</durationType><Note><pitch>37</pitch><tpc>21</tpc></Note></Chord>
        </voice>
      </Measure>
    </Staff>
  </Score>
</museScore>
)xml";

    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportMscxXml(xml, midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    // Bar 1 starts in pp (Band 1: 31..60) from verbal expression; no mf (80) -> pp (33) cliff.
    const std::vector<ExportedMidiNote> bar1 = notesInRange(notes, 0, 1920);
    QVERIFY(bar1.size() >= 13);
    for (const ExportedMidiNote& n : bar1) {
        QVERIFY2(n.onVelocity >= 31 && n.onVelocity <= 60,
                 qPrintable(QString("Bar 1 note pitch=%1 vel=%2 outside Band 1").arg(n.pitch).arg(n.onVelocity)));
    }

    // Bar 2: Voice 1 melody (pitch 68) sings clearly above Voice 2 triplets (56, 61, 64), both in Band 1.
    const std::vector<ExportedMidiNote> melody = notesForPitchInRange(notes, 68, 1920, 3840);
    const std::vector<ExportedMidiNote> bar2Notes = notesInRange(notes, 1920, 3840);
    QCOMPARE(static_cast<int>(melody.size()), 2);

    int tripletSum = 0;
    int tripletCount = 0;
    for (const ExportedMidiNote& n : bar2Notes) {
        QVERIFY(n.onVelocity >= 31 && n.onVelocity <= 60);
        if (n.pitch == 56 || n.pitch == 61 || n.pitch == 64) {
            tripletSum += n.onVelocity;
            ++tripletCount;
        }
    }
    QCOMPARE(tripletCount, 12);
    const double tripletMean = static_cast<double>(tripletSum) / static_cast<double>(tripletCount);
    for (const ExportedMidiNote& m : melody) {
        const double separation = static_cast<double>(m.onVelocity) - tripletMean;
        QVERIFY2(separation >= 10.0 && separation <= 20.0,
                 qPrintable(QString("Melody %1 vs triplet mean %2").arg(m.onVelocity).arg(tripletMean)));
    }
}

void MidiExportTimingTests::contextualSforzandoAndMarcatoProjectWithoutSpikingOrCorruptingBaseline()
{
    const QByteArray xml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Dynamic><subtype>p</subtype><velocity>96</velocity></Dynamic>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Dynamic><subtype>sf</subtype><velocity>112</velocity></Dynamic>
          <Chord>
            <durationType>quarter</durationType>
            <Articulation><subtype>articMarcatoAbove</subtype></Articulation>
            <Note><pitch>62</pitch><tpc>16</tpc></Note>
          </Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>65</pitch><tpc>13</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>quarter</durationType><Note><pitch>67</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>69</pitch><tpc>17</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>71</pitch><tpc>19</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>72</pitch><tpc>14</tpc></Note></Chord>
        </voice>
      </Measure>
    </Staff>
  </Score>
</museScore>
)xml";

    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportMscxXml(xml, midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const std::vector<ExportedMidiNote> c4 = notesForPitchInRange(notes, 60, 0, 480);
    const std::vector<ExportedMidiNote> d4 = notesForPitchInRange(notes, 62, 480, 960);
    const std::vector<ExportedMidiNote> following = notesInRange(notes, 960, 3840);
    QCOMPARE(static_cast<int>(c4.size()), 1);
    QCOMPARE(static_cast<int>(d4.size()), 1);
    QCOMPARE(static_cast<int>(following.size()), 6);

    // Corrupt legacy XML <velocity>96</velocity> on <Dynamic><subtype>p</subtype> is ignored.
    QVERIFY(c4.front().onVelocity >= 31 && c4.front().onVelocity <= 60);

    // sf + marcato in p projects cleanly (~68..82) instead of saturating to 127.
    QVERIFY2(d4.front().onVelocity >= 68 && d4.front().onVelocity <= 84,
             qPrintable(QString("sf+marcato velocity was %1").arg(d4.front().onVelocity)));

    // Immediate restoration of p baseline for all subsequent notes.
    for (const ExportedMidiNote& n : following) {
        QVERIFY2(n.onVelocity >= 31 && n.onVelocity <= 60,
                 qPrintable(QString("Post-sf note pitch=%1 vel=%2 did not restore p").arg(n.pitch).arg(n.onVelocity)));
    }
}

void MidiExportTimingTests::chainedDecrescendoHairpinsNeverCollapseWhileCircledTipTapersAlNiente()
{
    const QByteArray xml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Dynamic><subtype>p</subtype><velocity>49</velocity></Dynamic>
          <Spanner type="HairPin"><HairPin><subtype>1</subtype></HairPin><next><location><measures>1</measures></location></next></Spanner>
          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>59</pitch><tpc>19</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Spanner type="HairPin"><prev><location><measures>-1</measures></location></prev></Spanner>
          <Spanner type="HairPin"><HairPin><subtype>1</subtype></HairPin><next><location><measures>1</measures></location></next></Spanner>
          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>59</pitch><tpc>19</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Spanner type="HairPin"><prev><location><measures>-1</measures></location></prev></Spanner>
          <Spanner type="HairPin"><HairPin><subtype>1</subtype></HairPin><next><location><measures>1</measures></location></next></Spanner>
          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>59</pitch><tpc>19</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Spanner type="HairPin"><prev><location><measures>-1</measures></location></prev></Spanner>
          <Spanner type="HairPin"><HairPin><subtype>1</subtype></HairPin><next><location><measures>1</measures></location></next></Spanner>
          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>59</pitch><tpc>19</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Spanner type="HairPin"><prev><location><measures>-1</measures></location></prev></Spanner>
          <Spanner type="HairPin"><HairPin><subtype>1</subtype><hairpinCircledTip>1</hairpinCircledTip></HairPin><next><location><fractions>3/4</fractions></location></next></Spanner>
          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Spanner type="HairPin"><prev><location><fractions>-3/4</fractions></location></prev></Spanner>
          <Chord><durationType>quarter</durationType><Note><pitch>59</pitch><tpc>19</tpc></Note></Chord>
        </voice>
      </Measure>
    </Staff>
  </Score>
</museScore>
)xml";

    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportMscxXml(xml, midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const std::vector<ExportedMidiNote> bars1To4 = notesInRange(notes, 0, 4 * 1920);
    QCOMPARE(static_cast<int>(bars1To4.size()), 16);
    for (const ExportedMidiNote& n : bars1To4) {
        QVERIFY2(n.onVelocity >= 33,
                 qPrintable(QString("Chained dim collapsed to %1").arg(n.onVelocity)));
    }

    // Bar 5 uses hairpinCircledTip (al niente), tapering into 26..30 (never 1).
    const std::vector<ExportedMidiNote> bar5Last = notesForPitchInRange(notes, 59, 4 * 1920 + 1440, 5 * 1920);
    QCOMPARE(static_cast<int>(bar5Last.size()), 1);
    QVERIFY2(bar5Last.front().onVelocity >= 26 && bar5Last.front().onVelocity <= 30,
             qPrintable(QString("Al niente end note velocity was %1").arg(bar5Last.front().onVelocity)));
}

void MidiExportTimingTests::sameTickGrandStaffDynamicsDoNotOverwriteEachOther()
{
    const QByteArray xml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <Staff id="2"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <clef staff="2">F</clef>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Dynamic><subtype>f</subtype><velocity>96</velocity></Dynamic>
          <Chord><durationType>quarter</durationType><Note><pitch>72</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>74</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>76</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>77</pitch><tpc>13</tpc></Note></Chord>
        </voice>
      </Measure>
    </Staff>
    <Staff id="2">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Dynamic><subtype>p</subtype><velocity>49</velocity></Dynamic>
          <Chord><durationType>quarter</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>50</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>52</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>53</pitch><tpc>13</tpc></Note></Chord>
        </voice>
      </Measure>
    </Staff>
  </Score>
</museScore>
)xml";

    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportMscxXml(xml, midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const std::vector<ExportedMidiNote> rh = notesForPitches(notes, { 72, 74, 76, 77 });
    const std::vector<ExportedMidiNote> lh = notesForPitches(notes, { 48, 50, 52, 53 });
    QCOMPARE(static_cast<int>(rh.size()), 4);
    QCOMPARE(static_cast<int>(lh.size()), 4);

    int rhMax = 0;
    for (const ExportedMidiNote& n : rh) {
        QVERIFY2(n.onVelocity >= 84 && n.onVelocity <= 98,
                 qPrintable(QString("RH f velocity was %1").arg(n.onVelocity)));
        rhMax = std::max(rhMax, n.onVelocity);
    }
    QVERIFY2(rhMax >= 91, qPrintable(QString("RH f peak was %1").arg(rhMax)));
    for (const ExportedMidiNote& n : lh) {
        QVERIFY2(n.onVelocity >= 31 && n.onVelocity <= 60,
                 qPrintable(QString("LH p velocity was %1").arg(n.onVelocity)));
    }
}

void MidiExportTimingTests::unmarkedPassageShapesDynamicsDeterministicallyAndTrillsDoNotInheritAccent()
{
    const QByteArray xml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Chord><durationType>eighth</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>67</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>72</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>74</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>71</pitch><tpc>19</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>67</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>eighth</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord>
            <durationType>half</durationType>
            <Articulation><subtype>articMarcatoAbove</subtype></Articulation>
            <Ornament><subtype>ornamentTrill</subtype></Ornament>
            <Note><pitch>72</pitch><tpc>14</tpc></Note>
          </Chord>
          <Rest><durationType>half</durationType></Rest>
        </voice>
      </Measure>
    </Staff>
  </Score>
</museScore>
)xml";

    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportMscxXml(xml, midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    const std::vector<ExportedMidiNote> bar1 = notesInRange(notes, 0, 1920);
    QCOMPARE(static_cast<int>(bar1.size()), 8);
    std::set<int> distinctVels;
    int bar1Min = 127;
    int bar1Max = 0;
    for (const ExportedMidiNote& n : bar1) {
        QVERIFY2(n.onVelocity >= 61 && n.onVelocity <= 90,
                 qPrintable(QString("Unmarked velocity %1 outside Band 2").arg(n.onVelocity)));
        distinctVels.insert(n.onVelocity);
        bar1Min = std::min(bar1Min, n.onVelocity);
        bar1Max = std::max(bar1Max, n.onVelocity);
    }
    QVERIFY(distinctVels.size() >= 3);
    QVERIFY(bar1Max - bar1Min >= 4);

    // Trill in Bar 2: principal written attack gets marcato accent, generated sub-notes (offVelocity == 127) do not.
    const std::vector<ExportedMidiNote> bar2 = notesInRange(notes, 1920, 3840);
    QVERIFY(bar2.size() >= 4);
    QCOMPARE(bar2.front().offVelocity, 64);
    QVERIFY2(bar2.front().onVelocity >= 86,
             qPrintable(QString("Principal marcato+trill note velocity was %1").arg(bar2.front().onVelocity)));
    std::set<int> trillSubVels;
    for (size_t i = 1; i < bar2.size(); ++i) {
        QCOMPARE(bar2[i].offVelocity, 127);
        QVERIFY2(bar2[i].onVelocity <= 78,
                 qPrintable(QString("Generated trill sub-note inherited accent: %1").arg(bar2[i].onVelocity)));
        trillSubVels.insert(bar2[i].onVelocity);
    }
    QVERIFY(trillSubVels.size() >= 2);
}

void MidiExportTimingTests::voltaRestorationAndAppoggiaturaPhrasing()
{
    const QByteArray xml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Dynamic><subtype>p</subtype><velocity>49</velocity></Dynamic>
          <Chord><durationType>half</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>half</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <endRepeat>2</endRepeat>
        <voice>
          <Spanner type="Volta">
            <Volta>
              <endHookType>1</endHookType>
              <beginText>1.</beginText>
              <endings>1</endings>
            </Volta>
            <next><location><measures>1</measures></location></next>
          </Spanner>
          <Dynamic><subtype>f</subtype><velocity>96</velocity></Dynamic>
          <Chord><durationType>whole</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Spanner type="Volta"><prev><location><measures>-1</measures></location></prev></Spanner>
          <Spanner type="Volta">
            <Volta>
              <beginText>2.</beginText>
              <endings>2</endings>
            </Volta>
            <next><location><measures>1</measures></location></next>
          </Spanner>
          <Chord>
            <durationType>eighth</durationType>
            <appoggiatura/>
            <Note><pitch>67</pitch><tpc>15</tpc></Note>
          </Chord>
          <Chord>
            <durationType>quarter</durationType>
            <Note><pitch>65</pitch><tpc>13</tpc></Note>
          </Chord>
          <Chord>
            <durationType>eighth</durationType>
            <acciaccatura/>
            <Note><pitch>71</pitch><tpc>19</tpc></Note>
          </Chord>
          <Chord>
            <durationType>quarter</durationType>
            <Note><pitch>69</pitch><tpc>17</tpc></Note>
          </Chord>
          <Rest><durationType>half</durationType></Rest>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Spanner type="Volta"><prev><location><measures>-1</measures></location></prev></Spanner>
          <Rest><durationType>measure</durationType><duration>4/4</duration></Rest>
        </voice>
      </Measure>
    </Staff>
  </Score>
</museScore>
)xml";

    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportMscxXml(xml, midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    // Unwound ticks: Bar 1 (0..1920) -> Bar 2 1st ending (1920..3840, f) ->
    // Bar 1 repeat (3840..5760, p) -> Bar 3 2nd ending (5760..7680, restored to p!).
    const std::vector<ExportedMidiNote> ending2 = notesInRange(notes, 5760, 7680);
    QCOMPARE(static_cast<int>(ending2.size()), 4);
    for (const ExportedMidiNote& n : ending2) {
        QVERIFY2(n.onVelocity >= 31 && n.onVelocity <= 60,
                 qPrintable(QString("2nd ending note pitch=%1 vel=%2 stuck in f").arg(n.pitch).arg(n.onVelocity)));
    }

    const std::vector<ExportedMidiNote> appogg = notesForPitchInRange(notes, 67, 5760, 7680);
    const std::vector<ExportedMidiNote> appoggMain = notesForPitchInRange(notes, 65, 5760, 7680);
    const std::vector<ExportedMidiNote> acciacc = notesForPitchInRange(notes, 71, 5760, 7680);
    const std::vector<ExportedMidiNote> acciaccMain = notesForPitchInRange(notes, 69, 5760, 7680);
    QCOMPARE(static_cast<int>(appogg.size()), 1);
    QCOMPARE(static_cast<int>(appoggMain.size()), 1);
    QCOMPARE(static_cast<int>(acciacc.size()), 1);
    QCOMPARE(static_cast<int>(acciaccMain.size()), 1);

    // Long appoggiatura leans expressively; short acciaccatura is lighter than its parent note.
    QVERIFY(appogg.front().onVelocity >= appoggMain.front().onVelocity);
    QVERIFY(acciacc.front().onVelocity < acciaccMain.front().onVelocity);
}

void MidiExportTimingTests::briefForteIslandInQuietContextIsModeratedWhileSustainedForteProjects()
{
    // Part A: 1-bar <Dynamic>f</Dynamic> island in Bar 2 surrounded by p in Bar 1 & Bar 3.
    const QByteArray islandXml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Dynamic><subtype>p</subtype><velocity>49</velocity></Dynamic>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>65</pitch><tpc>13</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Dynamic><subtype>f</subtype><velocity>96</velocity></Dynamic>
          <Chord><durationType>quarter</durationType><Note><pitch>67</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>69</pitch><tpc>17</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>71</pitch><tpc>19</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>72</pitch><tpc>14</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Dynamic><subtype>p</subtype><velocity>49</velocity></Dynamic>
          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>
        </voice>
      </Measure>
    </Staff>
  </Score>
</museScore>
)xml";

    MidiFile islandMidi;
    std::vector<ExportedMidiNote> islandNotes;
    QVERIFY(exportMscxXml(islandXml, islandMidi, islandNotes));
    QVERIFY(hasBalancedNotePairs(islandMidi));

    const std::vector<ExportedMidiNote> bar2 = notesInRange(islandNotes, 1920, 3840);
    QCOMPARE(static_cast<int>(bar2.size()), 4);
    for (const ExportedMidiNote& n : bar2) {
        QVERIFY2(n.onVelocity <= 89,
                 qPrintable(QString("Brief 1-bar f island spiked to %1").arg(n.onVelocity)));
        QVERIFY2(n.onVelocity >= 64,
                 qPrintable(QString("Brief 1-bar f island too quiet: %1").arg(n.onVelocity)));
    }

    // Part B: 4-bar sustained <Dynamic>f</Dynamic> section (RH melody + LH chords) after p Bar 1.
    const QByteArray sustainedXml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <Staff id="2"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <clef staff="2">F</clef>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Dynamic><subtype>p</subtype><velocity>49</velocity></Dynamic>
          <Chord><durationType>whole</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Dynamic><subtype>f</subtype><velocity>96</velocity></Dynamic>
          <Chord><durationType>quarter</durationType><Note><pitch>72</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>74</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>76</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>77</pitch><tpc>13</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>quarter</durationType><Note><pitch>79</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>77</pitch><tpc>13</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>76</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>74</pitch><tpc>16</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>quarter</durationType><Note><pitch>72</pitch><tpc>14</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>74</pitch><tpc>16</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>76</pitch><tpc>18</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>79</pitch><tpc>15</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>whole</durationType><Note><pitch>72</pitch><tpc>14</tpc></Note></Chord>
        </voice>
      </Measure>
    </Staff>
    <Staff id="2">
      <Measure>
        <voice>
          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
          <Chord><durationType>whole</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>quarter</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>52</pitch><tpc>18</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>53</pitch><tpc>13</tpc></Note><Note><pitch>57</pitch><tpc>17</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>quarter</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>53</pitch><tpc>13</tpc></Note><Note><pitch>57</pitch><tpc>17</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>50</pitch><tpc>16</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>quarter</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>50</pitch><tpc>16</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
          <Chord><durationType>quarter</durationType><Note><pitch>43</pitch><tpc>15</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
        </voice>
      </Measure>
      <Measure>
        <voice>
          <Chord><durationType>whole</durationType><Note><pitch>48</pitch><tpc>14</tpc></Note><Note><pitch>55</pitch><tpc>15</tpc></Note></Chord>
        </voice>
      </Measure>
    </Staff>
  </Score>
</museScore>
)xml";

    MidiFile sustainedMidi;
    std::vector<ExportedMidiNote> sustainedNotes;
    QVERIFY(exportMscxXml(sustainedXml, sustainedMidi, sustainedNotes));
    QVERIFY(hasBalancedNotePairs(sustainedMidi));

    const std::vector<ExportedMidiNote> fSection = notesInRange(sustainedNotes, 1920, 5 * 1920);
    int rhMax = 0;
    for (const ExportedMidiNote& n : fSection) {
        if (n.pitch >= 72) {
            rhMax = std::max(rhMax, n.onVelocity);
        } else {
            QVERIFY2(n.onVelocity < 88,
                     qPrintable(QString("Subordinate LH chord note pitch=%1 inflated to %2").arg(n.pitch).arg(n.onVelocity)));
        }
    }
    QVERIFY2(rhMax >= 90, qPrintable(QString("Sustained f RH melody peak was %1").arg(rhMax)));
}

void MidiExportTimingTests::unmarkedSixteenMeasureMelodyShapesFourBarPhraseArches()
{
    QByteArray xml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<museScore version="4.60">
  <Score>
    <Division>480</Division>
    <Style><spatium>1.75</spatium></Style>
    <Part id="1">
      <Staff id="1"><StaffType group="pitched"><name>stdNormal</name></StaffType></Staff>
      <trackName>Piano</trackName>
      <Instrument id="piano">
        <longName>Piano</longName>
        <shortName>Pno.</shortName>
        <trackName>Piano</trackName>
        <minPitchP>21</minPitchP><maxPitchP>108</maxPitchP>
        <instrumentId>keyboard.piano</instrumentId>
        <Channel><program value="0"/></Channel>
      </Instrument>
    </Part>
    <Staff id="1">
)xml";

    for (int bar = 0; bar < 16; ++bar) {
        xml += "      <Measure>\n        <voice>\n";
        if (bar == 0) {
            xml += "          <TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>\n";
        }
        xml += "          <Chord><durationType>quarter</durationType><Note><pitch>60</pitch><tpc>14</tpc></Note></Chord>\n";
        xml += "          <Chord><durationType>quarter</durationType><Note><pitch>62</pitch><tpc>16</tpc></Note></Chord>\n";
        xml += "          <Chord><durationType>quarter</durationType><Note><pitch>64</pitch><tpc>18</tpc></Note></Chord>\n";
        xml += "          <Chord><durationType>quarter</durationType><Note><pitch>65</pitch><tpc>13</tpc></Note></Chord>\n";
        xml += "        </voice>\n      </Measure>\n";
    }
    xml += "    </Staff>\n  </Score>\n</museScore>\n";

    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportMscxXml(xml, midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));
    QCOMPARE(static_cast<int>(notes.size()), 64);

    int vMin = 127;
    int vMax = 0;
    for (const ExportedMidiNote& n : notes) {
        QVERIFY2(n.onVelocity >= 61 && n.onVelocity <= 90,
                 qPrintable(QString("Unmarked melody velocity %1 outside Band 2").arg(n.onVelocity)));
        vMin = std::min(vMin, n.onVelocity);
        vMax = std::max(vMax, n.onVelocity);
    }
    QVERIFY2(vMax - vMin >= 8,
             qPrintable(QString("16-bar phrase range was only %1 (%2..%3)").arg(vMax - vMin).arg(vMin).arg(vMax)));
}

void MidiExportTimingTests::pedalsFollowExpandedRepeatsAndVoltas()
{
    MidiFile midiFile;
    std::vector<ExportedMidiNote> notes;
    QVERIFY(exportFixture("pianomania_repeat_volta_pedal.mscx", midiFile, notes));
    QVERIFY(hasBalancedNotePairs(midiFile));

    // Expanded playback: m1 (60) @0, m2/1st (62) @960, m1 (60) @1920, m3/2nd (64) @2880, m4 (65) @3840.
    std::sort(notes.begin(), notes.end(), [](const ExportedMidiNote& left, const ExportedMidiNote& right) {
        return std::tie(left.start, left.pitch) < std::tie(right.start, right.pitch);
    });
    QCOMPARE(static_cast<int>(notes.size()), 5);
    QCOMPARE(notes[0].pitch, 60);
    QCOMPARE(notes[0].start, 0);
    QCOMPARE(notes[1].pitch, 62);
    QCOMPARE(notes[1].start, 960);
    QCOMPARE(notes[2].pitch, 60);
    QCOMPARE(notes[2].start, 1920);
    QCOMPARE(notes[3].pitch, 64);
    QCOMPARE(notes[3].start, 2880);
    QCOMPARE(notes[4].pitch, 65);
    QCOMPARE(notes[4].start, 3840);

    std::vector<std::pair<int, int> > pedalEvents;
    for (const MidiTrack& track : midiFile.tracks()) {
        for (const auto& item : track.events()) {
            const MidiEvent& ev = item.second;
            if (ev.type() == ME_CONTROLLER && ev.controller() == CTRL_SUSTAIN) {
                pedalEvents.emplace_back(item.first, ev.value());
            }
        }
    }

    QCOMPARE(static_cast<int>(pedalEvents.size()), 10);
    // 5 full-measure pedals matching the 5 unfolded measures (0..960, 960..1920, 1920..2880, 2880..3840, 3840..4800).
    const int expectedStarts[5] = { 2, 962, 1922, 2882, 3842 };
    const int expectedEnds[5] = { 961, 1921, 2881, 3841, 4800 };
    for (int i = 0; i < 5; ++i) {
        QCOMPARE(pedalEvents[i * 2].first, expectedStarts[i]);
        QCOMPARE(pedalEvents[i * 2].second, 127);
        QCOMPARE(pedalEvents[i * 2 + 1].first, expectedEnds[i]);
        QCOMPARE(pedalEvents[i * 2 + 1].second, 0);
    }
}

QTEST_MAIN(MidiExportTimingTests)

#include "midiexport_timing_tests.moc"
