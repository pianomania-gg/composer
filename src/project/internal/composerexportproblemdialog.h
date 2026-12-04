// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QString>

#include "pianomaniaexport.h"

class QWidget;
namespace mu::project::composer {
// What Composer tells the player about a score it can't export, and the label of
// the button that fixes it when Composer can.
struct ExportProblemText {
    QString message;
    QString fixLabel;
};
ExportProblemText exportProblemText(const pianomania::ExportProblem& problem);

enum class ExportProblemAction {
    Close,
    Fix,
    ShowBar,
};
// offerFix is false once Composer has tried the fix, or after Song details.
ExportProblemAction showExportProblem(QWidget* parent, const pianomania::ExportProblem& problem, bool offerFix);

enum class MasterworksAction {
    Close,
    SwitchAccount,
};
MasterworksAction showMasterworksRequired(QWidget* parent, const QString& account);
}
