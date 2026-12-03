// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <functional>
#include <string>

#include "io/path.h"

#include "../iprojectautosaver.h"

namespace mu::project {
//! Decides what a crashed session can bring back. Saved scores come from the session list.
//! Never-saved scores come from their files, because a window that crashed after another
//! window quit normally is no longer in the session list.
SessionRecovery planSessionRecovery(const muse::io::paths_t& sessionProjectsPaths, const muse::io::paths_t& unsavedProjectFiles,
                                    const std::function<bool(const muse::io::path_t&)>& isUnsavedProjectFile,
                                    const std::function<bool(const muse::io::path_t&)>& canReopenSavedProject);

//! One plain sentence for each kind of score the restore can't bring back, or an empty string
std::string whatCannotBeRestoredText(const SessionRecovery& recovery);
}
