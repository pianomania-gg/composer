// SPDX-License-Identifier: GPL-3.0-only
#include "composerexportproblemdialog.h"
#include "composerdialogstyle.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QLabel>
#include <QVBoxLayout>
#include <memory>

namespace mu::project::composer {
namespace {
using Kind = pianomania::ExportProblem::Kind;

// Part names from MIDI often hold a comma ("Piano, Right Hand"), so a sentence quotes them.
QString quotedName(const pianomania::ExportProblem::PartRef& part)
{
    return QDialog::tr("“%1”").arg(QString::fromStdString(part.name));
}

QString lowerFirst(QString text)
{
    if (!text.isEmpty()) {
        text[0] = text[0].toLower();
    }
    return text;
}
}

ExportProblemText exportProblemText(const pianomania::ExportProblem& problem)
{
    const QString bar = QString::number(problem.bar);
    switch (problem.kind) {
    case Kind::HandParts:
        if (problem.parts.size() == 2) {
            return { QDialog::tr("Pianomania requires one piano part. Combine %1 and %2 into one?")
                     .arg(quotedName(problem.parts[0]), quotedName(problem.parts[1])),
                     QDialog::tr("Combine") };
        }
        break;
    case Kind::OtherInstruments:
        if (!problem.parts.empty()) {
            return { QDialog::tr("Pianomania requires one piano part."),
                     problem.parts.size() == 1
                     ? QDialog::tr("Remove %1").arg(QString::fromStdString(problem.parts.front().name))
                     : QDialog::tr("Remove %n instruments", nullptr, int(problem.parts.size())) };
        }
        break;
    case Kind::ExtraStaves:
        if (problem.staffCount > 2) {
            const int extra = problem.staffCount - 2;
            return { extra == 1
                     ? QDialog::tr("Pianomania requires two staves. Please delete one.")
                     : QDialog::tr("Pianomania requires two staves. Please delete %1.").arg(extra),
                     {} };
        }
        break;
    case Kind::TieIntoEnding:
        return { QDialog::tr("The tie in bar %1 runs into a repeat ending, which Pianomania can’t play: remove the tie and repeat the note in each ending.").arg(bar),
                 {} };
    case Kind::TieOverRepeat:
        return { QDialog::tr("The tie in bar %1 crosses a repeat barline, which Pianomania can’t play: remove the tie and repeat the note after the barline.").arg(bar),
                 {} };
    case Kind::LongGraceNote:
        return { QDialog::tr("Pianomania can’t play the long grace note (no slash) in bar %1: write it out as a regular note.").arg(bar),
                 {} };
    case Kind::GraceNoteAfter:
        return { QDialog::tr("Pianomania can’t play the grace note after the note in bar %1: write it out as a regular note.").arg(bar),
                 {} };
    case Kind::SharedEnding:
        return { QDialog::tr("Pianomania plays one pass per ending, so split the “%1” ending in bar %2 into one ending for each pass.")
                 .arg(QString::fromStdString(problem.label).trimmed(), bar),
                 {} };
    case Kind::OrnamentOnChord:
        return { QDialog::tr("Pianomania can’t play a %1 on a chord: in bar %2, keep the note it belongs to and move the chord’s other notes to another voice.")
                 .arg(lowerFirst(QString::fromStdString(problem.label)), bar),
                 {} };
    case Kind::NoNotes:
        return { QDialog::tr("Add notes to the score, then export it."), {} };
    case Kind::CompatibilityRejected:
        return { QString::fromStdString(problem.explanation), {} };
    case Kind::Unsupported:
        break;
    }
    if (problem.bar > 0) {
        return { QDialog::tr("Pianomania can’t play the notation in bar %1: simplify it, then export again.").arg(bar), {} };
    }
    return { QDialog::tr("The score could not be exported for Pianomania."), {} };
}

namespace {
QDialog* darkDialog(QWidget* parent, const QString& objectName, const QString& message, QVBoxLayout*& layout)
{
    auto* dialog = new QDialog(parent);
    dialog->setObjectName(objectName);
    dialog->setWindowTitle(QDialog::tr("Export Pianomania file"));
    dialog->setMinimumWidth(560);
    dialog->setMaximumWidth(720);
    dialog->setFont(QFont(dialogFonts().controls));
    dialog->setStyleSheet(darkDialogStyleSheet(dialog->objectName()));
    layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(24, 24, 24, 20);
    layout->setSpacing(16);
    auto* text = new QLabel(message, dialog);
    text->setObjectName("composerDialogMessage");
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(text);
    layout->addSpacing(4);
    auto* rule = new QFrame(dialog);
    rule->setObjectName("composerDialogRule");
    rule->setFixedHeight(1);
    layout->addWidget(rule);
    dialog->setAccessibleName(dialog->windowTitle());
    dialog->setAccessibleDescription(message);
    return dialog;
}
}

ExportProblemAction showExportProblem(QWidget* parent, const pianomania::ExportProblem& problem, bool offerFix)
{
    const ExportProblemText text = exportProblemText(problem);
    QVBoxLayout* layout = nullptr;
    std::unique_ptr<QDialog> dialog(darkDialog(parent, QStringLiteral("composerExportProblemDialog"), text.message, layout));
    auto* buttons = new QDialogButtonBox(dialog.get());
    ExportProblemAction action = ExportProblemAction::Close;
    DialogButton* primary = nullptr;
    if (offerFix && !text.fixLabel.isEmpty()) {
        buttons->addButton(new DialogButton(QDialog::tr("Cancel"), false, dialog.get()), QDialogButtonBox::RejectRole);
        primary = new DialogButton(text.fixLabel, true, dialog.get());
        primary->setObjectName("fixExportProblem");
        QObject::connect(primary, &QPushButton::clicked, dialog.get(), [&action, &dialog] {
            action = ExportProblemAction::Fix;
            dialog->accept();
        });
    } else if (problem.measureIndex >= 0) {
        buttons->addButton(new DialogButton(QDialog::tr("Close"), false, dialog.get()), QDialogButtonBox::RejectRole);
        primary = new DialogButton(QDialog::tr("Go to bar %1").arg(problem.bar), true, dialog.get());
        primary->setObjectName("showExportProblemBar");
        QObject::connect(primary, &QPushButton::clicked, dialog.get(), [&action, &dialog] {
            action = ExportProblemAction::ShowBar;
            dialog->accept();
        });
    } else {
        primary = new DialogButton(QDialog::tr("OK"), true, dialog.get());
        QObject::connect(primary, &QPushButton::clicked, dialog.get(), &QDialog::accept);
    }
    buttons->addButton(primary, QDialogButtonBox::AcceptRole);
    primary->setDefault(true);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog.get(), &QDialog::reject);
    layout->addWidget(buttons);
    primary->setFocus();
    dialog->exec();
    return action;
}

