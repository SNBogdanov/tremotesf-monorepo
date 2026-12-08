// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "torrentfilesproxymodel.h"

#include <ranges>

#include "formatutils.h"
#include "ui/itemmodels/basetorrentfilesmodel.h"

namespace tremotesf {
    TorrentFilesProxyModel::TorrentFilesProxyModel(
        BaseTorrentFilesModel* sourceModel, int sortRole, int fallbackColumn, QObject* parent
    )
        : BaseProxyModel(sourceModel, sortRole, fallbackColumn, parent) {}

    void TorrentFilesProxyModel::setFilterMode(FilterMode mode) {
        if (mode != mFilterMode) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            beginFilterChange();
#endif
            mFilterMode = mode;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
            endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
            invalidateRowsFilter();
#endif
            emitFilteredSizesChanged();
        }
    }

    void TorrentFilesProxyModel::setShowUnwanted(bool show) {
        if (show != mShowUnwanted) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            beginFilterChange();
#endif
            mShowUnwanted = show;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
            endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
            invalidateRowsFilter();
#endif
            emitFilteredSizesChanged();
        }
    }

    void TorrentFilesProxyModel::setPriorityFilter(int priorityMask) {
        if (priorityMask != mPriorityFilter) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            beginFilterChange();
#endif
            mPriorityFilter = priorityMask;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
            endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
            invalidateRowsFilter();
#endif
            emitFilteredSizesChanged();
        }
    }

    void TorrentFilesProxyModel::emitFilteredSizesChanged() {
        const auto* const source = static_cast<const BaseTorrentFilesModel*>(sourceModel());
        if (!source) {
            return;
        }
        const int firstColumn = source->columnNumber(BaseTorrentFilesModel::Column::Size);
        const int lastColumn = columnCount() - 1;
        if (firstColumn > lastColumn) {
            return;
        }
        // Changing the filter only invalidates the row mapping: rows that stay visible keep their
        // previously painted size, so notify the views explicitly.
        const std::function<void(const QModelIndex&)> notifyChildren = [&](const QModelIndex& parent) {
            const int rows = rowCount(parent);
            if (rows == 0) {
                return;
            }
            emit dataChanged(
                index(0, firstColumn, parent),
                index(rows - 1, lastColumn, parent),
                {Qt::DisplayRole, BaseTorrentFilesModel::SortRole}
            );
            for (int row = 0; row < rows; ++row) {
                const auto child = index(row, 0, parent);
                if (hasChildren(child)) {
                    notifyChildren(child);
                }
            }
        };
        notifyChildren({});
    }

    QVariant TorrentFilesProxyModel::data(const QModelIndex& index, int role) const {
        const auto* const source = static_cast<const BaseTorrentFilesModel*>(sourceModel());
        if (!index.isValid() || !source || !isFilteringActive()
            || (role != Qt::DisplayRole && role != BaseTorrentFilesModel::SortRole)) {
            return BaseProxyModel::data(index, role);
        }
        const auto column = source->fromColumnNumber(index.column());
        const bool sizeColumn = column == BaseTorrentFilesModel::Column::Size;
        const bool progressColumn = column == BaseTorrentFilesModel::Column::ProgressBar
                                    || column == BaseTorrentFilesModel::Column::Progress;
        if (!sizeColumn && !progressColumn) {
            return BaseProxyModel::data(index, role);
        }
        const auto* const entry = static_cast<const TorrentFilesModelEntry*>(mapToSource(index).internalPointer());
        if (!entry || !entry->isDirectory()) {
            return BaseProxyModel::data(index, role);
        }
        const auto sizes = filteredSizes(*entry);
        if (sizeColumn) {
            if (role == Qt::DisplayRole) {
                return formatutils::formatByteSize(sizes.size);
            }
            return QVariant::fromValue(sizes.size);
        }
        const double progress = sizes.wantedSize > 0
                                    ? static_cast<double>(sizes.wantedCompletedSize)
                                          / static_cast<double>(sizes.wantedSize)
                                    : 0.0;
        if (role == Qt::DisplayRole) {
            return formatutils::formatProgress(progress);
        }
        return progress;
    }

    bool TorrentFilesProxyModel::isFilteringActive() const {
        return mFilterMode != FilterMode::All || mPriorityFilter != PriorityAll || !mShowUnwanted;
    }

    TorrentFilesProxyModel::FilteredSizes
    TorrentFilesProxyModel::filteredSizes(const TorrentFilesModelEntry& entry) const {
        if (!entry.isDirectory()) {
            if (!acceptsEntry(&entry)) {
                return {};
            }
            return {
                .size = entry.size(),
                .wantedSize = entry.wantedSize(),
                .wantedCompletedSize = entry.wantedCompletedSize(),
            };
        }
        FilteredSizes total{};
        for (const auto& child : entry.children()) {
            const auto childSizes = filteredSizes(child);
            total.size += childSizes.size;
            total.wantedSize += childSizes.wantedSize;
            total.wantedCompletedSize += childSizes.wantedCompletedSize;
        }
        return total;
    }

    bool TorrentFilesProxyModel::acceptsEntry(const TorrentFilesModelEntry* entry) const {
        if (!mShowUnwanted && entry->wantedState() == TorrentFilesModelEntry::WantedState::Unwanted) {
            return false;
        }
        if (entry->isDirectory()) {
            return std::ranges::any_of(entry->children(), [this](const auto& child) { return acceptsEntry(&child); });
        }
        switch (mFilterMode) {
        case FilterMode::All:
            break;
        case FilterMode::Downloaded:
            if (entry->size() != 0 && entry->progress() < 1.0) {
                return false;
            }
            break;
        case FilterMode::NotDownloaded:
            if (entry->size() == 0 || entry->progress() >= 1.0) {
                return false;
            }
            break;
        }
        int priorityFlag = 0;
        switch (entry->priority()) {
        case TorrentFilesModelEntry::Priority::High:
            priorityFlag = PriorityHigh;
            break;
        case TorrentFilesModelEntry::Priority::Normal:
            priorityFlag = PriorityNormal;
            break;
        case TorrentFilesModelEntry::Priority::Low:
            priorityFlag = PriorityLow;
            break;
        case TorrentFilesModelEntry::Priority::Mixed:
            return false;
        }
        return (mPriorityFilter & priorityFlag) != 0;
    }

    bool TorrentFilesProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
        const auto* const source = static_cast<const BaseTorrentFilesModel*>(sourceModel());
        if (!source) {
            return true;
        }
        const auto index = source->index(sourceRow, 0, sourceParent);
        const auto* const entry = static_cast<const TorrentFilesModelEntry*>(index.internalPointer());
        return !entry || acceptsEntry(entry);
    }

    bool TorrentFilesProxyModel::lessThan(const QModelIndex& left, const QModelIndex& right) const {
        const bool leftIsDirectory = static_cast<TorrentFilesModelEntry*>(left.internalPointer())->isDirectory();
        const bool rightIsDirectory = static_cast<TorrentFilesModelEntry*>(right.internalPointer())->isDirectory();

        if (leftIsDirectory != rightIsDirectory) {
            if (sortOrder() == Qt::AscendingOrder) {
                return leftIsDirectory;
            }
            return rightIsDirectory;
        }

        return BaseProxyModel::lessThan(left, right);
    }
}
