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
              "We couldn’t reopen “Lantern Steps” because it was moved or deleted.");

    SessionRecovery three;
    three.missingSavedProjects = { io::path_t("/a/Minuet.mscz"), io::path_t("/b/Waltz.mscz"), io::path_t("/c/Lantern Steps.mscz") };
    EXPECT_EQ(whatCannotBeRestoredText(three),
              "We couldn’t reopen “Minuet”, “Waltz” and “Lantern Steps” because they were moved or deleted.");
}

TEST(SessionRecoveryTest, LostNeverSavedScoresGetOneSentence)
{
    SessionRecovery one;
    one.missingNewProjects = 1;
    EXPECT_EQ(whatCannotBeRestoredText(one), "Unfortunately, your new score was never saved and could not be recovered.");

    SessionRecovery both;
    both.missingSavedProjects = { io::path_t("/a/Minuet.mscz") };
    both.missingNewProjects = 2;
    EXPECT_EQ(whatCannotBeRestoredText(both),
              "We couldn’t reopen “Minuet” because it was moved or deleted. "
              "Unfortunately, your 2 new scores were never saved and could not be recovered.");
}
