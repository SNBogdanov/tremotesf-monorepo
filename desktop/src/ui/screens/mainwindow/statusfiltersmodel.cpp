// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "statusfiltersmodel.h"

#include <map>
#include <utility>

#include <QCoreApplication>
#include <QIcon>

#include "formatutils.h"
#include "rpc/rpc.h"
#include "rpc/serversettings.h"
#include "ui/itemmodels/modelutils.h"
#include "desktoputils.h"
#include "torrentsproxymodel.h"

namespace tremotesf {
    using namespace Qt::StringLiterals;

    QVariant StatusFiltersModel::data(const QModelIndex& index, int role) const {
        using StatusFilter = TorrentsProxyModel::StatusFilter;

        if (!index.isValid()) {
            return {};
        }
        const Item& item = mItems.at(static_cast<size_t>(index.row()));
        switch (role) {
        case FilterRole:
            return QVariant::fromValue(item.filter);
        case Qt::DecorationRole: {
            using enum desktoputils::StatusIcon;

            switch (item.filter) {
            case StatusFilter::All: {
                return desktoputils::statusIcon(All);
            }
            case StatusFilter::Downloading:
                return desktoputils::statusIcon(Downloading);
            case StatusFilter::ActiveDownload:
                return desktoputils::statusIcon(ActiveDownload);
            case StatusFilter::Completed:
                return desktoputils::statusIcon(Seeding);
            case StatusFilter::ActiveUpload:
                return desktoputils::statusIcon(ActiveUpload);
            case StatusFilter::Inactive:
                return desktoputils::statusIcon(Inactive);
            case StatusFilter::Stopped:
                return desktoputils::statusIcon(Paused);
            case StatusFilter::Errored:
                return desktoputils::statusIcon(CriticalError);
            case StatusFilter::Waiting:
                return desktoputils::statusIcon(Waiting);
            }
            break;
        }
        case Qt::DisplayRole:
        case Qt::ToolTipRole: {
            QString text;
            switch (item.filter) {
            case StatusFilter::All:
                //: Filter option of torrents list's status filter. %L1 is total number of torrents
                text = qApp->translate("tremotesf", "All (%L1)").arg(item.torrents);
                break;
            case StatusFilter::Downloading:
                //: Filter option of torrents list's status filter. %L1 is a number of torrents with that status
                text = qApp->translate("tremotesf", "Downloading (%L1)").arg(item.torrents);
                break;
            case StatusFilter::Completed:
                //: Filter option of torrents list's status filter. %L1 is a number of torrents with that status
                text = qApp->translate("tremotesf", "Completed (%L1)").arg(item.torrents);
                break;
            case StatusFilter::ActiveDownload:
                //: Filter option of torrents list's status filter. %L1 is a number of torrents with that status
                text = qApp->translate("tremotesf", "Active download (%L1)").arg(item.torrents);
                break;
            case StatusFilter::ActiveUpload:
                //: Filter option of torrents list's status filter. %L1 is a number of torrents with that status
                text = qApp->translate("tremotesf", "Active upload (%L1)").arg(item.torrents);
                break;
            case StatusFilter::Inactive:
                //: Filter option of torrents list's status filter. %L1 is a number of torrents with that status
                text = qApp->translate("tremotesf", "Inactive (%L1)").arg(item.torrents);
                break;
            case StatusFilter::Stopped:
                //: Filter option of torrents list's status filter. %L1 is a number of torrents with that status
                text = qApp->translate("tremotesf", "Stopped (%L1)").arg(item.torrents);
                break;
            case StatusFilter::Errored:
                //: Filter option of torrents list's status filter. %L1 is a number of torrents with that status
                text = qApp->translate("tremotesf", "Error (%L1)").arg(item.torrents);
                break;
            case StatusFilter::Waiting:
                //: Filter option of torrents list's status filter. %L1 is a number of torrents with that status
                text = qApp->translate("tremotesf", "Waiting (%L1)").arg(item.torrents);
                break;
            default:
                break;
            }
            const auto sizeText = formatutils::formatByteSize(item.wantedSize);
            if (role == Qt::DisplayRole) {
                return text + u" · "_s + sizeText;
            }
            return text + u'\n'
                   //: Filter tooltip. %1 is the total size of the wanted files of the filtered torrents
                   + qApp->translate("tremotesf", "Wanted files size: %1").arg(sizeText);
        }
        default:
            break;
        }
        return {};
    }

