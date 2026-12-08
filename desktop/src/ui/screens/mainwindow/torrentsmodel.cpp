// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "torrentsmodel.h"

#include <limits>
#include <ranges>

#include <QCoreApplication>
#include <QIcon>
#include <QMetaEnum>

#include "rpc/pathutils.h"
#include "rpc/rpc.h"
#include "rpc/serversettings.h"
#include "rpc/torrent.h"
#include "desktoputils.h"
#include "formatutils.h"
#include "settings.h"

namespace tremotesf {
    TorrentsModel::TorrentsModel(Rpc* rpc, QObject* parent) : QAbstractTableModel(parent), mRpc(nullptr) {
        setRpc(rpc);

        const auto settings = Settings::instance();
        mUseRelativeTime = settings->get_displayRelativeTime();
        QObject::connect(settings, &Settings::displayRelativeTimeChanged, this, [this, settings] {
            mUseRelativeTime = settings->get_displayRelativeTime();
        });
        mDisplayFullDownloadDirectoryPath = settings->get_displayFullDownloadDirectoryPath();
        QObject::connect(settings, &Settings::displayFullDownloadDirectoryPathChanged, this, [this, settings] {
            mDisplayFullDownloadDirectoryPath = settings->get_displayFullDownloadDirectoryPath();
        });
    }

    int TorrentsModel::columnCount(const QModelIndex&) const { return QMetaEnum::fromType<Column>().keyCount(); }

    Qt::ItemFlags TorrentsModel::flags(const QModelIndex& index) const {
        auto flags = QAbstractTableModel::flags(index);
        if (index.isValid() && static_cast<Column>(index.column()) == Column::Name) {
            flags |= Qt::ItemIsEditable;
        }
        return flags;
    }

    bool TorrentsModel::setData(const QModelIndex& index, const QVariant& value, int role) {
        if (!index.isValid() || role != Qt::EditRole || static_cast<Column>(index.column()) != Column::Name) {
            return false;
        }
        const auto newName = value.toString().trimmed();
        if (newName.isEmpty()) {
            return false;
        }
        auto* const torrent = torrentAtIndex(index);
        if (!torrent || torrent->data().name == newName) {
            return false;
        }
        torrent->renameFile(torrent->data().name, newName);
        return true;
    }

