// SPDX-License-Identifier: GPL-3.0-only
#include <algorithm>

#include <gtest/gtest.h>

#include "project/internal/sessionrecovery.h"

using namespace muse;
using namespace mu::project;

namespace {
const io::path_t UNSAVED_DIR("/profile/unsaved-scores");

bool isUnsavedFile(const io::path_t& path)
{
    return io::dirpath(path) == UNSAVED_DIR;
}

SessionRecovery plan(const io::paths_t& session, const io::paths_t& unsavedFiles, const io::paths_t& savedOnDisk)
{
    return planSessionRecovery(session, unsavedFiles, isUnsavedFile, [&savedOnDisk](const io::path_t& path) {
        return std::find(savedOnDisk.cbegin(), savedOnDisk.cend(), path) != savedOnDisk.cend();
    });
}
}

TEST(SessionRecoveryTest, SavedScoreAndNeverSavedScoreBothReopen)
{
    const io::path_t saved("/Users/me/Documents/Lantern Steps.mscz");
    const io::path_t unsaved = UNSAVED_DIR.appendingComponent("window-a.mscz");

    const SessionRecovery recovery = plan({ saved, unsaved }, { unsaved }, { saved });

    EXPECT_EQ(recovery.projectsToReopen, io::paths_t({ saved, unsaved }));
    EXPECT_TRUE(recovery.missingSavedProjects.empty());
    EXPECT_EQ(recovery.missingNewProjects, 0u);
}

TEST(SessionRecoveryTest, NeverSavedScoreWithoutItsFileIsReportedInsteadOfOpened)
{
    const io::path_t gone = UNSAVED_DIR.appendingComponent("window-a.mscz");

    const SessionRecovery recovery = plan({ gone }, {}, {});

    EXPECT_TRUE(recovery.projectsToReopen.empty());
    EXPECT_EQ(recovery.missingNewProjects, 1u);
    EXPECT_FALSE(recovery.empty());
}

TEST(SessionRecoveryTest, SavedScoreThatIsGoneIsReportedInsteadOfOpened)
{
    const io::path_t moved("/Users/me/Documents/Moved Away.mscz");
    const io::path_t kept("/Users/me/Documents/Kept.mscz");

    const SessionRecovery recovery = plan({ moved, kept }, {}, { kept });

    EXPECT_EQ(recovery.projectsToReopen, io::paths_t({ kept }));
    EXPECT_EQ(recovery.missingSavedProjects, io::paths_t({ moved }));
}

TEST(SessionRecoveryTest, NeverSavedScoreOfAWindowMissingFromTheSessionStillReopens)
{
    const io::path_t orphan = UNSAVED_DIR.appendingComponent("window-b.mscz");

    const SessionRecovery recovery = plan({}, { orphan }, {});

    EXPECT_EQ(recovery.projectsToReopen, io::paths_t({ orphan }));
}

TEST(SessionRecoveryTest, ScoreListedTwiceReopensOnce)
{
    const io::path_t saved("/Users/me/Documents/Twice.mscz");
    const io::path_t unsaved = UNSAVED_DIR.appendingComponent("window-a.mscz");

    const SessionRecovery recovery = plan({ saved, unsaved, saved, unsaved }, { unsaved }, { saved });

    EXPECT_EQ(recovery.projectsToReopen, io::paths_t({ saved, unsaved }));
}

TEST(SessionRecoveryTest, EmptySessionHasNothingToRestore)
{
    EXPECT_TRUE(plan({}, {}, {}).empty());
}

TEST(SessionRecoveryTest, NothingMissingNeedsNoSentence)
{
    SessionRecovery recovery;
    recovery.projectsToReopen = { io::path_t("/Users/me/Documents/Kept.mscz") };

    EXPECT_EQ(whatCannotBeRestoredText(recovery), std::string());
}

TEST(SessionRecoveryTest, MissingScoresAreNamedWithoutTheirFolder)
{
    SessionRecovery one;
    one.missingSavedProjects = { io::path_t("/Users/me/Documents/Lantern Steps.mscz") };
    EXPECT_EQ(whatCannotBeRestoredText(one),
              "“Lantern Steps” couldn’t be reopened because it’s no longer where it was saved.");

    SessionRecovery three;
    three.missingSavedProjects = { io::path_t("/a/Minuet.mscz"), io::path_t("/b/Waltz.mscz"), io::path_t("/c/Lantern Steps.mscz") };
    EXPECT_EQ(whatCannotBeRestoredText(three),
              "“Minuet”, “Waltz” and “Lantern Steps” couldn’t be reopened because they’re no longer where they were saved.");
}

TEST(SessionRecoveryTest, LostNeverSavedScoresGetOneSentence)
{
    SessionRecovery one;
    one.missingNewProjects = 1;
    EXPECT_EQ(whatCannotBeRestoredText(one), "A new score that was never saved couldn’t be recovered.");

    SessionRecovery both;
    both.missingSavedProjects = { io::path_t("/a/Minuet.mscz") };
    both.missingNewProjects = 2;
    EXPECT_EQ(whatCannotBeRestoredText(both),
              "“Minuet” couldn’t be reopened because it’s no longer where it was saved. "
              "2 new scores that were never saved couldn’t be recovered.");
}
