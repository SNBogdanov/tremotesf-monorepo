// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TREMOTESF_ARCHIVEMANAGERDIALOG_H
#define TREMOTESF_ARCHIVEMANAGERDIALOG_H

#include <QDialog>
#include <QList>
#include <QPair>
#include <QString>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace tremotesf {
    class Rpc;

    class ArchiveManagerDialog final : public QDialog {
        Q_OBJECT

    public:
        explicit ArchiveManagerDialog(Rpc* rpc, QWidget* parent = nullptr);
        ~ArchiveManagerDialog() override = default;
        Q_DISABLE_COPY_MOVE(ArchiveManagerDialog)

    private:
        void loadArchives();
        void loadPage();
        void refresh();
        void createArchive();
        void deleteArchive();
        void restoreSelected();
        void viewSelected();
        void deleteSelected();
        void sortByColumn(int column);
        void
        deleteEntries(const QList<QPair<QString, QString>>& entries, int index, int deleted, const QStringList& errors);
        void updateControls();

        [[nodiscard]] QString currentArchive() const;
        [[nodiscard]] QList<QPair<QString, QString>> selectedEntries() const;
        [[nodiscard]] static QString sortKeyForColumn(int column);
        [[nodiscard]] static int sortColumnForKey(const QString& key);
        void loadSortSettings();
        void saveSortSettings() const;
        void applySortIndicator();
        void showError(const QString& message);

        Rpc* mRpc;
        QComboBox* mArchiveComboBox{};
        QCheckBox* mVerifyCheckBox{};
        QTableWidget* mTable{};
        QPushButton* mDeleteArchiveButton{};
        QPushButton* mRestoreButton{};
        QPushButton* mViewButton{};
        QPushButton* mDeleteEntryButton{};
        QPushButton* mPreviousPageButton{};
        QPushButton* mNextPageButton{};
        QLabel* mCountLabel{};
        QLabel* mPageLabel{};

        QString mPendingArchiveSelection{};
        QString mSortKey{};
        bool mSortAscending = true;
        int mOffset{};
        int mTotal{};

        static constexpr int pageSize = 100;
    };
}

#endif // TREMOTESF_ARCHIVEMANAGERDIALOG_H