    QVariant TorrentsModel::data(const QModelIndex& index, int role) const {
        if (!index.isValid()) {
            return {};
        }
        const auto* const torrent = mRpc->torrents().at(static_cast<size_t>(index.row())).get();
        if (role == Qt::EditRole) {
            if (static_cast<Column>(index.column()) == Column::Name) {
                return torrent->data().name;
            }
            return {};
        }
        switch (role) {
        case Qt::DecorationRole:
            switch (static_cast<Column>(index.column())) {
            case Column::Name: {
                using namespace desktoputils;
                using enum desktoputils::StatusIcon;

                const auto& data = torrent->data();
                const bool statusSupportsError =
                    (data.status == TorrentData::Status::QueuedForDownloading
                     || data.status == TorrentData::Status::Downloading
                     || data.status == TorrentData::Status::QueuedForSeeding
                     || data.status == TorrentData::Status::Seeding);
                if (data.hasError() && statusSupportsError) {
                    switch (data.error) {
                    case TorrentData::Error::LocalError:
                        return statusIcon(CriticalError);
                    case TorrentData::Error::TrackerWarning:
                    case TorrentData::Error::TrackerError:
                        // Tracker errors are shown only for active transfers, queued torrents keep their queue icon
                        switch (data.status) {
                        case TorrentData::Status::Downloading:
                            return statusIcon(TrackerErrorDownloading);
                        case TorrentData::Status::Seeding:
                            return statusIcon(TrackerErrorSeeding);
                        default:
                            break;
                        }
                        break;
                    case TorrentData::Error::None:
                        break;
                    }
                }
                switch (data.status) {
                case TorrentData::Status::Paused:
                    if (data.leftUntilDone == 0 && data.sizeWhenDone != 0) {
                        return statusIcon(Done);
                    }
                    return statusIcon(Paused);
                case TorrentData::Status::Seeding:
                    return statusIcon(Seeding);
                case TorrentData::Status::Downloading:
                    return statusIcon(Downloading);
                case TorrentData::Status::QueuedForDownloading:
                    return statusIcon(QueuedForDownloading);
                case TorrentData::Status::QueuedForSeeding:
                    return statusIcon(QueuedForSeeding);
                case TorrentData::Status::QueuedForChecking:
                    return statusIcon(CheckWaiting);
                case TorrentData::Status::Checking:
                    return statusIcon(Checking);
                case TorrentData::Status::PausedDueToSpace:
                    return statusIcon(PausedDueToSpace);
                case TorrentData::Status::WaitingForSpaceToMove:
                    return statusIcon(WaitingForSpaceToMove);
                case TorrentData::Status::RunningScript:
                    return statusIcon(RunningScript);
                case TorrentData::Status::Moving:
                    return statusIcon(Moving);
                }
                break;
            }
            case Column::Priority: {
                using namespace desktoputils;
                switch (torrent->data().bandwidthPriority) {
                case TorrentData::Priority::High:
                    return priorityIcon(Priority::High);
                case TorrentData::Priority::Normal:
                    return priorityIcon(Priority::Normal);
                case TorrentData::Priority::Low:
                    return priorityIcon(Priority::Low);
                }
            }
            default:
                break;
            }
            break;
        case Qt::DisplayRole:
            switch (static_cast<Column>(index.column())) {
            case Column::Name:
                return torrent->data().name;
            case Column::SizeWhenDone:
                return formatutils::formatByteSize(torrent->data().sizeWhenDone);
            case Column::TotalSize:
                return formatutils::formatByteSize(torrent->data().totalSize);
            case Column::ProgressBar:
            case Column::Progress:
                if (torrent->data().status == TorrentData::Status::Checking) {
                    return formatutils::formatProgress(torrent->data().recheckProgress);
                }
                return formatutils::formatProgress(torrent->data().progress());
            case Column::Id:
                return torrent->data().id;
            case Column::WantedSize: {
                const auto& torrentData = torrent->data();
                // The server computes the wanted files size for us; without the fork feature fall
                // back to sizeWhenDone, which also counts the bytes already downloaded for unwanted
                // files.
                if (mRpc->serverSettings()->data().hasForkFeature(QLatin1String("wanted_sizes/v1"))) {
                    return formatutils::formatByteSize(torrentData.wantedSize);
                }
                return formatutils::formatByteSize(torrentData.sizeWhenDone);
            }
            case Column::SecondsSeeding:
                return formatutils::formatElapsedTime(static_cast<int>(torrent->data().secondsSeeding))
                    .value_or(QString{});
            case Column::WantedCompletedSize: {
                const auto& torrentData = torrent->data();
                if (mRpc->serverSettings()->data().hasForkFeature(QLatin1String("wanted_sizes/v1"))) {
                    return formatutils::formatByteSize(torrentData.wantedCompletedSize);
                }
                return formatutils::formatByteSize(torrentData.completedSize);
            }
            case Column::Status: {
                switch (torrent->data().status) {
                case TorrentData::Status::Paused:
                    if (torrent->data().leftUntilDone == 0 && torrent->data().sizeWhenDone != 0) {
                        //: Torrent status
                        return qApp->translate("tremotesf", "Finished");
                    }
                    //: Torrent status
                    return qApp->translate("tremotesf", "Paused");
                case TorrentData::Status::Downloading:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Downloading", "Torrent status");
                case TorrentData::Status::Seeding:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Seeding", "Torrent status");
                case TorrentData::Status::QueuedForDownloading:
                case TorrentData::Status::QueuedForSeeding:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Queued");
                case TorrentData::Status::Checking:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Checking");
                case TorrentData::Status::QueuedForChecking:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Queued for checking");
                case TorrentData::Status::PausedDueToSpace:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Paused (insufficient free space)");
                case TorrentData::Status::WaitingForSpaceToMove:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Waiting for free space to move data");
                case TorrentData::Status::RunningScript:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Running script");
                case TorrentData::Status::Moving:
                    //: Torrent status
                    return qApp->translate("tremotesf", "Moving data");
                }
                break;
            }
            case Column::Priority:
                switch (torrent->data().bandwidthPriority) {
                case TorrentData::Priority::High:
                    //: Torrent's loading priority
                    return qApp->translate("tremotesf", "High");
                case TorrentData::Priority::Normal:
                    //: Torrent's loading priority
                    return qApp->translate("tremotesf", "Normal");
                case TorrentData::Priority::Low:
                    //: Torrent's loading priority
                    return qApp->translate("tremotesf", "Low");
                }
                break;
            case Column::QueuePosition:
                return torrent->data().queuePosition;
            case Column::Seeders:
                return torrent->data().totalSeedersFromTrackersCount;
            case Column::Leechers:
                return torrent->data().totalLeechersFromTrackersCount;
            case Column::PeersSendingToUs:
                return torrent->data().peersSendingToUsCount;
            case Column::PeersGettingFromUs:
                return torrent->data().peersGettingFromUsCount;
            case Column::DownloadSpeed:
                return formatutils::formatByteSpeed(torrent->data().downloadSpeed);
            case Column::UploadSpeed:
                return formatutils::formatByteSpeed(torrent->data().uploadSpeed);
            case Column::Eta:
                return formatutils::formatEta(torrent->data().eta);
            case Column::Ratio:
                return formatutils::formatRatio(torrent->data().ratio);
            case Column::AddedDate:
                return formatutils::formatDateTime(
                    torrent->data().addedDate.toLocalTime(),
                    QLocale::ShortFormat,
                    mUseRelativeTime
                );
            case Column::DoneDate:
                return formatutils::formatDateTime(
                    torrent->data().doneDate.toLocalTime(),
                    QLocale::ShortFormat,
                    mUseRelativeTime
                );
            case Column::DownloadSpeedLimit:
                if (torrent->data().downloadSpeedLimited) {
                    return formatutils::formatSpeedLimit(torrent->data().downloadSpeedLimit);
                }
                break;
            case Column::UploadSpeedLimit:
                if (torrent->data().uploadSpeedLimited) {
                    return formatutils::formatSpeedLimit(torrent->data().uploadSpeedLimit);
                }
                break;
            case Column::TotalDownloaded:
                return formatutils::formatByteSize(torrent->data().totalDownloaded);
            case Column::TotalUploaded:
                return formatutils::formatByteSize(torrent->data().totalUploaded);
            case Column::LeftUntilDone:
                return formatutils::formatByteSize(torrent->data().leftUntilDone);
            case Column::DownloadDirectory:
                if (mDisplayFullDownloadDirectoryPath) {
                    return toNativeSeparators(torrent->data().downloadDirectory, mRpc->serverSettings()->data().pathOs);
                }
                return lastPathSegment(torrent->data().downloadDirectory);
            case Column::CompletedSize:
                return formatutils::formatByteSize(torrent->data().completedSize);
            case Column::ActivityDate:
                return formatutils::formatDateTime(
                    torrent->data().activityDate.toLocalTime(),
                    QLocale::ShortFormat,
                    mUseRelativeTime
                );
            default:
                break;
            }
            break;
        case Qt::TextAlignmentRole:
            switch (static_cast<Column>(index.column())) {
            case Column::SizeWhenDone:
            case Column::TotalSize:
            case Column::WantedSize:
            case Column::WantedCompletedSize:
            case Column::TotalDownloaded:
            case Column::TotalUploaded:
            case Column::LeftUntilDone:
            case Column::CompletedSize:
                return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
            default:
                break;
            }
            break;
        case Qt::ToolTipRole:
            switch (static_cast<Column>(index.column())) {            case Column::Name:
            case Column::Status:
            case Column::AddedDate:
            case Column::DoneDate:
            case Column::ActivityDate:
                return data(index, Qt::DisplayRole);
            case Column::DownloadDirectory:
                return torrent->data().downloadDirectory;
            default:
                break;
            }
            break;
        case static_cast<int>(Role::Sort):
            switch (static_cast<Column>(index.column())) {
            case Column::SizeWhenDone:
                return torrent->data().sizeWhenDone;
            case Column::TotalSize:
                return torrent->data().totalSize;
            case Column::ProgressBar:
            case Column::Progress:
                if (torrent->data().status == TorrentData::Status::Checking) {
                    return torrent->data().recheckProgress;
                }
                return torrent->data().progress();
            case Column::Priority:
                return static_cast<int>(torrent->data().bandwidthPriority);
            case Column::Status:
                return static_cast<int>(torrent->data().status);
            case Column::DownloadSpeed:
                return torrent->data().downloadSpeed;
            case Column::UploadSpeed:
                return torrent->data().uploadSpeed;
            case Column::Eta: {
                const auto eta = torrent->data().eta;
                if (eta < 0) {
                    return std::numeric_limits<decltype(eta)>::max();
                }
                return eta;
            }
            case Column::Ratio:
                return torrent->data().ratio;
            case Column::AddedDate:
                return torrent->data().addedDate;
            case Column::DoneDate:
                return torrent->data().doneDate;
            case Column::DownloadSpeedLimit:
                if (torrent->data().downloadSpeedLimited) {
                    return torrent->data().downloadSpeedLimit;
                }
                return -1;
            case Column::UploadSpeedLimit:
                if (torrent->data().uploadSpeedLimited) {
                    return torrent->data().uploadSpeedLimit;
                }
                return -1;
            case Column::TotalDownloaded:
                return torrent->data().totalDownloaded;
            case Column::TotalUploaded:
                return torrent->data().totalUploaded;
            case Column::LeftUntilDone:
                return torrent->data().leftUntilDone;
            case Column::CompletedSize:
                return torrent->data().completedSize;
            case Column::ActivityDate:
                return torrent->data().activityDate;
            case Column::Id:
                return torrent->data().id;
            case Column::WantedSize:
                if (mRpc->serverSettings()->data().hasForkFeature(QLatin1String("wanted_sizes/v1"))) {
                    return torrent->data().wantedSize;
                }
                return torrent->data().sizeWhenDone;
            case Column::SecondsSeeding:
                return torrent->data().secondsSeeding;
            case Column::WantedCompletedSize:
                if (mRpc->serverSettings()->data().hasForkFeature(QLatin1String("wanted_sizes/v1"))) {
                    return torrent->data().wantedCompletedSize;
                }
                return torrent->data().completedSize;
            default:
                return data(index, Qt::DisplayRole);
            }
        default:
            break;
        }
        return {};
    }

