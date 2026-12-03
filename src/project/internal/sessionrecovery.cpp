// SPDX-License-Identifier: GPL-3.0-only
#include "sessionrecovery.h"

#include <algorithm>

#include <QStringList>

#include "translation.h"

using namespace muse;
using namespace mu::project;

static bool containsPath(const io::paths_t& paths, const io::path_t& path)
{
    return std::find(paths.cbegin(), paths.cend(), path) != paths.cend();
}

static QString quotedNamesList(const io::paths_t& paths)
{
    QStringList names;
    for (const io::path_t& path : paths) {
        names << QString::fromUtf8("“%1”").arg(io::filename(path, false).toQString());
    }

    if (names.size() < 2) {
        return names.join(QString());
    }

    const QString last = names.takeLast();
    //: Joins the last two score names in a list, as in “Minuet”, “Waltz” and “Lantern Steps”
    return muse::qtrc("project", "%1 and %2").arg(names.join(QStringLiteral(", ")), last);
}

SessionRecovery mu::project::planSessionRecovery(const io::paths_t& sessionProjectsPaths, const io::paths_t& unsavedProjectFiles,
                                                 const std::function<bool(const io::path_t&)>& isUnsavedProjectFile,
                                                 const std::function<bool(const io::path_t&)>& canReopenSavedProject)
{
    SessionRecovery recovery;
    io::paths_t checkedPaths;

    for (const io::path_t& path : sessionProjectsPaths) {
        if (containsPath(checkedPaths, path)) {
            continue;
        }
        checkedPaths.push_back(path);

        if (isUnsavedProjectFile(path)) {
            if (containsPath(unsavedProjectFiles, path)) {
                recovery.projectsToReopen.push_back(path);
            } else {
                ++recovery.missingNewProjects;
            }
        } else if (canReopenSavedProject(path)) {
            recovery.projectsToReopen.push_back(path);
        } else {
            recovery.missingSavedProjects.push_back(path);
        }
    }

    for (const io::path_t& path : unsavedProjectFiles) {
        if (!containsPath(recovery.projectsToReopen, path)) {
            recovery.projectsToReopen.push_back(path);
        }
    }

    return recovery;
}

std::string mu::project::whatCannotBeRestoredText(const SessionRecovery& recovery)
{
    QStringList sentences;

    if (recovery.missingSavedProjects.size() == 1) {
        sentences << muse::qtrc("project", "We couldn’t reopen %1 because it was moved or deleted.")
            .arg(quotedNamesList(recovery.missingSavedProjects));
    } else if (recovery.missingSavedProjects.size() > 1) {
        sentences << muse::qtrc("project", "We couldn’t reopen %1 because they were moved or deleted.")
            .arg(quotedNamesList(recovery.missingSavedProjects));
    }

    if (recovery.missingNewProjects == 1) {
        sentences << muse::qtrc("project", "Unfortunately, your new score was never saved and could not be recovered.");
    } else if (recovery.missingNewProjects > 1) {
        sentences << muse::qtrc("project", "Unfortunately, your %1 new scores were never saved and could not be recovered.")
            .arg(static_cast<qulonglong>(recovery.missingNewProjects));
    }

    return sentences.join(QStringLiteral(" ")).toStdString();
}
