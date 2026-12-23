// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <gmock/gmock.h>

#include "appshell/internal/isessionsmanager.h"

namespace mu::appshell {
class SessionsManagerMock : public ISessionsManager
{
public:
    MOCK_METHOD(bool, hasProjectsForRestore, (), (override));
    MOCK_METHOD(project::SessionRecovery, recovery, (), (const, override));
    MOCK_METHOD(void, restore, (const muse::io::paths_t&), (override));
    MOCK_METHOD(void, reset, (), (override));
};
}
