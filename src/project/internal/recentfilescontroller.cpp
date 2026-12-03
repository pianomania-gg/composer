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
#include "recentfilescontroller.h"

#include "composerbackgrounddialog.h"

#include "global/async/async.h"
#include "global/defer.h"
#include "global/serialization/json.h"

#include "multiwindows/resourcelockguard.h"

#include "app_config.h"

#ifdef QT_CONCURRENT_SUPPORTED
#include "global/concurrency/concurrent.h"
#endif

using namespace mu::project;
using namespace muse;
using namespace muse::async;

static const std::string RECENT_FILES_RESOURCE_NAME("RECENT_FILES");

void RecentFilesController::init()
{
    TRACEFUNC;

    m_dirty = true;

    multiwindowsProvider()->resourceChanged().onReceive(this, [this](const std::string& resourceName) {
        if (resourceName == RECENT_FILES_RESOURCE_NAME) {
            if (!m_isSaving) {
                m_dirty = true;

                m_recentFilesListChanged.notify();
            }
        }
    });
}

const RecentFilesList& RecentFilesController::recentFilesList() const
{
    TRACEFUNC;

    if (m_dirty) {
        const_cast<RecentFilesController*>(this)->loadRecentFilesList();
    }

    const_cast<RecentFilesController*>(this)->removeNonexistentFiles();

    return m_recentFilesList;
}

Notification RecentFilesController::recentFilesListChanged() const
{
    return m_recentFilesListChanged;
}

void RecentFilesController::prependRecentFile(const RecentFile& newFile)
{
    if (!newFile.isValid()) {
        return;
    }

    TRACEFUNC;

    RecentFilesList newList;
    newList.reserve(m_recentFilesList.size() + 1);
    newList.push_back(newFile);

    for (const RecentFile& file : m_recentFilesList) {
        if (file.path != newFile.path && fileSystem()->exists(file.path)) {
            newList.push_back(file);
        }
    }

    setRecentFilesList(newList, true);

    prependPlatformRecentFile(newFile.path);
}

void RecentFilesController::moveRecentFile(const muse::io::path_t& before, const RecentFile& after)
{
    bool moved = false;
    RecentFilesList newList = m_recentFilesList;

    for (RecentFile& file : newList) {
        if (file.path == before) {
            file = after;
            moved = true;
            break;
        }
    }

    if (moved) {
        setRecentFilesList(newList, true);
    }
}

void RecentFilesController::clearRecentFiles()
{
    setRecentFilesList({}, true);

    clearPlatformRecentFiles();
}

void RecentFilesController::prependPlatformRecentFile(const muse::io::path_t&) {}

void RecentFilesController::clearPlatformRecentFiles() {}

void RecentFilesController::loadRecentFilesList()
{
    RecentFilesList newList;

    DEFER {
        setRecentFilesList(newList, false);
    };

    RetVal<ByteArray> data;
    {
        mi::ReadResourceLockGuard lock_guard(multiwindowsProvider(), RECENT_FILES_RESOURCE_NAME);
        data = fileSystem()->readFile(configuration()->recentFilesJsonPath());
    }

    if (!data.ret || data.val.empty()) {
        data.val = configuration()->compatRecentFilesData();
    }

    if (data.val.empty()) {
        return;
    }

    std::string err;
    const JsonDocument json = JsonDocument::fromJson(data.val, &err);
    if (!err.empty()) {
        LOGE() << "Loading JSON failed: " << err;
        return;
    }

    if (!json.isArray()) {
        return;
    }

    const JsonArray array = json.rootArray();
    for (size_t i = 0; i < array.size(); ++i) {
        const JsonValue val = array.at(i);

        if (val.isString()) {
            newList.emplace_back(muse::io::path_t(val.toStdString()));
        } else if (val.isObject()) {
            const JsonObject obj = val.toObject();
            RecentFile file;
            file.path = obj["path"].toStdString();
            file.displayNameOverride = QString::fromStdString(obj["displayName"].toStdString());
            newList.emplace_back(std::move(file));
        } else {
            continue;
        }
    }
}

void RecentFilesController::removeNonexistentFiles()
{
    bool removed = false;

    RecentFilesList newList;
    newList.reserve(m_recentFilesList.size());

    for (const RecentFile& file : m_recentFilesList) {
        if (fileSystem()->exists(file.path)) {
            newList.push_back(file);
        } else {
            removed = true;
        }
    }

    if (removed) {
        setRecentFilesList(newList, false);

        async::Async::call(nullptr, [this, newList]() {
            saveRecentFilesList();

            m_recentFilesListChanged.notify();
        });
    }
}

void RecentFilesController::setRecentFilesList(const RecentFilesList& list, bool saveAndNotify)
{
    if (m_recentFilesList == list) {
        return;
    }

    m_recentFilesList = list;

    cleanUpMetaCache(list);

    if (saveAndNotify) {
        saveRecentFilesList();

        m_recentFilesListChanged.notify();
    }
}

