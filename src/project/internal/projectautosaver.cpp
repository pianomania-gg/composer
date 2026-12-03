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
#include "projectautosaver.h"

#include <algorithm>

#include "engraving/infrastructure/mscio.h"

#include "sessionrecovery.h"

#include "defer.h"
#include "log.h"

using namespace muse;
using namespace mu::project;

//! Autosave this long after the player stops changing the score, so a crash loses seconds of work,
//! not the minutes left before the next interval save
static constexpr int SAVE_AFTER_CHANGE_DELAY_MSEC = 3000;

void ProjectAutoSaver::init()
{
    m_timer.setSingleShot(true);
    m_timer.setTimerType(Qt::VeryCoarseTimer);
    m_timer.setInterval(configuration()->autoSaveIntervalMinutes() * 60000);

    QObject::connect(&m_timer, &QTimer::timeout, [this]() { onTrySave(); });

    m_saveAfterChangeTimer.setSingleShot(true);
    m_saveAfterChangeTimer.setInterval(SAVE_AFTER_CHANGE_DELAY_MSEC);

    QObject::connect(&m_saveAfterChangeTimer, &QTimer::timeout, [this]() { onTrySave(); });

    if (configuration()->isAutoSaveEnabled()) {
        m_timer.start();
    }

    configuration()->autoSaveEnabledChanged().onReceive(this, [this](bool enabled) {
        if (enabled != m_timer.isActive()) {
            if (enabled) {
                m_timer.start();
            } else {
                m_timer.stop();
                m_saveAfterChangeTimer.stop();
            }
        }
    });

    configuration()->autoSaveIntervalChanged().onReceive(this, [this](int minutes) {
        m_timer.setInterval(minutes * 60000);
    });

    update();

    globalContext()->currentProjectChanged().onNotify(this, [this]() {
        m_saveAfterChangeTimer.stop();

        if (auto project = currentProject()) {
            //! The session names a never-saved score by its unsaved file, so write that file as soon as
            //! the score opens. This includes imported files, which are never-saved scores too.
            if (project->isNewlyCreated()) {
                Ret ret = project->save(configuration()->newProjectTemporaryPath(), SaveMode::AutoSave);
                if (!ret) {
                    LOGE() << "[autosave] failed to save project, err: " << ret.toString();
                }
            }

            project->pathChanged().onNotify(this, [this]() {
                update();
            });

            project->needSave().notification.onNotify(this, [this]() {
                update();
            });

            project->masterNotation()->notation()->undoStack()->changesChannel().onReceive(this, [this](const notation::ScoreChanges&) {
                if (configuration()->isAutoSaveEnabled()) {
                    m_saveAfterChangeTimer.start();
                }
            });
        }

        update();
    });
}

bool ProjectAutoSaver::projectHasUnsavedChanges(const muse::io::path_t& projectPath) const
{
    muse::io::path_t autoSavePath = projectAutoSavePath(projectPath);
    return fileSystem()->exists(autoSavePath);
}

void ProjectAutoSaver::removeProjectUnsavedChanges(const muse::io::path_t& projectPath)
{
    muse::io::path_t path = projectPath;
    if (!isAutosaveOfNewlyCreatedProject(projectPath)) {
        path = projectAutoSavePath(projectPath);
    }

    fileSystem()->remove(path);
}

bool ProjectAutoSaver::isAutosaveOfNewlyCreatedProject(const muse::io::path_t& projectPath) const
{
    return io::dirpath(projectPath) == configuration()->unsavedProjectsPath();
}

muse::io::path_t ProjectAutoSaver::projectOriginalPath(const muse::io::path_t& projectAutoSavePath) const
{
    IF_ASSERT_FAILED(io::suffix(projectAutoSavePath) == AUTOSAVE_SUFFIX) {
        return engraving::mainFilePath(projectAutoSavePath);
    }

    muse::io::path_t withoutAutosaveSuffix = io::filename(projectAutoSavePath, false);

    return engraving::mainFilePath(io::absoluteDirpath(projectAutoSavePath).appendingComponent(withoutAutosaveSuffix));
}

muse::io::path_t ProjectAutoSaver::projectAutoSavePath(const muse::io::path_t& projectPath) const
{
    return engraving::containerPath(projectPath).appendingSuffix(AUTOSAVE_SUFFIX);
}

SessionRecovery ProjectAutoSaver::sessionRecovery(const muse::io::paths_t& sessionProjectsPaths) const
{
    io::paths_t unsavedProjectFiles;
    const io::path_t unsavedProjectsPath = configuration()->unsavedProjectsPath();
    if (fileSystem()->exists(unsavedProjectsPath)) {
        RetVal<io::paths_t> files = fileSystem()->scanFiles(unsavedProjectsPath, { "*." + engraving::MSCZ }, io::ScanMode::FilesInCurrentDir);
        if (files.ret) {
            unsavedProjectFiles = files.val;
            std::sort(unsavedProjectFiles.begin(), unsavedProjectFiles.end());
        } else {
            LOGE() << "[autosave] failed to read unsaved scores, err: " << files.ret.toString();
        }
    }

    return planSessionRecovery(sessionProjectsPaths, unsavedProjectFiles,
                               [this](const io::path_t& path) { return isAutosaveOfNewlyCreatedProject(path); },
                               [this](const io::path_t& path) {
        return fileSystem()->exists(path) || projectHasUnsavedChanges(path);
    });
}

INotationProjectPtr ProjectAutoSaver::currentProject() const
{
    return globalContext()->currentProject();
}

void ProjectAutoSaver::update()
{
    TRACEFUNC;

    //! Keep a score's unsaved changes on disk while it is open with changes that aren't saved.
    //! A never-saved score keeps its unsaved file until it is saved or closed.
    muse::io::path_t projectPathWithUnsavedChanges;

    auto project = currentProject();
    if (project && (project->isNewlyCreated() || project->needSave().val)) {
        projectPathWithUnsavedChanges = projectPath(project);
    }

    if (!m_projectPathWithUnsavedChanges.empty()
        && m_projectPathWithUnsavedChanges != projectPathWithUnsavedChanges) {
        removeProjectUnsavedChanges(m_projectPathWithUnsavedChanges);
    }

    m_projectPathWithUnsavedChanges = projectPathWithUnsavedChanges;
}

void ProjectAutoSaver::onTrySave()
{
    TRACEFUNC;

    DEFER {
        if (configuration()->isAutoSaveEnabled()) {
            m_timer.start();
        }
    };

    INotationProjectPtr project = globalContext()->currentProject();
    if (!project) {
        LOGD() << "[autosave] no project";
        return;
    }

    if (!project->needAutoSave()) {
        LOGD() << "[autosave] project does not need save";
        return;
    }

    if (!project->canSave()) {
        LOGD() << "[autosave] project could not be saved";
        return;
    }

    muse::io::path_t projectPath = this->projectPath(project);
    muse::io::path_t savePath = project->isNewlyCreated() ? projectPath : projectAutoSavePath(projectPath);

    Ret ret = project->save(savePath, SaveMode::AutoSave);
    if (!ret) {
        LOGE() << "[autosave] failed to save project, err: " << ret.toString();
        return;
    }

    project->setNeedAutoSave(false);

    LOGD() << "[autosave] successfully saved project";
}

muse::io::path_t ProjectAutoSaver::projectPath(INotationProjectPtr project) const
{
    return project->isNewlyCreated() ? configuration()->newProjectTemporaryPath() : project->path();
}
