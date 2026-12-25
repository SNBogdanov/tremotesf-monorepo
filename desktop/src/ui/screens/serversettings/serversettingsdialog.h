// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TREMOTESF_SERVERSETTINGSDIALOG_H
#define TREMOTESF_SERVERSETTINGSDIALOG_H

#include <QChar>
#include <QDialog>
#include <QPointer>
#include <QString>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimeEdit;

class KMessageWidget;
class KPageWidget;
class KPageWidgetItem;

namespace tremotesf {
    class MountedDirectoriesWidget;
    class OtherParametersPage;
    class RemoteDirectorySelectionWidget;
    class Rpc;
    class ScriptParametersPage;
    class ServerEditWidget;

    class ServerSettingsDialog final : public QDialog {
        Q_OBJECT

    public:
        explicit ServerSettingsDialog(Rpc* rpc, QWidget* parent = nullptr);
        void accept() override;

    private:
        void setupUi();
        void loadSettings();
        void loadMountedDirectories();
        void loadConnections();
        void updateScriptParametersPage();

        void switchConnection(int index);
        void addConnection();
        void removeConnection();
        [[nodiscard]] bool saveConnectionSettings();

        void addMinFreeSpaceRow(const QString& path = {}, quint64 value = 0, QChar unit = u'G');
        void removeSelectedMinFreeSpaceRows();
        void updateMinFreeSpaceFreeSpace(int row);

        Rpc* mRpc;

        KMessageWidget* mDisconnectedMessageWidget = nullptr;
        KPageWidget* mPageWidget = nullptr;
        QPointer<ScriptParametersPage> mScriptParametersPage = nullptr;
        KPageWidgetItem* mScriptParametersPageItem = nullptr;        QString mScriptParametersRevision;

        QWidget* mConnectionPageWidget = nullptr;
        QComboBox* mConnectionComboBox = nullptr;
        QPushButton* mAddConnectionButton = nullptr;
        QPushButton* mRemoveConnectionButton = nullptr;
        ServerEditWidget* mConnectionEditWidget = nullptr;
        QString mEditedConnectionName{};
        bool mUpdatingConnectionComboBox = false;

        QWidget* mDownloadingPageWidget = nullptr;
        RemoteDirectorySelectionWidget* mDownloadDirectoryWidget = nullptr;
        QCheckBox* mStartAddedTorrentsCheckBox = nullptr;
        QCheckBox* mSequentialDownloadCheckBox = nullptr;
        QCheckBox* mIncompleteFilesCheckBox = nullptr;
        QCheckBox* mIncompleteDirectoryCheckBox = nullptr;
        RemoteDirectorySelectionWidget* mIncompleteDirectoryWidget = nullptr;

        QWidget* mSeedingPageWidget = nullptr;
        QCheckBox* mRatioLimitCheckBox = nullptr;
        QDoubleSpinBox* mRatioLimitSpinBox = nullptr;
        QCheckBox* mIdleSeedingLimitCheckBox = nullptr;
        QSpinBox* mIdleSeedingLimitSpinBox = nullptr;

        QWidget* mQueuePageWidget = nullptr;
        QCheckBox* mMaximumActiveDownloadsCheckBox = nullptr;
        QSpinBox* mMaximumActiveDownloadsSpinBox = nullptr;
        QCheckBox* mMaximumActiveUploadsCheckBox = nullptr;
        QSpinBox* mMaximumActiveUploadsSpinBox = nullptr;
        QCheckBox* mIdleQueueLimitCheckBox = nullptr;
        QSpinBox* mIdleQueueLimitSpinBox = nullptr;
        QCheckBox* mAutoPriorityCheckBox = nullptr;
        QSpinBox* mAutoPriorityMaxHighSpinBox = nullptr;
        QComboBox* mAutoPrioritySortComboBox = nullptr;
        QCheckBox* mQueueMoveToEndCheckBox = nullptr;
        QSpinBox* mQueueMoveToEndMinutesSpinBox = nullptr;

        QTableWidget* mMinFreeSpaceTable = nullptr;
        QPushButton* mAddMinFreeSpaceButton = nullptr;
        QPushButton* mRemoveMinFreeSpaceButton = nullptr;
        QLineEdit* mMinFreeSpaceResumeMarginEdit = nullptr;
        QCheckBox* mMoveCompletedTorrentsCheckBox = nullptr;
        QCheckBox* mMovePartialFilesCheckBox = nullptr;
        QCheckBox* mForceFinishPartialFilesCheckBox = nullptr;

        QWidget* mScriptsPageWidget = nullptr;
        QCheckBox* mScriptTorrentAddedEnabledCheckBox = nullptr;
        QLineEdit* mScriptTorrentAddedFilenameEdit = nullptr;
        QCheckBox* mScriptTorrentDoneEnabledCheckBox = nullptr;
        QLineEdit* mScriptTorrentDoneFilenameEdit = nullptr;
        QCheckBox* mScriptTorrentDoneSeedingEnabledCheckBox = nullptr;
        QLineEdit* mScriptTorrentDoneSeedingFilenameEdit = nullptr;
        QCheckBox* mScriptTorrentDoneRemoveTorrentCheckBox = nullptr;
        QCheckBox* mScriptTorrentDoneRemoveTempFilesCheckBox = nullptr;
        QCheckBox* mScriptTorrentDoneRemoveAllFilesCheckBox = nullptr;

        OtherParametersPage* mOtherParametersPage = nullptr;

        QWidget* mSpeedPageWidget = nullptr;
        QCheckBox* mDownloadSpeedLimitCheckBox = nullptr;
        QSpinBox* mDownloadSpeedLimitSpinBox = nullptr;
        QCheckBox* mUploadSpeedLimitCheckBox = nullptr;
        QSpinBox* mUploadSpeedLimitSpinBox = nullptr;
        QGroupBox* mEnableAlternativeSpeedLimitsGroupBox = nullptr;
        QSpinBox* mAlternativeDownloadSpeedLimitSpinBox = nullptr;
        QSpinBox* mAlternativeUploadSpeedLimitSpinBox = nullptr;
        QGroupBox* mLimitScheduleGroupBox = nullptr;
        QTimeEdit* mLimitScheduleBeginTimeEdit = nullptr;
        QTimeEdit* mLimitScheduleEndTimeEdit = nullptr;
        QComboBox* mLimitScheduleDaysComboBox = nullptr;

        QWidget* mNetworkPageWidget = nullptr;
        QSpinBox* mPeerPortSpinBox = nullptr;
        QCheckBox* mRandomPortCheckBox = nullptr;
        QCheckBox* mPortForwardingCheckBox = nullptr;
        QComboBox* mEncryptionComboBox = nullptr;
        QCheckBox* mUtpCheckBox = nullptr;
        QCheckBox* mPexCheckBox = nullptr;
        QCheckBox* mDhtCheckBox = nullptr;
        QCheckBox* mLpdCheckBox = nullptr;
        QSpinBox* mTorrentPeerLimitSpinBox = nullptr;
        QSpinBox* mGlobalPeerLimitSpinBox = nullptr;

        QWidget* mMountedDirectoriesPageWidget = nullptr;
        MountedDirectoriesWidget* mMountedDirectoriesWidget = nullptr;
    };
}

#endif // TREMOTESF_SERVERSETTINGSDIALOG_H
