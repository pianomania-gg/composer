/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 */
#pragma once

#include <cstddef>

namespace mu::engraving {
class MasterScore;
class Score;
}

namespace mu::engraving::pm {

// A hand-dragged cross-staff beam stores its height relative to its own staff.
// When Pianomania's layout passes move the staves, the beam can end up on the
// other side of a note on the other staff. The upstream drag rule
// (BeamLayout::checkCrossPosAndStemConsistency) would then flip that note's
// stem and store the flip as the beam's cross-staff side. A flipped stem
// changes the music's engraving: a two-hand unison that shares one notehead is
// drawn as two heads side by side (Solfeggietto bar 11).
//
// While MScore::pianomaniaKeepCrossBeamStemSides is set, stems under a dragged
// beam keep the side their staff and the beam's cross-staff side give them,
// and the drag rule only marks a beam whose drag the laid-out staves
// contradict. This drops each marked drag, so automatic placement draws that
// beam where its stems reach it. A drag that still fits stays. Returns how
// many drags it dropped.
size_t releaseContradictedCrossBeamDrags(Score* score);

// Sets MScore::pianomaniaKeepCrossBeamStemSides for its lifetime.
class PmKeepCrossBeamStemSides
{
public:
    PmKeepCrossBeamStemSides();
    ~PmKeepCrossBeamStemSides();
    PmKeepCrossBeamStemSides(const PmKeepCrossBeamStemSides&) = delete;
    PmKeepCrossBeamStemSides& operator=(const PmKeepCrossBeamStemSides&) = delete;

private:
    bool m_previous = false;
};

struct PmAutoLayoutOptions
{
    int targetSystemsPerPage = 3;
    int maxVerifyPasses = 5;
    int maxPagePlanPasses = 10;
    // Page-fill headroom (inches) used only while planning page breaks, so the
    // plan survives the extra skyline growth that Prettify persists later
    // (fingering nudges around cross-staff slurs happen after page stacking
    // and only enter the skylines once their offsets are persisted).
    double pagePlanBottomReserveIn = 0.3;
};

void resetStructuralLayout(Score* score);
void applyPianomaniaAutoLayout(MasterScore* score, const PmAutoLayoutOptions& options = {});

}
