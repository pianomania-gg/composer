// SPDX-License-Identifier: GPL-3.0-only
#include "../pianomaniagame.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QThread>

#include <Windows.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <string>
#include <vector>

namespace {
QString associatedPianoExecutable()
{
    DWORD length = 0;
    HRESULT hr = AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, L".piano", L"open", nullptr, &length);
    if (FAILED(hr) || length == 0) {
        return {};
    }

    std::vector<wchar_t> buffer(static_cast<size_t>(length) + 1, L'\0');
    DWORD capacity = length;
    hr = AssocQueryStringW(ASSOCF_NOTRUNCATE, ASSOCSTR_EXECUTABLE, L".piano", L"open", buffer.data(), &capacity);
    if (FAILED(hr) || capacity == 0) {
        return {};
    }
    buffer.back() = L'\0';
    return QString::fromWCharArray(buffer.data());
}

void deliverResult(std::function<void(const QString& failure)> finished, const QString& failure)
{
    if (!finished) {
        return;
    }
    QCoreApplication* app = QCoreApplication::instance();
    if (!app || QThread::currentThread() == app->thread()) {
        finished(failure);
        return;
    }
    QMetaObject::invokeMethod(app, [callback = std::move(finished), failure]() {
        callback(failure);
    }, Qt::QueuedConnection);
}
}

bool mu::project::composer::pianomaniaGameCanOpenSong(const QString& path)
{
    if (!path.endsWith(QStringLiteral(".piano"), Qt::CaseInsensitive)) {
        return false;
    }
    const QString executable = pianomaniaWindowsExecutablePath(associatedPianoExecutable());
    if (executable.isEmpty()) {
        return false;
    }
    const QFileInfo info(executable);
    return info.exists() && info.isFile();
}

void mu::project::composer::openSongInPianomaniaGame(const QString& path,
                                                     std::function<void(const QString& failure)> finished)
{
    if (!pianomaniaGameCanOpenSong(path)) {
        deliverResult(std::move(finished), QStringLiteral("Pianomania can’t open this file."));
        return;
    }

    const std::wstring nativePath = QDir::toNativeSeparators(path).toStdWString();
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", nativePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) {
        deliverResult(std::move(finished), QStringLiteral("Pianomania can’t open this file."));
        return;
    }
    deliverResult(std::move(finished), QString());
}
