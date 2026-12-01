// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "torrentfilesmodel.h"

#include <QFileInfo>
#include <QStringBuilder>
#include <QStringList>

#include "coroutines/threadpool.h"
#include "log/log.h"
#include "rpc/mounteddirectoriesutils.h"
#include "rpc/torrent.h"
#include "rpc/serversettings.h"
#include "rpc/rpc.h"
#include "ui/itemmodels/torrentfilestreebuilder.h"

using namespace Qt::StringLiterals;

namespace tremotesf {
    namespace {
        std::vector<int> idsFromIndexes(const QList<QModelIndex>& indexes) {
            std::vector<int> ids{};
            // at least indexes.size(), but may be more
            ids.reserve(static_cast<size_t>(indexes.size()));
            for (const QModelIndex& index : indexes) {
                auto entry = static_cast<TorrentFilesModelEntry*>(index.internalPointer());
                entry->getFileIds(ids);
            }
            std::ranges::sort(ids);
            const auto toErase = std::ranges::unique(ids);
            ids.erase(toErase.begin(), toErase.end());
            return ids;
        }

        std::pair<std::unique_ptr<TorrentFilesModelEntry>, std::vector<TorrentFilesModelEntry*>>
        doCreateTree(const std::vector<TorrentFile>& files) {
            TorrentFilesTreeBuilder builder(files.size());
            for (const TorrentFile& file : files) {
                builder.addFile(
                    file.pathParts(),
                    true,
                    file.size,
                    file.completedSize,
                    file.wanted,
                    TorrentFilesModelEntry::fromFilePriority(file.priority)
                );
            }
            builder.calculateDirectoriesRecursively();
            return {std::move(builder.rootEntry), std::move(builder.files)};
        }
    }

    TorrentFilesModel::TorrentFilesModel(Rpc* rpc, QObject* parent)
        : BaseTorrentFilesModel(
              {Column::Name, Column::Size, Column::ProgressBar, Column::Progress, Column::Priority, Column::Id}, parent
          ) {
        setRpc(rpc);
    }

    TorrentFilesModel::~TorrentFilesModel() {
        if (mTorrent) {
            mTorrent->setFilesEnabled(false);
        }
    }

    Torrent* TorrentFilesModel::torrent() const { return mTorrent; }

    void TorrentFilesModel::setTorrent(Torrent* torrent, bool oldTorrentDestroyed) {
        if (torrent == mTorrent) {
            return;
        }
        if (mTorrent && !oldTorrentDestroyed) {
            QObject::disconnect(mTorrent, nullptr, this, nullptr);
            mTorrent->setFilesEnabled(false);
        }
        mTorrent = torrent;
        resetTree();
        mCoroutineScope.cancelAll();
        if (mTorrent) {
            QObject::connect(mTorrent, &Torrent::filesUpdated, this, &TorrentFilesModel::update);
            QObject::connect(mTorrent, &Torrent::fileRenamed, this, &TorrentFilesModel::fileRenamed);
            if (mTorrent->isFilesEnabled()) {
                warning().log("{} already has enabled files, this shouldn't happen", *mTorrent);
            }
            mTorrent->setFilesEnabled(true);
            QObject::connect(mTorrent, &QObject::destroyed, this, [this] { setTorrent(nullptr, true); });
        }
    }

    Rpc* TorrentFilesModel::rpc() const { return mRpc; }

    void TorrentFilesModel::setRpc(Rpc* rpc) { mRpc = rpc; }

    void TorrentFilesModel::setFilesWanted(const QModelIndexList& indexes, bool wanted) {
        BaseTorrentFilesModel::setFilesWanted(indexes, wanted);
        mTorrent->setFilesWanted(idsFromIndexes(indexes), wanted);
    }

    void
    TorrentFilesModel::setFilesPriority(const QModelIndexList& indexes, TorrentFilesModelEntry::Priority priority) {
        BaseTorrentFilesModel::setFilesPriority(indexes, priority);
        mTorrent->setFilesPriority(idsFromIndexes(indexes), TorrentFilesModelEntry::toFilePriority(priority));
    }

