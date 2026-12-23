// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <gmock/gmock.h>

#include "project/iprojectautosaver.h"

namespace mu::project {
class ProjectAutoSaverMock : public IProjectAutoSaver
{
public:
    MOCK_METHOD(bool, projectHasUnsavedChanges, (const muse::io::path_t&), (const, override));
    MOCK_METHOD(void, removeProjectUnsavedChanges, (const muse::io::path_t&), (override));
    MOCK_METHOD(bool, isAutosaveOfNewlyCreatedProject, (const muse::io::path_t&), (const, override));
    MOCK_METHOD(muse::io::path_t, projectOriginalPath, (const muse::io::path_t&), (const, override));
    MOCK_METHOD(muse::io::path_t, projectAutoSavePath, (const muse::io::path_t&), (const, override));
    MOCK_METHOD(SessionRecovery, sessionRecovery, (const muse::io::paths_t&), (const, override));
};
}
