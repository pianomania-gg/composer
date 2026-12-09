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

#include <csignal>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <QApplication>
#include <QStyleHints>
#include <QQuickWindow>
#ifndef Q_OS_WASM
// Qt for WebAssembly ships no SSL backend, so QSslSocket does not exist there.
#include <QSslSocket>
#endif

#include "appfactory.h"
#include "internal/commandlineparser.h"
#include "global/iapplication.h"

#include "muse_framework_config.h"
#include "app_config.h"

#include "log.h"

#ifndef MUSE_MODULE_DIAGNOSTICS_CRASHPAD_CLIENT
//! Says which signal killed the process, then lets that same signal end it, so the
//! operating system records the faulting thread (on macOS, a crash report naming it).
//! Only async-signal-safe calls belong here: no logger, no allocation, no exit(), which
//! would run static destructors while other threads still use them.
static void crashCallback(int signum)
{
    static constexpr char SIGILL_MESSAGE[] = "Composer crashed with SIGILL (illegal instruction)\n";
    static constexpr char SIGSEGV_MESSAGE[] = "Composer crashed with SIGSEGV (invalid memory reference)\n";
    static constexpr char SIGFPE_MESSAGE[] = "Composer crashed with SIGFPE (arithmetic error)\n";
    static constexpr char OTHER_MESSAGE[] = "Composer crashed with a fatal signal\n";

    const char* message = OTHER_MESSAGE;
    size_t length = sizeof(OTHER_MESSAGE) - 1;
    switch (signum) {
    case SIGILL:
        message = SIGILL_MESSAGE;
        length = sizeof(SIGILL_MESSAGE) - 1;
        break;
    case SIGSEGV:
        message = SIGSEGV_MESSAGE;
        length = sizeof(SIGSEGV_MESSAGE) - 1;
        break;
    case SIGFPE:
        message = SIGFPE_MESSAGE;
        length = sizeof(SIGFPE_MESSAGE) - 1;
        break;
    }
#ifdef _WIN32
    _write(2, message, static_cast<unsigned int>(length));
#else
    [[maybe_unused]] const ssize_t written = write(STDERR_FILENO, message, length);
#endif

    std::signal(signum, SIG_DFL);
    std::raise(signum);
}

#endif

static void app_init_qrc()
{
    Q_INIT_RESOURCE(app);

#ifdef Q_OS_WIN
    Q_INIT_RESOURCE(app_win);
#endif
}