    int StatusFiltersModel::rowCount(const QModelIndex&) const { return static_cast<int>(mItems.size()); }

    QModelIndex StatusFiltersModel::indexForTorrentsProxyModelFilter() const {
        if (!torrentsProxyModel()) {
            return {};
        }
        const auto filter = torrentsProxyModel()->statusFilter();
        for (size_t i = 0, max = mItems.size(); i < max; ++i) {
            const auto& item = mItems[i];
            if (item.filter == filter) {
                return index(static_cast<int>(i));
            }
        }
        return {};
    }

    void StatusFiltersModel::resetTorrentsProxyModelFilter() const {
        if (torrentsProxyModel()) {
            torrentsProxyModel()->setStatusFilter(TorrentsProxyModel::StatusFilter::All);
        }
    }

    class StatusFiltersModelUpdater final : public ModelListUpdater<
                                                StatusFiltersModel,
                                                StatusFiltersModel::Item,
                                                std::map<TorrentsProxyModel::StatusFilter, std::pair<int, qint64>>> {
    public:
        inline explicit StatusFiltersModelUpdater(StatusFiltersModel& model) : ModelListUpdater(model) {}

    protected:
        using FilterData = std::pair<int, qint64>;

        std::map<TorrentsProxyModel::StatusFilter, FilterData>::iterator findNewItemForItem(
            std::map<TorrentsProxyModel::StatusFilter, FilterData>& newItems, const StatusFiltersModel::Item& item
        ) override {
            return newItems.find(item.filter);
        }

        bool updateItem(
            StatusFiltersModel::Item& item,
            // NOLINTNEXTLINE(cppcoreguidelines-rvalue-reference-param-not-moved)
            std::pair<const TorrentsProxyModel::StatusFilter, FilterData>&& newItem
        ) override {
            const auto& [torrents, wantedSize] = newItem.second;
            if (item.torrents != torrents || item.wantedSize != wantedSize) {
                item.torrents = torrents;
                item.wantedSize = wantedSize;
                return true;
            }
            return false;
        }

        StatusFiltersModel::Item createItemFromNewItem(
            // NOLINTNEXTLINE(cppcoreguidelines-rvalue-reference-param-not-moved)
            std::pair<const TorrentsProxyModel::StatusFilter, FilterData>&& newItem
        ) override {
            return StatusFiltersModel::Item{
                .filter = newItem.first,
                .torrents = newItem.second.first,
                .wantedSize = newItem.second.second
            };
        }
    };

    void StatusFiltersModel::update() {
        using enum TorrentsProxyModel::StatusFilter;
        using FilterData = std::pair<int, qint64>;
        std::map<TorrentsProxyModel::StatusFilter, FilterData> items{
            {All, {rpc()->torrentsCount(), 0}},
            {Downloading, {0, 0}},
            {Completed, {0, 0}},
            {ActiveDownload, {0, 0}},
            {ActiveUpload, {0, 0}},
            {Inactive, {0, 0}},
            {Stopped, {0, 0}},
            {Errored, {0, 0}},
            {Waiting, {0, 0}}
        };

        const auto wantedFilesSize = [this](const Torrent* torrent) -> qint64 {
            const auto& data = torrent->data();
            // Prefer the server's wanted files size: sizeWhenDone also counts the bytes already
            // downloaded for unwanted files.
            if (rpc()->serverSettings()->data().hasForkFeature("wanted_sizes/v1"_L1)) {
                return data.wantedSize;
            }
            return data.sizeWhenDone;
        };

        const auto processFilter = [&](Torrent* torrent, TorrentsProxyModel::StatusFilter filter) {
            if (TorrentsProxyModel::statusFilterAcceptsTorrent(torrent, filter)) {
                auto& [torrents, wantedSize] = items.find(filter)->second;
                ++torrents;
                wantedSize += wantedFilesSize(torrent);
            }
        };

        for (const auto& torrent : rpc()->torrents()) {
            items.find(All)->second.second += wantedFilesSize(torrent.get());
            processFilter(torrent.get(), Downloading);
            processFilter(torrent.get(), Completed);
            processFilter(torrent.get(), ActiveDownload);
            processFilter(torrent.get(), ActiveUpload);
            processFilter(torrent.get(), Inactive);
            processFilter(torrent.get(), Stopped);
            processFilter(torrent.get(), Errored);
            processFilter(torrent.get(), Waiting);
        }

        StatusFiltersModelUpdater updater(*this);
        updater.update(mItems, std::move(items));
    }
}