MasterworksAction showMasterworksRequired(QWidget* parent, const QString& account)
{
    const QString message = account.isEmpty()
                            ? QDialog::tr("Exporting songs needs Masterworks: in Pianomania, open Shop and choose Get Masterworks, then export again.")
                            : QDialog::tr("Exporting songs needs Masterworks on %1: in Pianomania, open Shop and choose Get Masterworks, then export again.").arg(account);
    QVBoxLayout* layout = nullptr;
    std::unique_ptr<QDialog> dialog(darkDialog(parent, QStringLiteral("composerMasterworksDialog"), message, layout));
    auto* buttons = new QDialogButtonBox(dialog.get());
    MasterworksAction action = MasterworksAction::Close;
    auto* switchAccount = new DialogButton(QDialog::tr("Switch account"), false, dialog.get());
    switchAccount->setAutoDefault(false);
    QObject::connect(switchAccount, &QPushButton::clicked, dialog.get(), [&action, &dialog] {
        action = MasterworksAction::SwitchAccount;
        dialog->accept();
    });
    buttons->addButton(switchAccount, QDialogButtonBox::ActionRole);
    auto* ok = new DialogButton(QDialog::tr("OK"), true, dialog.get());
    ok->setDefault(true);
    QObject::connect(ok, &QPushButton::clicked, dialog.get(), &QDialog::accept);
    buttons->addButton(ok, QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    ok->setFocus();
    dialog->exec();
    return action;
}
}
