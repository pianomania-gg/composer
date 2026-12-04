// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QString>

#include <functional>

namespace mu::project::composer {
// True when an installed copy of the Pianomania game can open this .piano song file.
// On macOS, Launch Services lists a game build that declares the gg.pianomania.song document type.
// On Windows, the .piano file association must resolve to an existing Pianomania.exe.
bool pianomaniaGameCanOpenSong(const QString& path);

// Opens an exported song in the Pianomania game: launches it, or brings it forward, and hands it
// the .piano file to import.
// `finished` runs on the main thread with an empty string, or the reason the game didn't open.
void openSongInPianomaniaGame(const QString& path, std::function<void(const QString& failure)> finished);

// Pure helper for Windows .piano association checks: returns the cleaned absolute executable path
// when `associatedExecutable` names Pianomania.exe (not Pianomania Composer.exe or another app),
// or an empty string otherwise.
inline QString pianomaniaWindowsExecutablePath(const QString& associatedExecutable)
{
    QString cleaned = associatedExecutable.trimmed();
    if (cleaned.size() >= 2 && cleaned.front() == QLatin1Char('"') && cleaned.back() == QLatin1Char('"')) {
        cleaned = cleaned.mid(1, cleaned.size() - 2).trimmed();
    }
    if (cleaned.isEmpty()) {
        return {};
    }
    const bool isDriveAbsolute = cleaned.size() >= 3
        && cleaned[0].isLetter()
        && cleaned[1] == QLatin1Char(':')
        && (cleaned[2] == QLatin1Char('\\') || cleaned[2] == QLatin1Char('/'));
    const bool isUncAbsolute = cleaned.startsWith(QLatin1String("\\\\"));
    if (!isDriveAbsolute && !isUncAbsolute) {
        return {};
    }
    const qsizetype lastBackslash = cleaned.lastIndexOf(QLatin1Char('\\'));
    const qsizetype lastSlash = cleaned.lastIndexOf(QLatin1Char('/'));
    const qsizetype separator = lastBackslash > lastSlash ? lastBackslash : lastSlash;
    const QString fileName = separator >= 0 ? cleaned.mid(separator + 1) : cleaned;
    if (fileName.compare(QStringLiteral("Pianomania.exe"), Qt::CaseInsensitive) != 0) {
        return {};
    }
    return cleaned;
}
}