    QVariant TorrentsModel::headerData(int section, Qt::Orientation orientation, int role) const {
        if (orientation != Qt::Horizontal) {
            return {};
        }
        if (role == Qt::TextAlignmentRole) {
            switch (static_cast<Column>(section)) {
            case Column::SizeWhenDone:
            case Column::TotalSize:
            case Column::WantedSize:
            case Column::WantedCompletedSize:
            case Column::TotalDownloaded:
            case Column::TotalUploaded:
            case Column::LeftUntilDone:
            case Column::CompletedSize:
                return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
            default:
                return {};
            }
        }
        if (role != Qt::DisplayRole) {
            return {};
        }
        switch (static_cast<Column>(section)) {
        case Column::Name:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Name");
        case Column::SizeWhenDone:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Size");
        case Column::TotalSize:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Total Size");
        case Column::ProgressBar:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Progress Bar");
        case Column::Progress:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Progress");
        case Column::Priority:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Priority");
        case Column::QueuePosition:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Queue Position");
        case Column::Status:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Status");
        case Column::Seeders:
            //: Torrents list column name, number of seeders reported by trackers
            return qApp->translate("tremotesf", "Seeders");
        case Column::Leechers:
            //: Torrents list column name, number of leechers reported by trackers
            return qApp->translate("tremotesf", "Leechers");
        case Column::PeersSendingToUs:
            //: Torrents list column name, number of peers that we are downloading from
            return qApp->translate("tremotesf", "Downloading from peers");
        case Column::PeersGettingFromUs:
            //: Torrents list column name, number of peers that we are uploading to
            return qApp->translate("tremotesf", "Uploading to peers");
        case Column::DownloadSpeed:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Down Speed");
        case Column::UploadSpeed:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Up Speed");
        case Column::Eta:
            //: Torrents list column name
            return qApp->translate("tremotesf", "ETA");
        case Column::Ratio:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Ratio");
        case Column::AddedDate:
            //: Torrents list column name, date/time when torrent was added
            return qApp->translate("tremotesf", "Added on");
        case Column::DoneDate:
            //: Torrents list column name, date/time when torrent was completed
            return qApp->translate("tremotesf", "Completed on");
        case Column::DownloadSpeedLimit:
            //: Torrents list column name, download speed limit
            return qApp->translate("tremotesf", "Down Limit");
        case Column::UploadSpeedLimit:
            //: Torrents list column name, upload speed limit
            return qApp->translate("tremotesf", "Up Limit");
        case Column::TotalDownloaded:
            //: Torrents list column name, downloaded byte size
            return qApp->translate("tremotesf", "Downloaded");
        case Column::TotalUploaded:
            //: Torrents list column name, uploaded byte size
            return qApp->translate("tremotesf", "Uploaded");
        case Column::LeftUntilDone:
            //: Torrents list column name, remaining byte size
            return qApp->translate("tremotesf", "Remaining");
        case Column::DownloadDirectory:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Download Directory");
        case Column::CompletedSize:
            //: Torrents list column name, completed byte size
            return qApp->translate("tremotesf", "Completed");
        case Column::ActivityDate:
            //: Torrents list column name
            return qApp->translate("tremotesf", "Last Activity");
        case Column::Id:
            //: Torrents list column name
            return qApp->translate("tremotesf", "ID");
        case Column::WantedSize:
            //: Torrents list column name, total size of files selected for downloading
            return qApp->translate("tremotesf", "Selected size");
        case Column::SecondsSeeding:
            //: Torrents list column name, time the torrent has spent seeding
            return qApp->translate("tremotesf", "Seeding Time");
        case Column::WantedCompletedSize:
            //: Torrents list column name, total size of the wanted files that are fully downloaded
            return qApp->translate("tremotesf", "Selected completed size");
        default:
            return {};
        }
    }

