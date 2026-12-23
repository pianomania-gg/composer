// SPDX-License-Identifier: GPL-3.0-only
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "async/processevents.h"
#include "modularity/ioc.h"

#include "actions/tests/mocks/actionsdispatchermock.h"
#include "global/tests/mocks/interactivemock.h"
#include "mocks/appshellconfigurationmock.h"
#include "mocks/multiwindowsprovidermock.h"
#include "mocks/projectautosavermock.h"
#include "mocks/sessionsmanagermock.h"

#include "appshell/internal/startupscenario.h"

using namespace mu::appshell;
using namespace muse;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

namespace {
const std::string MODULE("startup-scenario-tests");
const UriQuery HOME("musescore://home");
const UriQuery NOTATION("musescore://notation");
const UriQuery WELCOME("musescore://welcomedialog");
const UriQuery RESTORE("musescore://restoresession");
const io::path_t UNSAVED_SCORE("/scores/Minuet.mscz");

async::Promise<Val> answered(const Val& value)
{
    return async::make_promise<Val>([value](auto resolve, auto) { return resolve(value); });
}

async::Promise<Val> closedWithoutAnswer()
{
    return async::make_promise<Val>([](auto, auto reject) { return reject(int(Ret::Code::Cancel), "cancel"); });
}
}

class AppShell_StartupScenarioTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        auto* global = modularity::globalIoc();
        global->registerExport<mi::IMultiWindowsProvider>(MODULE, m_windows);
        global->registerExport<IAppShellConfiguration>(MODULE, m_configuration);
        auto* context = modularity::ioc(m_context);
        context->registerExport<IInteractive>(MODULE, m_interactive);
        context->registerExport<actions::IActionsDispatcher>(MODULE, m_dispatcher);
        context->registerExport<ISessionsManager>(MODULE, m_sessions);
        context->registerExport<mu::project::IProjectAutoSaver>(MODULE, m_autoSaver);

        ON_CALL(*m_windows, windowCount()).WillByDefault(Return(1));
        ON_CALL(*m_configuration, startupModeType()).WillByDefault(Return(StartupModeType::StartEmpty));
        ON_CALL(*m_configuration, welcomeDialogShowOnStartup()).WillByDefault(Return(true));
        ON_CALL(*m_interactive, opened()).WillByDefault(Return(m_opened));
        ON_CALL(*m_interactive, open(_)).WillByDefault([](const UriQuery&) { return answered(Val()); });

        mu::project::SessionRecovery recovery;
        recovery.projectsToReopen = { UNSAVED_SCORE };
        ON_CALL(*m_sessions, recovery()).WillByDefault(Return(recovery));
    }

    void TearDown() override
    {
        auto* global = modularity::globalIoc();
        global->unregister<mi::IMultiWindowsProvider>(MODULE);
        global->unregister<IAppShellConfiguration>(MODULE);
        auto* context = modularity::ioc(m_context);
        context->unregister<IInteractive>(MODULE);
        context->unregister<actions::IActionsDispatcher>(MODULE);
        context->unregister<ISessionsManager>(MODULE);
        context->unregister<mu::project::IProjectAutoSaver>(MODULE);
    }

    // Launches to `page`, which reports itself open the way the main window does.
    void launch(const UriQuery& page = HOME)
    {
        EXPECT_CALL(*m_interactive, open(page));
        m_scenario.runAfterSplashScreen();
        m_opened.send(page.uri());
        // The first pass runs an answered dialog, the second what follows from its answer.
        async::processMessages();
        async::processMessages();
    }

    void crashedLastTime()
    {
        ON_CALL(*m_sessions, hasProjectsForRestore()).WillByDefault(Return(true));
    }

    modularity::ContextPtr m_context = std::make_shared<modularity::Context>(1);
    std::shared_ptr<NiceMock<mi::MultiWindowsProviderMock> > m_windows = std::make_shared<NiceMock<mi::MultiWindowsProviderMock> >();
    std::shared_ptr<NiceMock<AppShellConfigurationMock> > m_configuration = std::make_shared<NiceMock<AppShellConfigurationMock> >();
    std::shared_ptr<NiceMock<InteractiveMock> > m_interactive = std::make_shared<NiceMock<InteractiveMock> >();
    std::shared_ptr<NiceMock<actions::ActionsDispatcherMock> > m_dispatcher = std::make_shared<NiceMock<actions::ActionsDispatcherMock> >();
    std::shared_ptr<NiceMock<SessionsManagerMock> > m_sessions = std::make_shared<NiceMock<SessionsManagerMock> >();
    std::shared_ptr<NiceMock<mu::project::ProjectAutoSaverMock> > m_autoSaver
        = std::make_shared<NiceMock<mu::project::ProjectAutoSaverMock> >();
    async::Channel<Uri> m_opened;
    StartupScenario m_scenario { m_context };
};

TEST_F(AppShell_StartupScenarioTests, WelcomeOpensOverHome)
{
    EXPECT_CALL(*m_interactive, open(WELCOME)).Times(1);
    launch();
}

TEST_F(AppShell_StartupScenarioTests, WelcomeStaysAwayOnceTurnedOff)
{
    ON_CALL(*m_configuration, welcomeDialogShowOnStartup()).WillByDefault(Return(false));
    EXPECT_CALL(*m_interactive, open(WELCOME)).Times(0);
    launch();
}

TEST_F(AppShell_StartupScenarioTests, WelcomeStaysAwayFromFurtherWindows)
{
    ON_CALL(*m_windows, windowCount()).WillByDefault(Return(2));
    EXPECT_CALL(*m_interactive, open(WELCOME)).Times(0);
    launch();
}

TEST_F(AppShell_StartupScenarioTests, WelcomeStaysAwayWhenAScoreOpens)
{
    m_scenario.setStartupScoreFile(mu::project::ProjectFile(UNSAVED_SCORE));
    EXPECT_CALL(*m_interactive, open(WELCOME)).Times(0);
    launch(NOTATION);
}

TEST_F(AppShell_StartupScenarioTests, YesRestoresTheSession)
{
    crashedLastTime();
    EXPECT_CALL(*m_interactive, open(WELCOME)).Times(0);
    EXPECT_CALL(*m_interactive, open(RESTORE)).WillOnce(Return(answered(Val(true))));
    EXPECT_CALL(*m_sessions, restore(io::paths_t { UNSAVED_SCORE })).Times(1);
    EXPECT_CALL(*m_autoSaver, removeProjectUnsavedChanges(_)).Times(0);
    launch();
}

TEST_F(AppShell_StartupScenarioTests, NoDiscardsTheUnsavedChanges)
{
    crashedLastTime();
    EXPECT_CALL(*m_interactive, open(RESTORE)).WillOnce(Return(answered(Val(false))));
    EXPECT_CALL(*m_sessions, restore(_)).Times(0);
    EXPECT_CALL(*m_autoSaver, removeProjectUnsavedChanges(UNSAVED_SCORE)).Times(1);
    EXPECT_CALL(*m_sessions, reset()).Times(1);
    launch();
}

TEST_F(AppShell_StartupScenarioTests, ClosingTheRestoreQuestionKeepsTheUnsavedChanges)
{
    crashedLastTime();
    EXPECT_CALL(*m_interactive, open(RESTORE)).WillOnce(Return(closedWithoutAnswer()));
    EXPECT_CALL(*m_sessions, restore(_)).Times(0);
    EXPECT_CALL(*m_autoSaver, removeProjectUnsavedChanges(_)).Times(0);
    EXPECT_CALL(*m_sessions, reset()).Times(0);
    launch();
}
