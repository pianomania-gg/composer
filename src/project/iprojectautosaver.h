/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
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
#ifndef MU_PROJECT_IPROJECTAUTOSAVER_H
#define MU_PROJECT_IPROJECTAUTOSAVER_H

#include <cstddef>

#include "io/path.h"

#include "modularity/imoduleinterface.h"

namespace mu::project {
//! What the next launch can bring back after Composer quit unexpectedly
struct SessionRecovery {
    //! Scores to reopen, in the order they were open
    muse::io::paths_t projectsToReopen;
    //! Saved scores that are no longer where they were saved
    muse::io::paths_t missingSavedProjects;
    //! Never-saved scores whose file is gone
    size_t missingNewProjects = 0;

    bool empty() const
    {
        return projectsToReopen.empty() && missingSavedProjects.empty() && missingNewProjects == 0;
    }
};

class IProjectAutoSaver : MODULE_CONTEXT_INTERFACE
{
    INTERFACE_ID(IProjectAutoSaver)

public:
    virtual ~IProjectAutoSaver() = default;

    virtual bool projectHasUnsavedChanges(const muse::io::path_t& projectPath) const = 0;
    virtual void removeProjectUnsavedChanges(const muse::io::path_t& projectPath) = 0;

    virtual bool isAutosaveOfNewlyCreatedProject(const muse::io::path_t& projectPath) const = 0;

    virtual muse::io::path_t projectOriginalPath(const muse::io::path_t& projectAutoSavePath) const = 0;
    virtual muse::io::path_t projectAutoSavePath(const muse::io::path_t& projectPath) const = 0;

    virtual SessionRecovery sessionRecovery(const muse::io::paths_t& sessionProjectsPaths) const = 0;

    static inline const std::string AUTOSAVE_SUFFIX = "autosave";
};
}

#endif // MU_PROJECT_IPROJECTAUTOSAVER_H
