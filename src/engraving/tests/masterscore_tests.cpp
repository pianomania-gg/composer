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

#include <gtest/gtest.h>

#include "engraving/compat/mscxcompat.h"
#include "engraving/dom/masterscore.h"
#include "engraving/engravingproject.h"

#include "utils/scorerw.h"

using namespace mu::engraving;

class Engraving_MasterScoreTests : public ::testing::Test
{
protected:
    static EngravingProjectPtr loadProject()
    {
        EngravingProjectPtr project = EngravingProject::create(nullptr);
        const muse::Ret ret = compat::loadMsczOrMscx(project, ScoreRW::rootPath() + u"/repeat_data/repeat68.mscx");
        EXPECT_TRUE(ret) << ret.toString();
        return project;
    }
};

//! The Pianomania export lays out a clone of the score, and a clone of that clone for the no-repeat MIDI,
//! then deletes both. The project must keep its score, or the next Save or autosave reads a null score.
TEST_F(Engraving_MasterScoreTests, deletingClonesKeepsTheProjectScore)
{
    EngravingProjectPtr project = loadProject();
    MasterScore* original = project->masterScore();
    ASSERT_TRUE(original);

    MasterScore* snapshot = original->clone();
    MasterScore* noRepeatScore = snapshot->clone();
    delete noRepeatScore;
    delete snapshot;

    ASSERT_EQ(project->masterScore(), original);
    EXPECT_TRUE(project->checkCorrupted());
}

//! Replacing the project's score (as unrolling repeats on open does) still leaves no dangling pointer.
TEST_F(Engraving_MasterScoreTests, deletingTheProjectScoreClearsTheProject)
{
    EngravingProjectPtr project = loadProject();
    MasterScore* original = project->masterScore();
    ASSERT_TRUE(original);

    MasterScore* replacement = original->clone();
    delete original;
    EXPECT_EQ(project->masterScore(), nullptr);

    project->setMasterScore(replacement);
    EXPECT_EQ(project->masterScore(), replacement);
    EXPECT_TRUE(project->checkCorrupted());
}
