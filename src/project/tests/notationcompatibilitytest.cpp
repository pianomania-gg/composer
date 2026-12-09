#include <gtest/gtest.h>
#include <utility>
#include <vector>
#include <QJsonArray>
#include "project/internal/notationcompatibility.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/instrument.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/part.h"
#include "engraving/dom/segment.h"
#include "engraving/tests/utils/scorerw.h"

using namespace mu::project::notationcompatibility;
namespace {
QByteArray document(const QByteArray& content)
{
    return "<mei><music><body><mdiv><score><section><measure xml:id='m1' n='1'><staff n='1'><layer n='1'>"
        + content + "</layer></staff></measure></section></score></mdiv></body></music></mei>";
}
const QByteArray note = "<note xml:id='n1' idx='0' pname='c' oct='4' dur='4' beat='1'/>";
QByteArray articulation(const QByteArray& tokens, const QByteArray& glyph)
{
    return "<artic xmlns:pm='http://pianomania.gg/ns/mei' artic='" + tokens
        + "' glyph.auth='smufl' glyph.name='" + glyph
        + "' pm:piano-symbol-kind='articulation' pm:piano-symbol-version='1'"
          " pm:piano-symbol-page='1' pm:piano-symbol-visible='true' pm:piano-symbol-center='1.5,1.5'"
          " pm:piano-symbol-bounds='1,2,2,1' pm:piano-symbol-ink-bounds='1,2,2,1'/>";
}
}
TEST(NotationCompatibility, WarningRetainsLocationsAndUnverifiedMidiAdmission)
{
    auto report = analyzeMei(document(note + "<arpeg xml:id='a1' startid='#n1'/>"), inventoryScore(nullptr, "fixture"));
    EXPECT_TRUE(admits(report));
    auto findings = report["findings"].toArray(); ASSERT_EQ(findings.size(), 1);
    auto row = findings.first().toObject(); EXPECT_EQ(row["count"].toInt(), 1);
    EXPECT_EQ(row["countUnit"].toString(), "mei_item");
    EXPECT_EQ(row["locations"].toArray().first().toObject()["anchorIds"].toArray().first().toString(), "n1");
    EXPECT_EQ(report["completeness"].toObject()["practice"].toObject()["traversal"].toString(), "unverified");
    const QByteArray segment = "<pm:gliss-segment page='0' start='0,0' end='1,1' width='.01'>"
        "<pm:text font='Edwin' font-style='2' corners='0,0;1,0;1,1;0,1'>gliss.</pm:text></pm:gliss-segment>";
    const QByteArray gliss = "<gliss xmlns:pm='http://pianomania.gg/ns/mei' xml:id='g1' startid='#n1' endid='#n2'"
        " lform='solid' visible='true' pm:gliss-play='true' pm:gliss-start-center='0,0' pm:gliss-end-center='1,1'>"
        + segment + "</gliss>";
    const QByteArray notes = note + QByteArray(note).replace("n1", "n2");
    const QByteArray supportedMei = document(notes + gliss);
    auto supported = analyzeMei(supportedMei, inventoryScore(nullptr, "fixture"));
    ASSERT_TRUE(admits(supported));
    EXPECT_TRUE(supported["findings"].toArray().isEmpty());
    auto unsupported = analyzeMei(document(notes + QByteArray(gliss).replace("Edwin", "Arial")), inventoryScore(nullptr, "fixture"));
    auto unsupportedRows = unsupported["findings"].toArray(); ASSERT_EQ(unsupportedRows.size(), 1);
    EXPECT_EQ(unsupportedRows.first().toObject()["reasonCode"].toString(), "glissando_text_omission");
    EXPECT_EQ(unsupportedRows.first().toObject()["observedBehavior"].toString(), "partial");
    auto multiple = analyzeMei(document(notes + QByteArray(gliss).replace(segment, segment + segment)), inventoryScore(nullptr, "fixture"));
    EXPECT_EQ(multiple["findings"].toArray().first().toObject()["reasonCode"].toString(), "glissando_multisegment_omission");
    auto legacy = analyzeMei(document(notes + QByteArray(gliss).replace(segment, "")), inventoryScore(nullptr, "fixture"));
    EXPECT_EQ(legacy["findings"].toArray().first().toObject()["reasonCode"].toString(), "glissando_geometry_missing");
    EXPECT_EQ(supportedMei, document(notes + gliss));
}
TEST(NotationCompatibility, UnknownWrapperRejectsOncePerWrapper)
{
    auto report = analyzeMei(document("<futureWrapper>" + note + QByteArray(note).replace("n1", "n2") + "</futureWrapper>"), inventoryScore(nullptr, "fixture"));
    EXPECT_FALSE(admits(report));
    for (const auto& value : report["findings"].toArray()) {
        auto row = value.toObject();
        if (row["reasonCode"] == "unsupported_playable_wrapper") EXPECT_EQ(row["count"].toInt(), 1);
    }
    for (const QByteArray& wrapper : {QByteArray("bTrem"), QByteArray("fTrem")}) {
        QByteArray mei = document("<" + wrapper + ">" + note + "</" + wrapper + ">");
        EXPECT_FALSE(admits(analyzeMei(mei, inventoryScore(nullptr, "fixture"))));
        auto validated = analyzeMei(mei, inventoryScore(nullptr, "fixture"), {}, true);
        EXPECT_TRUE(admits(validated));
        auto rows = validated["findings"].toArray(); ASSERT_EQ(rows.size(), 1);
        EXPECT_EQ(rows.first().toObject()["observedBehavior"].toString(), "unverified");
    }
}
TEST(NotationCompatibility, ExistingComponentGroupsHaveNoFalseArticulationWarning)
{
    const std::vector<std::pair<QByteArray, QByteArray>> cases {
        { "acc stacc", "articAccentStaccatoAbove" },
        { "stacc acc", "articAccentStaccatoAbove" },
        { "ten marc", "articMarcatoTenutoAbove" },
        { "marc ten", "articMarcatoTenutoAbove" },
    };
    for (const auto& [tokens, glyph] : cases) {
        QByteArray mei = document(note + articulation(tokens, glyph));
        QByteArray original = mei;
        auto report = analyzeMei(mei, inventoryScore(nullptr, "fixture"));
        EXPECT_TRUE(admits(report));
        EXPECT_TRUE(report["findings"].toArray().isEmpty());
        EXPECT_EQ(mei, original);
        EXPECT_EQ(report["completeness"].toObject()["practice"].toObject()["scoring"].toString(), "unverified");
    }
}
TEST(NotationCompatibility, UnknownComponentsKeepSpecificDiagnostics)
{
    for (const QByteArray& tokens : {QByteArray("future-artic"), QByteArray("stacc future-artic")}) {
        auto report = analyzeMei(document(note + "<artic artic='" + tokens + "'/>"), inventoryScore(nullptr, "fixture"));
        EXPECT_TRUE(admits(report));
        auto findings = report["findings"].toArray(); ASSERT_EQ(findings.size(), 1);
        auto row = findings.first().toObject(); EXPECT_EQ(row["count"].toInt(), 1);
        EXPECT_EQ(row["variant"].toString().toUtf8(), tokens);
        EXPECT_EQ(row["reasonCode"].toString(), tokens.contains(' ') ? "unsupported_articulation_combination" : "unsupported_articulation");
    }
    auto supported = analyzeMei(document(note + articulation("spicc", "articStaccatissimoWedgeAbove")),
                                inventoryScore(nullptr, "fixture"));
    EXPECT_TRUE(admits(supported));
    EXPECT_TRUE(supported["findings"].toArray().isEmpty());
}
TEST(NotationCompatibility, MissingIdentityRejectsAndCanonicalBytesStayUnchanged)
{
    QByteArray mei = document("<note idx='0' pname='c' oct='4' dur='4' beat='1'/>");
    QByteArray original = mei;
    auto report = analyzeMei(mei, inventoryScore(nullptr, "fixture"));
    EXPECT_FALSE(admits(report)); EXPECT_EQ(mei, original);
}