int main(int argc, char** argv)
{
#ifndef MUSE_MODULE_DIAGNOSTICS_CRASHPAD_CLIENT
    signal(SIGSEGV, crashCallback);
    signal(SIGILL, crashCallback);
    signal(SIGFPE, crashCallback);
#endif

    // ====================================================
    // Setup global Qt application variables
    // ====================================================

    app_init_qrc();

    qputenv("QT_STYLE_OVERRIDE", "Fusion");
    qputenv("QML_DISABLE_DISK_CACHE", "true");

    // HACK: Workaround for crash #28840. This disables the incremental GC
    if (!qEnvironmentVariableIsSet("MU_QV4_GC_TIMELIMIT")) {
        qputenv("QV4_GC_TIMELIMIT", "0");
    }

    if (!qEnvironmentVariableIsSet("QT_QUICK_FLICKABLE_WHEEL_DECELERATION")) {
        qputenv("QT_QUICK_FLICKABLE_WHEEL_DECELERATION", "5000");
    }

#ifdef Q_OS_LINUX
    if (qEnvironmentVariable("MU_QT_QPA_PLATFORM") != "offscreen") {
        qputenv("QT_QPA_PLATFORMTHEME", "gtk3");
    }

    //! NOTE Forced X11, with Wayland there are a number of problems now
    if (qEnvironmentVariable("MU_QT_QPA_PLATFORM") == "") {
        qputenv("QT_QPA_PLATFORM", "xcb");
    }
#endif

#ifdef Q_OS_WIN
    // NOTE: There are some problems with rendering the application window on some integrated graphics processors
    //       see https://github.com/musescore/MuseScore/issues/8270
    if (!qEnvironmentVariableIsSet("QT_OPENGL_BUGLIST")) {
        qputenv("QT_OPENGL_BUGLIST", ":/resources/win_opengl_buglist.json");
    }
#endif

    QGuiApplication::styleHints()->setMousePressAndHoldInterval(250);

    // Product profiles own separate settings, caches, and recent-score lists.
    QCoreApplication::setApplicationName("PianomaniaComposer-" PIANOMANIA_COMPOSER_PROFILE);
    QGuiApplication::setApplicationDisplayName(QStringLiteral(MUSE_APP_TITLE));
    QCoreApplication::setOrganizationName("Pianomania");
    QCoreApplication::setOrganizationDomain("pianomania.gg");
    QCoreApplication::setApplicationVersion(MUSE_APP_VERSION);

#if !defined(Q_OS_WIN) && !defined(Q_OS_DARWIN) && !defined(Q_OS_WASM)
    // Any OS that uses Freedesktop.org Desktop Entry Specification (e.g. Linux, BSD)
#ifndef MUSE_APP_INSTALL_SUFFIX
#define MUSE_APP_INSTALL_SUFFIX ""
#endif
    QGuiApplication::setDesktopFileName("org.musescore.MuseScore" MUSE_APP_INSTALL_SUFFIX);
#endif

    using namespace muse;
    using namespace mu::app;

    auto fixSslBackend = []() {
#ifdef Q_OS_WIN
        // NOTE: Force schannel backend. Qt prefers OpenSSL when qopensslbackend.dll
        //       is present, which can crash on ABI mismatch with bundled OpenSSL.
        //       see https://github.com/musescore/MuseScore/issues/33401
        QSslSocket::setActiveBackend("schannel");
#endif
    };

    // ====================================================
    // Parse command line options
    // ====================================================
#ifdef MUE_ENABLE_CONSOLEAPP
    CommandLineParser commandLineParser;
    commandLineParser.init();
    commandLineParser.parse(argc, argv);

    IApplication::RunMode runMode = commandLineParser.runMode();
    QCoreApplication* qapp = nullptr;

#ifdef Q_OS_WASM
    // Headless converter: no GUI/canvas. QCoreApplication avoids the wasm platform
    // plugin (QWasmIntegration) which would require a DOM canvas.
    (void)runMode;
    qapp = new QCoreApplication(argc, argv);
#else
    if (runMode == IApplication::RunMode::AudioPluginRegistration) {
        qapp = new QCoreApplication(argc, argv);
    } else {
        qapp = new QApplication(argc, argv);
    }
#endif

    fixSslBackend();

    commandLineParser.processBuiltinArgs(*qapp);
    CmdOptions opt = commandLineParser.options();

#ifdef Q_OS_WASM
    // Headless converter: force ConsoleApp run mode (GuiApp would pull GUI init).
    opt.runMode = IApplication::RunMode::ConsoleApp;
#endif

#else
    QCoreApplication* qapp = new QApplication(argc, argv);

    fixSslBackend();

    CmdOptions opt;
    opt.runMode = IApplication::RunMode::GuiApp;
#endif

    AppFactory f;
    std::shared_ptr<muse::IApplication> app = f.newApp(opt);

    app->setup();

    app->setupNewContext();

#ifdef Q_OS_WASM
    // Don't enter the Qt event loop; the Emscripten runtime stays alive
    // (EXIT_RUNTIME=0) so JS can call the Embind pmConvert(). Retain app so the
    // modules + IoC context that pmConvert uses survive past main()'s return.
    static std::shared_ptr<muse::IApplication> s_keepAlive = app;
    return 0;
#endif

#ifndef Q_OS_WASM
    LOGI() << QString("SSL Info: supported: %1, build: %2, runtime: %3, active backend: %4, available backends: %5")
        .arg(QSslSocket::supportsSsl())
        .arg(QSslSocket::sslLibraryBuildVersionString())
        .arg(QSslSocket::sslLibraryVersionString())
        .arg(QSslSocket::activeBackend())
        .arg(QSslSocket::availableBackends().join(", "));
#endif

    // ====================================================
    // Run main loop
    // ====================================================
    int code = qapp->exec();

    // ====================================================
    // Quit
    // ====================================================

    app->finish();

    delete qapp;

    LOGI() << "Goodbye!! code: " << code;
    return code;
}
