// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "downloaddirectoriesmodel.h"

#include <algorithm>

#include <QCoreApplication>
#include <QDateTime>
#include <QIcon>

#include "formatutils.h"
#include "rpc/pathutils.h"
#include "rpc/rpc.h"
#include "rpc/servers.h"
#include "rpc/torrent.h"
#include "rpc/serversettings.h"
#include "ui/itemmodels/modelutils.h"
#include "ui/screens/mainwindow/downloaddirectoriesmodel.h"

#include "desktoputils.h"
#include "settings.h"
#include "torrentsproxymodel.h"

namespace tremotesf {
    DownloadDirectoriesModel::DownloadDirectoriesModel(QObject* parent) : BaseTorrentsFiltersSettingsModel(parent) {
        const auto settings = Settings::instance();
        mDisplayFullDownloadDirectoryPath = settings->get_displayFullDownloadDirectoryPath();
        QObject::connect(settings, &Settings::displayFullDownloadDirectoryPathChanged, this, [this, settings] {
            mDisplayFullDownloadDirectoryPath = settings->get_displayFullDownloadDirectoryPath();
        });
    }

    QVariant DownloadDirectoriesModel::data(const QModelIndex& index, int role) const {
        if (!index.isValid()) {
            return {};
        }
        const DirectoryItem& item = mDirectories.at(static_cast<size_t>(index.row()));
        switch (role) {
        case static_cast<int>(Role::Directory):
            return item.directory;
        case Qt::DecorationRole: {
            return desktoputils::standardDirIcon();
        }
        case Qt::DisplayRole: {
            if (item.directory.isEmpty()) {
                //: Filter option of torrents list's download directory filter. %L1 is total number of torrents
                return qApp->translate("tremotesf", "All (%L1)").arg(item.torrents);
            }
            //: Filter option of torrents list's download directory filter. %1 is download directory, %L2 is number of torrents with that download directory
            const auto& text =
                mDisplayFullDownloadDirectoryPath ? item.displayDirectory : lastPathSegment(item.directory);
            if (item.freeSpace.has_value()) {
                //: Filter option of torrents list's download directory filter. %1 is download directory, %L2 is number of torrents, %3 is free space in that directory
                return qApp->translate("tremotesf", "%1 (%L2, %3 free)")
                    .arg(text)
                    .arg(item.torrents)
                    .arg(formatutils::formatByteSize(*item.freeSpace));
            }
            return qApp->translate("tremotesf", "%1 (%L2)").arg(text).arg(item.torrents);
        }
        case Qt::ToolTipRole:
            if (item.directory.isEmpty()) {
                return data(index, Qt::DisplayRole);
            }
            return item.displayDirectory;
        default:
            return {};
        }
    }

    int DownloadDirectoriesModel::rowCount(const QModelIndex&) const { return static_cast<int>(mDirectories.size()); }

    QModelIndex DownloadDirectoriesModel::indexForTorrentsProxyModelFilter() const {
        if (!torrentsProxyModel()) {
            return {};
        }
        const auto filter = torrentsProxyModel()->downloadDirectoryFilter();
        for (size_t i = 0, max = mDirectories.size(); i < max; ++i) {
            const auto& item = mDirectories[i];
            if (item.directory == filter) {
                return index(static_cast<int>(i));
            }
        }
        return {};
    }

    void DownloadDirectoriesModel::resetTorrentsProxyModelFilter() const {
        if (torrentsProxyModel()) {
            torrentsProxyModel()->setDownloadDirectoryFilter({});
        }
    }

    class DownloadDirectoriesModelUpdater final : public ModelListUpdater<
                                                      DownloadDirectoriesModel,
                                                      DownloadDirectoriesModel::DirectoryItem,
                                                      std::vector<DownloadDirectoriesModel::DirectoryItem>> {
    public:
        inline explicit DownloadDirectoriesModelUpdater(DownloadDirectoriesModel& model) : ModelListUpdater(model) {}

    protected:
        std::vector<DownloadDirectoriesModel::DirectoryItem>::iterator findNewItemForItem(
            std::vector<DownloadDirectoriesModel::DirectoryItem>& newItems,
            const DownloadDirectoriesModel::DirectoryItem& item
        ) override {
            return std::ranges::find(newItems, item.directory, &DownloadDirectoriesModel::DirectoryItem::directory);
        }

        bool updateItem(
            DownloadDirectoriesModel::DirectoryItem& item,
            // NOLINTNEXTLINE(cppcoreguidelines-rvalue-reference-param-not-moved)
            DownloadDirectoriesModel::DirectoryItem&& newItem
        ) override {
            bool changed = false;
            if (item.torrents != newItem.torrents) {
                item.torrents = newItem.torrents;
                changed = true;
            }
            if (item.freeSpace != newItem.freeSpace) {
                item.freeSpace = newItem.freeSpace;
                changed = true;
            }
            return changed;
        }

        DownloadDirectoriesModel::DirectoryItem
        createItemFromNewItem(DownloadDirectoriesModel::DirectoryItem&& newItem) override {
            return DownloadDirectoriesModel::DirectoryItem{std::move(newItem)};
        }
    };