namespace {
// One measure per entry, each with its own note on the top staff, then the entry's own MEI inside the measure.
QByteArray measures(const QList<QByteArray>& contents, const QByteArray& before = {})
{
    QByteArray body = before;
    for (int index = 0; index < contents.size(); ++index) {
        const QByteArray number = QByteArray::number(index + 1);
        body += "<measure xml:id='m" + number + "' n='" + number + "'><staff n='1'><layer n='1'><note xml:id='n" + number
            + "' idx='0' pname='c' oct='4' dur='1' beat='1'/></layer></staff>" + contents[index] + "</measure>";
    }
    return "<mei><music><body><mdiv><score><section>" + body + "</section></score></mdiv></body></music></mei>";
}
QJsonObject analyze(const QByteArray& mei)
{
    return analyzeMei(mei, inventoryScore(nullptr, "fixture"));
}
QByteArray jump(const QByteArray& function, const QByteArray& type, const QByteArray& words)
{
    return "<repeatMark xml:id='r" + type + "' func='" + function + "' type='" + type + "'>" + words + "</repeatMark>";
}
}
TEST(NotationCompatibility, UnfinishedJumpsAreRefusedAtTheirBar)
{
    const QByteArray segno = jump("segno", "mscore-marker-segno", "");
    const QByteArray toCoda = jump("coda", "mscore-marker-to-coda", "To Coda");
    const QByteArray coda = jump("coda", "mscore-marker-coda", "");
    const QByteArray fine = jump("fine", "mscore-marker-fine", "Fine");
    const QByteArray dalSegnoAlCoda = jump("dalSegno", "mscore-jump-ds-al-coda", "D.S. al Coda");
    const QByteArray daCapoAlFine = jump("daCapo", "mscore-jump-dc-al-fine", "D.C. al Fine");
    const QByteArray daCapoAlCoda = jump("daCapo", "mscore-jump-dc-al-coda", "D.C. al Coda");

    EXPECT_TRUE(admits(analyze(measures({ segno, toCoda, dalSegnoAlCoda, coda }))));
    EXPECT_TRUE(admits(analyze(measures({ "", fine, daCapoAlFine }))));
    EXPECT_TRUE(admits(analyze(measures({ "", "", "<dir type='mscore-staff-text'>D.S. al Fine</dir>" }))));

    const auto refusal = [](const QByteArray& mei) {
        const QJsonObject report = analyze(mei);
        EXPECT_FALSE(admits(report));
        const QList<FatalProblem> problems = fatalProblems(report);
        EXPECT_EQ(problems.size(), 1);
        return problems.isEmpty() ? FatalProblem() : problems.first();
    };
    FatalProblem withoutSegno = refusal(measures({ "", toCoda, dalSegnoAlCoda, coda }));
    EXPECT_EQ(withoutSegno.bar, 3);
    EXPECT_EQ(withoutSegno.measureId, "m3");
    EXPECT_EQ(withoutSegno.title, "D.S. al Coda");
    EXPECT_EQ(withoutSegno.explanation,
              QString("The D.S. al Coda in bar 3 has no segno to go back to: add a segno where the music repeats from."));
    // A segno after the D.S. is no place to go back to.
    EXPECT_EQ(refusal(measures({ "", toCoda, dalSegnoAlCoda, segno + coda })).bar, 3);
    EXPECT_EQ(refusal(measures({ "", "", daCapoAlFine })).explanation,
              QString("The D.C. al Fine in bar 3 has no Fine to end at: add a Fine where the music ends."));
    EXPECT_TRUE(refusal(measures({ "", "", daCapoAlCoda, coda })).explanation.contains("in bar 3 has no To Coda to leave from: add a To Coda"));
    EXPECT_TRUE(refusal(measures({ "", toCoda, daCapoAlCoda })).explanation.contains("in bar 3 has no Coda after it: add a Coda"));
    // The game reads a jump's words as well as its function.
    EXPECT_EQ(refusal(measures({ "", "<repeatMark xml:id='w1'>D.S. al Fine</repeatMark>" })).title, "D.S. al Fine");
}
TEST(NotationCompatibility, ClefsTheGameCannotPlaceAreRefused)
{
    const auto opening = [](const QByteArray& clef) {
        return measures({ "" }, "<scoreDef><staffGrp><staffDef n='1' lines='5'>" + clef + "</staffDef></staffGrp></scoreDef>");
    };
    for (const QByteArray& clef : { QByteArray("<clef shape='G' line='2'/>"), QByteArray("<clef shape='F' line='4' dis='8' dis.place='below'/>"),
                                    QByteArray("<clef shape='C' line='3'/>"), QByteArray("<clef shape='G' line='1'/>") }) {
        EXPECT_TRUE(admits(analyze(opening(clef)))) << clef.constData();
    }
    for (const QByteArray& clef : { QByteArray("<clef shape='perc'/>"), QByteArray("<clef shape='TAB' line='5'/>"),
                                    QByteArray("<clef shape='G' line='3'/>"), QByteArray("<clef shape='G' line='2' dis='8'/>") }) {
        const QJsonObject report = analyze(opening(clef));
        EXPECT_FALSE(admits(report)) << clef.constData();
        const QList<FatalProblem> problems = fatalProblems(report);
        ASSERT_EQ(problems.size(), 1);
        EXPECT_EQ(problems.first().bar, 1);
        EXPECT_EQ(problems.first().title, "Clefs");
    }
    const QJsonObject midScore = analyze(measures({ "", "" }).replace("<note xml:id='n2'", "<clef shape='perc'/><note xml:id='n2'"));
    ASSERT_EQ(fatalProblems(midScore).size(), 1);
    EXPECT_EQ(fatalProblems(midScore).first().bar, 2);
    EXPECT_EQ(fatalProblems(midScore).first().explanation,
              QString("Pianomania can’t read the clef in bar 2: change it to a treble clef or a bass clef."));
}
TEST(NotationCompatibility, PickupBarsAreNumberedAsComposerShowsThem)
{
    // Composer writes no @n on an irregular measure (a pickup); the bar after it is bar 1.
    const auto withPickup = [](QByteArray mei) {
        return mei.replace("<measure xml:id='m1' n='1'>", "<measure xml:id='m1'>")
               .replace("<measure xml:id='m2' n='2'>", "<measure xml:id='m2' n='1'>")
               .replace("<measure xml:id='m3' n='3'>", "<measure xml:id='m3' n='2'>");
    };
    const QByteArray percussion = "<clef shape='perc'/>";
    const QJsonObject inPickup = analyze(withPickup(measures({ "", "", "" }).replace("<note xml:id='n1'", percussion + "<note xml:id='n1'")));
    ASSERT_EQ(fatalProblems(inPickup).size(), 1);
    EXPECT_EQ(fatalProblems(inPickup).first().bar, 1);
    EXPECT_EQ(fatalProblems(inPickup).first().measureId, "m1");

    QByteArray twoClefs = withPickup(measures({ "", "", "" }));
    twoClefs.replace("<note xml:id='n2'", percussion + "<note xml:id='n2'").replace("<note xml:id='n3'", percussion + "<note xml:id='n3'");
    const QList<FatalProblem> problems = fatalProblems(analyze(twoClefs));
    ASSERT_EQ(problems.size(), 1);
    EXPECT_EQ(problems.first().bar, 1);
    EXPECT_EQ(problems.first().measureId, "m2");
    EXPECT_EQ(problems.first().explanation,
              QString("Pianomania can’t read the clef in bars 1 and 2: change it to a treble clef or a bass clef."));
}
TEST(NotationCompatibility, TrillOverATieIsAdmittedAndItsLineOverATieIsRefused)
{
    const QByteArray trill = "<trill xml:id='t1' startid='#n1'/>";
    const QByteArray trillLine = "<trill xml:id='t1' startid='#n1' extender='true' endid='#n2'/>";
    const QByteArray tie = "<tie xml:id='ti1' startid='#n1' endid='#n2'/>";
    EXPECT_TRUE(admits(analyze(measures({ trill, "" }))));
    EXPECT_TRUE(admits(analyze(measures({ trillLine, "" }))));
    EXPECT_TRUE(admits(analyze(measures({ tie, "" }))));
    EXPECT_TRUE(admits(analyze(measures({ tie + trill, "" }))));
    const QJsonObject report = analyze(measures({ tie + trillLine, "" }));
    EXPECT_FALSE(admits(report));
    const QList<FatalProblem> problems = fatalProblems(report);
    ASSERT_EQ(problems.size(), 1);
    EXPECT_EQ(problems.first().bar, 1);
    EXPECT_EQ(problems.first().title, "Trill lines over ties");
    EXPECT_EQ(problems.first().explanation,
              QString("Pianomania can’t play a trill line over a tied note in bar 1: remove the line or the tie, or write the trilled note as one longer note."));
}
TEST(NotationCompatibility, HiddenTopStaffIsRefusedForTheWholeScore)
{
    const QByteArray both = "<scoreDef><staffGrp><staffDef n='1' lines='5'/><staffDef n='2' lines='5'/></staffGrp></scoreDef>";
    EXPECT_TRUE(admits(analyze(measures({ "" }, both))));
    const QByteArray lowerOnly = "<scoreDef><staffGrp><staffDef n='2' lines='5'/></staffGrp></scoreDef>";
    const QJsonObject report = analyze(measures({ "" }, lowerOnly).replace("<staff n='1'>", "<staff n='2'>"));
    EXPECT_FALSE(admits(report));
    const QList<FatalProblem> problems = fatalProblems(report);
    ASSERT_EQ(problems.size(), 1);
    EXPECT_EQ(problems.first().bar, 0);
    EXPECT_EQ(problems.first().title, "Staff layout");
    EXPECT_TRUE(fatalSummary(report).startsWith("Score compatibility admission rejected: Hidden top staff: 1"));
}
TEST(NotationCompatibility, SourceRefusalsNameTheirBarAndReachTheExportReport)
{
    const muse::String fixturePath = muse::String::fromUtf8(project_test_DATA_ROOT)
                                     + u"/src/project/tests/data/pianomania-coordinated-export.mscx";
    std::unique_ptr<mu::engraving::MasterScore> score(mu::engraving::ScoreRW::readScore(fixturePath, true));
    ASSERT_NE(score, nullptr);
    const QString sourcePath = fixturePath.toQString();
    EXPECT_TRUE(admits(inventoryScore(score.get(), sourcePath).report));

    mu::engraving::Note* high = nullptr;
    for (mu::engraving::Segment* segment = score->firstSegment(mu::engraving::SegmentType::ChordRest); segment && !high;
         segment = segment->next1(mu::engraving::SegmentType::ChordRest)) {
        mu::engraving::EngravingItem* element = segment->element(0);
        if (element && element->isChord()) high = mu::engraving::toChord(element)->upNote();
    }
    ASSERT_NE(high, nullptr);
    high->setPitch(109);
    const int highBar = high->chord()->measure()->no() + 1;
    score->parts().front()->instrument()->setTranspose(mu::engraving::Interval(-1, -2));

    const SourceInventory source = inventoryScore(score.get(), sourcePath);
    EXPECT_FALSE(admits(source.report));
    const QJsonObject exported = analyzeMei(measures({ "" }), source);
    EXPECT_FALSE(admits(exported));
    const QList<FatalProblem> problems = fatalProblems(exported);
    ASSERT_EQ(problems.size(), 2);
    QStringList titles;
    for (const FatalProblem& problem : problems) {
        titles.append(problem.title);
        EXPECT_FALSE(problem.explanation.isEmpty());
    }
    titles.sort();
    EXPECT_EQ(titles, QStringList({ "Notes outside the piano", "Transposing instrument" }));
    for (const FatalProblem& problem : problems) {
        EXPECT_EQ(problem.bar, problem.title == "Transposing instrument" ? 1 : highBar);
    }
    EXPECT_TRUE(fatalSummary(exported).contains("(measure " + QString::number(highBar) + ")"));
}