void RecentFilesController::saveRecentFilesList()
{
    TRACEFUNC;

    m_isSaving = true;

    DEFER {
        m_isSaving = false;
    };

    JsonArray jsonArray;
    for (const RecentFile& file : m_recentFilesList) {
        if (!file.displayNameOverride.isEmpty()) {
            JsonObject obj;
            obj["path"] = file.path.toStdString();
            obj["displayName"] = file.displayNameOverride.toStdString();
            jsonArray << obj;
        } else {
            jsonArray << file.path.toStdString();
        }
    }

    JsonDocument json(jsonArray);

    {
        mi::WriteResourceLockGuard resource_guard(multiwindowsProvider(), RECENT_FILES_RESOURCE_NAME);
        Ret ret = fileSystem()->writeFile(configuration()->recentFilesJsonPath(), json.toJson());
        if (!ret) {
            LOGE() << "Failed to save recent files list: " << ret.toString();
        }
    }
}

RecentFilesController::CachedMeta RecentFilesController::cachedMeta(const muse::io::path_t& filePath) const
{
    const DateTime lastModified = fileSystem()->lastModified(filePath);
    auto it = m_metaCache.find(filePath);
    if (it != m_metaCache.cend() && it->second.lastModified == lastModified) {
        return it->second;
    }

    CachedMeta entry;
    entry.lastModified = lastModified;
    RetVal<ProjectMeta> rv = mscMetaReader()->readMeta(filePath);
    entry.ret = rv.ret;
    if (rv.ret) {
        entry.thumbnail = rv.val.thumbnail;
        // The meta reader escapes line breaks and quotes with a backslash; Home shows the credit on one line.
        QString composerCredit = rv.val.composer;
        composerCredit.replace(QStringLiteral("\\\n"), QStringLiteral(" ")).replace(QStringLiteral("\\\""), QStringLiteral("\""));
        entry.card.composer = composerCredit.simplified();
        const QString background = rv.val.additionalTags.value(composer::BackgroundTag).toString();
        if (!background.isEmpty()) {
            try {
                entry.card.background = composer::backgroundUrl(background, configuration()->composerBackgroundsPath().toQString());
            } catch (const std::exception& error) {
                LOGE() << "Home cannot show the background of " << filePath.toStdString() << ": " << error.what();
            }
        }
    }
    m_metaCache[filePath] = entry;
    return entry;
}

Promise<QPixmap> RecentFilesController::thumbnail(const muse::io::path_t& filePath) const
{
    return Promise<QPixmap>([this, filePath](auto resolve, auto reject) {
        if (filePath.empty()) {
            return reject(int(Ret::Code::UnknownError), "Invalid file specified");
        }
#ifdef QT_CONCURRENT_SUPPORTED
        Concurrent::run([this, filePath, resolve, reject]() {
            std::lock_guard lock(m_metaCacheMutex);
            const CachedMeta meta = cachedMeta(filePath);
            if (!meta.ret) {
                (void)reject(meta.ret.code(), meta.ret.toString());
            } else {
                (void)resolve(meta.thumbnail);
            }
        });
#else
        UNUSED(resolve);
        UNUSED(this);
        return reject(int(Ret::Code::NotSupported), "NotSupported");
#endif

        return Promise<QPixmap>::Result::unchecked();
    }, PromiseType::AsyncByBody);
}

Promise<RecentScoreCard> RecentFilesController::scoreCard(const muse::io::path_t& filePath) const
{
    return Promise<RecentScoreCard>([this, filePath](auto resolve, auto reject) {
        if (filePath.empty()) {
            return reject(int(Ret::Code::UnknownError), "Invalid file specified");
        }
#ifdef QT_CONCURRENT_SUPPORTED
        Concurrent::run([this, filePath, resolve, reject]() {
            std::lock_guard lock(m_metaCacheMutex);
            const CachedMeta meta = cachedMeta(filePath);
            if (!meta.ret) {
                (void)reject(meta.ret.code(), meta.ret.toString());
            } else {
                (void)resolve(meta.card);
            }
        });
#else
        UNUSED(resolve);
        UNUSED(this);
        return reject(int(Ret::Code::NotSupported), "NotSupported");
#endif

        return Promise<RecentScoreCard>::Result::unchecked();
    }, PromiseType::AsyncByBody);
}

void RecentFilesController::cleanUpMetaCache(const RecentFilesList& files)
{
#ifdef QT_CONCURRENT_SUPPORTED
    Concurrent::run([this, files] {
        std::lock_guard lock(m_metaCacheMutex);

        if (files.empty()) {
            m_metaCache.clear();
        } else {
            std::map<muse::io::path_t, CachedMeta> cleanedCache;

            for (const RecentFile& file : files) {
                auto it = m_metaCache.find(file.path);
                if (it != m_metaCache.cend()) {
                    cleanedCache[file.path] = it->second;
                }
            }

            m_metaCache = cleanedCache;
        }
    });
#else
    UNUSED(files);
#endif
}
