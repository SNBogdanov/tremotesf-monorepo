// SPDX-FileCopyrightText: 2026 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TREMOTESF_UPDATECHECKER_H
#define TREMOTESF_UPDATECHECKER_H

#include <QObject>

class QNetworkAccessManager;
class QNetworkReply;
class QProgressDialog;
class QUrl;
class QWidget;

namespace tremotesf {
    /// True when this binary was built as a development iteration build.
    [[nodiscard]] bool isDevelopmentBuild();

    class UpdateChecker final : public QObject {
        Q_OBJECT

    public:
        explicit UpdateChecker(QWidget* parentWindow);

        void checkForUpdates(bool silent);

        /// Checks the latest published release and offers to install it even when it is the same
        /// version as this development build or older.
        void checkForRelease();

    private:
        void check(bool silent, bool releaseInstall);
        void downloadUpdate(const QUrl& url, const QString& sha256, const QString& version);
#ifdef Q_OS_WIN
        void installUpdateAndRestart(const QString& msiPath);
#endif
        void showError(const QString& message);
        void closeProgress();

        QWidget* mParentWindow;
        QNetworkAccessManager* mNetwork{};
        QNetworkReply* mReply{};
        QNetworkReply* mDownloadReply{};
        QProgressDialog* mProgress{};
    };
}

#endif // TREMOTESF_UPDATECHECKER_H