    void TorrentFilesModel::renameFile(const QModelIndex& index, const QString& newName) {
        mTorrent->renameFile(static_cast<const TorrentFilesModelEntry*>(index.internalPointer())->path(), newName);
    }

    void TorrentFilesModel::fileRenamed(int fileId, const QString& newName) {
        if (!mRootEntry) {
            return;
        }
        // Files are stored in file id order, so matching by id renames exactly the row that the
        // server renamed, without rebuilding the tree.
        for (auto* entry : mFiles) {
            if (entry && entry->fileId() == fileId) {
                BaseTorrentFilesModel::fileRenamed(entry, newName);
                return;
            }
        }
    }

    QString TorrentFilesModel::localFilePath(const QModelIndex& index) const {
        const QString downloadDirectory = localTorrentDownloadDirectoryPath(mRpc, mTorrent);
        const QString incompleteDirectory = localTorrentIncompleteDirectoryPath(mRpc, mTorrent);
        if (!index.isValid()) {
            return !downloadDirectory.isEmpty() ? downloadDirectory : incompleteDirectory;
        }
        const auto* entry = static_cast<const TorrentFilesModelEntry*>(index.internalPointer());
        const QString relativePath = entry->path();
        const bool incompleteFile = !entry->isDirectory() && entry->progress() < 1
                                    && mRpc->serverSettings()->data().renameIncompleteFiles;

        QStringList candidates{};
        const auto addCandidates = [&](const QString& directory) {
            if (directory.isEmpty()) {
                return;
            }
            if (incompleteFile) {
                candidates.push_back(directory % '/' % relativePath % ".part"_L1);
            }
            candidates.push_back(directory % '/' % relativePath);
        };
        addCandidates(downloadDirectory);
        addCandidates(incompleteDirectory);

        for (const QString& candidate : candidates) {
            if (QFileInfo::exists(candidate)) {
                return candidate;
            }
        }
        return candidates.isEmpty() ? QString{} : candidates.first();
    }

    bool TorrentFilesModel::isWanted(const QModelIndex& index) const {
        if (!index.isValid()) {
            return true;
        }
        return static_cast<const TorrentFilesModelEntry*>(index.internalPointer())->wantedState()
               != TorrentFilesModelEntry::WantedState::Unwanted;
    }

    void TorrentFilesModel::update(std::span<const int> changed) {
        if (mRootEntry) {
            const auto& torrentFiles = mTorrent->files();
            // The file count alone is not enough: a rename keeps it unchanged but changes the
            // paths, and the tree has to be rebuilt to show the new names.
            bool treeOutdated = mFiles.size() != torrentFiles.size();
            if (!treeOutdated) {
                for (size_t i = 0; i < mFiles.size(); ++i) {
                    if (mFiles[i]->path() != torrentFiles[i].path) {
                        treeOutdated = true;
                        break;
                    }
                }
            }
            if (treeOutdated) {
                resetTree();
            }
        }
        if (mRootEntry) {
            updateTree(changed);
        } else if (!mTorrent->files().empty()) {
            mCoroutineScope.cancelAll();
            mCoroutineScope.launch(createTree());
        }
    }

    Coroutine<> TorrentFilesModel::createTree() {
        auto [rootEntry, files] = co_await runOnThreadPool(
            [](const std::vector<TorrentFile>& files) { return doCreateTree(files); },
            mTorrent->files()
        );

        beginResetModel();
        mRootEntry = std::move(rootEntry);
        endResetModel();
        mFiles = std::move(files);
    }

    void TorrentFilesModel::resetTree() {
        if (mRootEntry) {
            beginResetModel();
            mRootEntry.reset();
            endResetModel();
            mFiles.clear();
        }
    }

    void TorrentFilesModel::updateTree(std::span<const int> changed) {
        const auto& jsons = mTorrent->files();
        updateFiles(changed, [&](size_t i, TorrentFilesModelEntry* file) {
            const auto& json = jsons.at(i);
            file->update(json.wanted, TorrentFilesModelEntry::fromFilePriority(json.priority), json.completedSize);
        });
    }
}