    int TorrentsModel::rowCount(const QModelIndex&) const { return mRpc->torrentsCount(); }

    Rpc* TorrentsModel::rpc() const { return mRpc; }

    void TorrentsModel::setRpc(Rpc* rpc) {
        if (rpc != mRpc) {
            if (const auto oldRpc = mRpc.data(); oldRpc) {
                QObject::disconnect(oldRpc, nullptr, this, nullptr);
            }
            mRpc = rpc;
            if (rpc) {
                QObject::connect(rpc, &Rpc::onAboutToAddTorrents, this, [=, this](size_t count) {
                    const auto first = mRpc->torrentsCount();
                    beginInsertRows({}, first, first + static_cast<int>(count) - 1);
                });

                QObject::connect(rpc, &Rpc::onAddedTorrents, this, [=, this] { endInsertRows(); });

                QObject::connect(rpc, &Rpc::onAboutToRemoveTorrents, this, [=, this](size_t first, size_t last) {
                    beginRemoveRows({}, static_cast<int>(first), static_cast<int>(last - 1));
                });

                QObject::connect(rpc, &Rpc::onRemovedTorrents, this, [=, this] { endRemoveRows(); });

                QObject::connect(rpc, &Rpc::onChangedTorrents, this, [=, this](size_t first, size_t last) {
                    emit dataChanged(
                        index(static_cast<int>(first), 0),
                        index(static_cast<int>(last - 1), columnCount() - 1)
                    );
                });

                const auto count = rpc->torrentsCount();
                if (count != 0) {
                    beginInsertRows({}, 0, count - 1);
                    endInsertRows();
                }
            }
        }
    }

    Torrent* TorrentsModel::torrentAtIndex(const QModelIndex& index) const { return torrentAtRow(index.row()); }

    Torrent* TorrentsModel::torrentAtRow(int row) const { return mRpc->torrents()[static_cast<size_t>(row)].get(); }

    std::vector<int> TorrentsModel::idsFromIndexes(const QModelIndexList& indexes) const {
        return indexes
               | std::views::transform([this](const QModelIndex& index) { return torrentAtIndex(index)->data().id; })
               | std::ranges::to<std::vector>();
    }
}
