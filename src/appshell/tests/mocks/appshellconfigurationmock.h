// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <gmock/gmock.h>

#include "appshell/iappshellconfiguration.h"

namespace mu::appshell {
class AppShellConfigurationMock : public IAppShellConfiguration
{
public:
    MOCK_METHOD(bool, welcomeDialogShowOnStartup, (), (const, override));
    MOCK_METHOD(void, setWelcomeDialogShowOnStartup, (bool), (override));
    MOCK_METHOD(StartupModeType, startupModeType, (), (const, override));
    MOCK_METHOD(void, setStartupModeType, (StartupModeType), (override));
    MOCK_METHOD(muse::async::Notification, startupModeTypeChanged, (), (const, override));
    MOCK_METHOD(muse::io::path_t, startupScorePath, (), (const, override));
    MOCK_METHOD(void, setStartupScorePath, (const muse::io::path_t&), (override));
    MOCK_METHOD(muse::async::Notification, startupScorePathChanged, (), (const, override));
    MOCK_METHOD(std::string, handbookUrl, (), (const, override));
    MOCK_METHOD(std::string, museScoreUrl, (), (const, override));
    MOCK_METHOD(std::string, museScoreForumUrl, (), (const, override));
    MOCK_METHOD(std::string, museScoreContributionUrl, (), (const, override));
    MOCK_METHOD(std::string, museHubFreeMuseSoundsUrl, (), (const, override));
    MOCK_METHOD(std::string, musicXMLLicenseUrl, (), (const, override));
    MOCK_METHOD(std::string, musicXMLLicenseDeedUrl, (), (const, override));
    MOCK_METHOD(std::string, museScoreVersion, (), (const, override));
    MOCK_METHOD(std::string, museScoreRevision, (), (const, override));
    MOCK_METHOD(bool, isNotationNavigatorVisible, (), (const, override));
    MOCK_METHOD(void, setIsNotationNavigatorVisible, (bool), (const, override));
    MOCK_METHOD(muse::async::Notification, isNotationNavigatorVisibleChanged, (), (const, override));
    MOCK_METHOD(bool, needShowSplashScreen, (), (const, override));
    MOCK_METHOD(void, setNeedShowSplashScreen, (bool), (override));
    MOCK_METHOD(const QString&, preferencesDialogLastOpenedPageId, (), (const, override));
    MOCK_METHOD(void, setPreferencesDialogLastOpenedPageId, (const QString&), (override));
    MOCK_METHOD(void, startEditSettings, (), (override));
    MOCK_METHOD(void, applySettings, (), (override));
    MOCK_METHOD(void, rollbackSettings, (), (override));
    MOCK_METHOD(void, revertToFactorySettings, (bool, bool, bool), (const, override));
    MOCK_METHOD(muse::io::paths_t, sessionProjectsPaths, (), (const, override));
    MOCK_METHOD(muse::Ret, setSessionProjectsPaths, (const muse::io::paths_t&), (override));
};
}
