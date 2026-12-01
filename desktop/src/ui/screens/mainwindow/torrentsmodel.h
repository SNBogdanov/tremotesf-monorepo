// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TREMOTESF_TORRENTSMODEL_H
#define TREMOTESF_TORRENTSMODEL_H

#include <memory>
#include <tuple>
#include <vector>

#include <QAbstractTableModel>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QTimer>

namespace tremotesf {
    class Torrent;
}

namespace tremotesf {
    class Rpc;

    class TorrentsModel final : public QAbstractTableModel {
        Q_OBJECT

    public:
        enum class Column {
            Name,
            SizeWhenDone,
            TotalSize,
            ProgressBar,
            Progress,
            Status,
            Priority,
            QueuePosition,
            Seeders,
            Leechers,
            PeersSendingToUs,
            PeersGettingFromUs,
            DownloadSpeed,
            UploadSpeed,
            Eta,
            Ratio,
            AddedDate,
            DoneDate,
            DownloadSpeedLimit,
            UploadSpeedLimit,
            TotalDownloaded,
            TotalUploaded,
            LeftUntilDone,
            DownloadDirectory,
            CompletedSize,
            ActivityDate,
            Id,
            WantedSize
        };
        Q_ENUM(Column)

        enum class Role { Sort = Qt::UserRole };

        explicit TorrentsModel(Rpc* rpc = nullptr, QObject* parent = nullptr);

        int columnCount(const QModelIndex& = {}) const override;
        QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
        QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
        Qt::ItemFlags flags(const QModelIndex& index) const override;
        bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
        int rowCount(const QModelIndex& = {}) const override;

        Rpc* rpc() const;
        void setRpc(Rpc* rpc);

        Torrent* torrentAtIndex(const QModelIndex& index) const;
        Torrent* torrentAtRow(int row) const;

        std::vector<int> idsFromIndexes(const QModelIndexList& indexes) const;

    private:
        void scheduleWantedFilesSizeRequest(
            int torrentId, qint64 sizeWhenDone, qint64 leftUntilDone, quint64 generation
        ) const;

        QPointer<Rpc> mRpc;
        bool mUseRelativeTime{};
        bool mDisplayFullDownloadDirectoryPath{};
        // The wanted files size is not exposed by the server (sizeWhenDone also counts the bytes
        // already downloaded for unwanted files), so it is requested for the rows that are shown
        // and cached until the torrent's sizes or a script/wanted change invalidate it.
        mutable QHash<int, std::tuple<qint64, qint64, quint64>> mRequestedWantedSizeSignatures{};
        mutable QSet<int> mPendingWantedSizeRequests{};
        std::unique_ptr<QTimer> mWantedSizeTimer{};
    };
}

#endif // TREMOTESF_TORRENTSMODEL_H
