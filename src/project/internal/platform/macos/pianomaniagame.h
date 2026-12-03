// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QString>

#include <functional>

namespace mu::project::composer {
// True when a copy of the Pianomania game on this Mac can open this song. A game from before song
// hand-off declares no song document type, so macOS doesn't offer it and neither does Composer.
bool pianomaniaGameCanOpenSong(const QString& path);

// Opens an exported song in that game: launches it, or brings it forward, and hands it the file to
// import. macOS gives .pm to the app that opens Perl modules, so the game is named explicitly.
// `finished` runs on the main thread with an empty string, or the reason the game didn't open.
void openSongInPianomaniaGame(const QString& path, std::function<void(const QString& failure)> finished);
}
