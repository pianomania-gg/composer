// SPDX-License-Identifier: GPL-3.0-only
#include "../pianomaniagame.h"

#include <Cocoa/Cocoa.h>

namespace {
NSString* const GameBundleIdentifier = @"com.sieverntakaolabs.pianomania.macos";

NSURL* gameThatOpens(const QString& path)
{
    NSURL* song = [NSURL fileURLWithPath:path.toNSString()];
    for (NSURL* app in [[NSWorkspace sharedWorkspace] URLsForApplicationsToOpenURL:song]) {
        if ([[NSBundle bundleWithURL:app].bundleIdentifier isEqualToString:GameBundleIdentifier]) {
            return app;
        }
    }
    return nil;
}
}

bool mu::project::composer::pianomaniaGameCanOpenSong(const QString& path)
{
    return gameThatOpens(path) != nil;
}

void mu::project::composer::openSongInPianomaniaGame(const QString& path,
                                                     std::function<void(const QString& failure)> finished)
{
    NSURL* game = gameThatOpens(path);
    if (game == nil) {
        finished(QStringLiteral("Pianomania can’t open this file."));
        return;
    }

    NSWorkspaceOpenConfiguration* configuration = [NSWorkspaceOpenConfiguration configuration];
    configuration.activates = YES;
    configuration.promptsUserIfNeeded = NO;
    [[NSWorkspace sharedWorkspace] openURLs:@[ [NSURL fileURLWithPath:path.toNSString()] ]
                       withApplicationAtURL:game
                              configuration:configuration
                          completionHandler:^(NSRunningApplication*, NSError* error) {
        QString failure = error == nil ? QString() : QString::fromNSString(error.localizedDescription);
        dispatch_async(dispatch_get_main_queue(), ^{
            finished(failure);
        });
    }];
}