    void DownloadDirectoriesModel::update() {
        if (!rpc()) {
            return;
        }

        const QString serverName = Servers::instance()->currentServerName();
        const auto cacheKey = [&serverName](const QString& directory) { return serverName + u'\n' + directory; };
        const auto cachedFreeSpace = [&](const QString& directory) -> std::optional<qint64> {
            const auto found = mFreeSpaceCache.constFind(cacheKey(directory));
            return found != mFreeSpaceCache.cend() ? found->value : std::nullopt;
        };

        std::vector<DirectoryItem> directories;
        directories.push_back({.torrents = rpc()->torrentsCount()});
        for (const auto& torrent : rpc()->torrents()) {
            const QString& directory = torrent->data().downloadDirectory;
            auto found = std::ranges::find(directories, directory, &DirectoryItem::directory);
            if (found == directories.end()) {
                directories.push_back(
                    {.directory = directory,
                     .displayDirectory = toNativeSeparators(directory, rpc()->serverSettings()->data().pathOs),
                     .torrents = 1,
                     .freeSpace = cachedFreeSpace(directory)}
                );
            } else {
                ++(found->torrents);
            }
        }

        DownloadDirectoriesModelUpdater updater(*this);
        updater.update(mDirectories, std::move(directories));
        requestFreeSpaces();
    }

    void DownloadDirectoriesModel::requestFreeSpaces() {
        if (!rpc() || !rpc()->isConnected()) {
            return;
        }

        constexpr qint64 refreshIntervalMs = 60 * 1000;
        // A request is cancelled without invoking its callback if the connection drops, so do not
        // keep a directory blocked forever waiting for a response that will never arrive.
        constexpr qint64 pendingTimeoutMs = 15 * 1000;
        const QString serverName = Servers::instance()->currentServerName();
        const auto now = QDateTime::currentDateTime();
        Rpc* const requestRpc = rpc();

        for (const auto& item : mDirectories) {
            if (item.directory.isEmpty()) {
                continue;
            }
            const QString key = serverName + u'\n' + item.directory;
            const auto pending = mPendingFreeSpaceRequests.constFind(key);
            if (pending != mPendingFreeSpaceRequests.cend() && pending->msecsTo(now) < pendingTimeoutMs) {
                continue;
            }
            const auto cached = mFreeSpaceCache.constFind(key);
            if (cached != mFreeSpaceCache.cend() && cached->requestedAt.isValid()
                && cached->requestedAt.msecsTo(now) < refreshIntervalMs) {
                continue;
            }

            mPendingFreeSpaceRequests.insert(key, now);
            requestRpc->requestFreeSpaceForPath(
                item.directory,
                this,
                [this, requestRpc, key, directory = item.directory](std::optional<qint64> freeSpace) {
                    mPendingFreeSpaceRequests.remove(key);
                    if (rpc() != requestRpc) {
                        return;
                    }
                    const auto requestTime = QDateTime::currentDateTime();
                    auto cacheEntry = mFreeSpaceCache.find(key);
                    if (freeSpace) {
                        if (cacheEntry != mFreeSpaceCache.end()) {
                            cacheEntry->value = freeSpace;
                            cacheEntry->requestedAt = requestTime;
                        } else {
                            mFreeSpaceCache.insert(key, {.value = freeSpace, .requestedAt = requestTime});
                        }
                    } else if (cacheEntry != mFreeSpaceCache.end()) {
                        // Keep the last known value and retry after the regular refresh interval.
                        cacheEntry->requestedAt = requestTime;
                    } else {
                        mFreeSpaceCache.insert(key, {.value = std::nullopt, .requestedAt = requestTime});
                    }

                    const auto found = std::ranges::find(mDirectories, directory, &DirectoryItem::directory);
                    if (found == mDirectories.end()) {
                        return;
                    }
                    const auto newValue = freeSpace ? freeSpace : found->freeSpace;
                    if (found->freeSpace == newValue) {
                        return;
                    }
                    found->freeSpace = newValue;
                    const auto modelIndex = index(static_cast<int>(found - mDirectories.begin()));
                    emit dataChanged(modelIndex, modelIndex, {Qt::DisplayRole});
                }
            );
        }
    }
}
