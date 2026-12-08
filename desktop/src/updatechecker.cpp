// SPDX-FileCopyrightText: 2026 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "updatechecker.h"

#include <memory>

#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressDialog>
#include <QStandardPaths>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVersionNumber>

#include "log/log.h"

#ifdef Q_OS_WIN
#    include <windows.h>
#    include <shellapi.h>
#endif

using namespace Qt::StringLiterals;

namespace tremotesf {
    namespace {
        constexpr auto manifestUrl =
            "https://github.com/SNBogdanov/tremotesf-monorepo/releases/latest/download/update.json"_L1;
        constexpr auto releasesUrl = "https://github.com/SNBogdanov/tremotesf-monorepo/releases"_L1;

        QString currentVersion() { return QCoreApplication::applicationVersion(); }
    }

    bool isDevelopmentBuild() {
#ifdef TREMOTESF_DEV_BUILD
        return true;
#else
        return false;
#endif
    }

    UpdateChecker::UpdateChecker(QWidget* parentWindow)
        : QObject(parentWindow), mParentWindow(parentWindow), mNetwork(new QNetworkAccessManager(this)) {}

    void UpdateChecker::checkForUpdates(bool silent) { check(silent, false); }

    void UpdateChecker::checkForRelease() { check(false, true); }

    void UpdateChecker::check(bool silent, bool releaseInstall) {
        if (mReply) {
            return;
        }

        QNetworkRequest request{QUrl(manifestUrl)};
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Tremotesf"));
        request.setRawHeader("Accept", "application/json");
        request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
        info().log("Checking for updates, current version: {}", currentVersion());

        mReply = mNetwork->get(request);
        auto* timeout = new QTimer(mReply);
        timeout->setSingleShot(true);
        timeout->start(15000);
        QObject::connect(timeout, &QTimer::timeout, mReply, &QNetworkReply::abort);
        QObject::connect(mReply, &QNetworkReply::finished, this, [this, silent, releaseInstall] {
            auto* reply = mReply;
            mReply = nullptr;
            reply->deleteLater();

            if (reply->error() != QNetworkReply::NoError) {
                warning().log("Update check failed: {}", reply->errorString());
                if (reply->error() == QNetworkReply::ContentNotFoundError) {
                    // The latest release exists but its update manifest is not published yet or
                    // was removed. There is no newer version to install in that case.
                    info().log("Update manifest not found, assuming no updates");
                    if (!silent) {
                        QMessageBox::information(
                            mParentWindow,
                            qApp->translate("tremotesf", "Check for Updates"),
                            qApp->translate("tremotesf", "You are using the latest version (%1).")
                                .arg(currentVersion())
                        );
                    }
                    return;
                }
                if (!silent) {
                    showError(
                        qApp->translate("tremotesf", "Failed to check for updates: %1").arg(reply->errorString())
                    );
                }
                return;
            }

            QJsonParseError parseError{};
            const auto document = QJsonDocument::fromJson(reply->readAll(), &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
                if (!silent) {
                    showError(qApp->translate("tremotesf", "Invalid update manifest"));
                }
                return;
            }

            const auto object = document.object();
            const auto version = object.value("version"_L1).toString();
            const auto remoteVersion = QVersionNumber::fromString(version);
            const auto localVersion = QVersionNumber::fromString(currentVersion());
            if (remoteVersion.isNull()) {
                if (!silent) {
                    showError(qApp->translate("tremotesf", "Invalid update manifest"));
                }
                return;
            }

            const int versionComparison = QVersionNumber::compare(remoteVersion, localVersion);
            if (!releaseInstall && versionComparison <= 0) {
                info().log("No updates available, latest version: {}", version);
                if (!silent) {
                    QMessageBox::information(
                        mParentWindow,
                        qApp->translate("tremotesf", "Check for Updates"),
                        qApp->translate("tremotesf", "You are using the latest version (%1).").arg(currentVersion())
                    );
                }
                return;
            }

            const auto windows = object.value("windows"_L1).toObject();
            const auto url = QUrl(windows.value("url"_L1).toString());
            const auto sha256 = windows.value("sha256"_L1).toString();
            if (!url.isValid() || !url.scheme().startsWith("https"_L1) || sha256.isEmpty()) {
                if (!silent) {
                    showError(qApp->translate("tremotesf", "Update manifest does not contain a Windows package"));
                }
                return;
            }

            if (releaseInstall && versionComparison < 0) {
                info().log("Latest release is older than this development build: {}", version);
                if (!silent) {
                    QMessageBox::information(
                        mParentWindow,
                        //: Dialog title when a development build checks the published release
                        qApp->translate("tremotesf", "Return to Release"),
                        qApp->translate(
                            "tremotesf",
                            "The latest release (%1) is older than this development build (%2); nothing to install."
                        ).arg(version, currentVersion())
                    );
                }
                return;
            }

            QString dialogTitle{};
            QString dialogText{};
            if (releaseInstall && versionComparison == 0) {
                //: Dialog title when a development build offers the published release
                dialogTitle = qApp->translate("tremotesf", "Return to Release");
                dialogText = qApp->translate(
                                 "tremotesf",
                                 "Reinstall the release build %1 over this development build?"
                )
                                 .arg(version);
                info().log("Release reinstall available: {}", version);
            } else {
                dialogTitle = qApp->translate("tremotesf", "Update Available");
                dialogText = qApp->translate(
                                 "tremotesf",
                                 "Version %1 is available. Current version: %2.\n\nDownload and install it now?"
                )
                                 .arg(version, currentVersion());
                info().log("Update available: {}", version);
            }

            QMessageBox dialog(
                QMessageBox::Question,
                dialogTitle,
                dialogText,
                QMessageBox::Yes | QMessageBox::No,
                mParentWindow
            );
            dialog.setDefaultButton(QMessageBox::Yes);
            if (dialog.exec() != QMessageBox::Yes) {
                return;
            }

            downloadUpdate(url, sha256, version);
        });
    }

    void UpdateChecker::downloadUpdate(const QUrl& url, const QString& sha256, const QString& version) {
        if (mDownloadReply) {
            return;
        }

        const auto directory = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
        if (directory.isEmpty()) {
            showError(qApp->translate("tremotesf", "Failed to find a temporary directory"));
            return;
        }
        QDir().mkpath(directory);
        const auto filePath = QDir(directory).filePath(QStringLiteral("tremotesf-update-%1.msi").arg(version));
        auto file = std::make_unique<QFile>(filePath);
        if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            showError(qApp->translate("tremotesf", "Failed to create update file: %1").arg(file->errorString()));
            return;
        }

        mProgress = new QProgressDialog(
            qApp->translate("tremotesf", "Downloading update..."),
            qApp->translate("tremotesf", "Cancel"),
            0,
            100,
            mParentWindow
        );
        mProgress->setWindowModality(Qt::WindowModal);
        mProgress->setMinimumDuration(0);
        mProgress->setValue(0);
        mProgress->show();

        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Tremotesf"));
        request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
        mDownloadReply = mNetwork->get(request);
        auto* reply = mDownloadReply;

        QObject::connect(mProgress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
        QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply, file = file.get()] {
            file->write(reply->readAll());
        });
        QObject::connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
            if (mProgress && total > 0) {
                mProgress->setValue(static_cast<int>(received * 100 / total));
            }
        });
        QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, file = file.release(), sha256, filePath] {
            std::unique_ptr<QFile> fileGuard(file);
            mDownloadReply = nullptr;
            reply->deleteLater();

            file->write(reply->readAll());
            file->close();
            closeProgress();

            if (reply->error() != QNetworkReply::NoError) {
                QFile::remove(filePath);
                showError(qApp->translate("tremotesf", "Failed to download update: %1").arg(reply->errorString()));
                return;
            }

            QFile downloaded(filePath);
            if (!downloaded.open(QIODevice::ReadOnly)) {
                QFile::remove(filePath);
                showError(qApp->translate("tremotesf", "Failed to open downloaded update"));
                return;
            }
            const auto actualHash =
                QString::fromLatin1(QCryptographicHash::hash(downloaded.readAll(), QCryptographicHash::Sha256).toHex());
            downloaded.close();
            if (actualHash.compare(sha256, Qt::CaseInsensitive) != 0) {
                QFile::remove(filePath);
                showError(qApp->translate("tremotesf", "Update file checksum mismatch"));
                return;
            }

#ifdef Q_OS_WIN
            installUpdateAndRestart(filePath);
#else
            showError(qApp->translate("tremotesf", "Update installation is supported only on Windows"));
#endif
        });
    }

#ifdef Q_OS_WIN
    void UpdateChecker::installUpdateAndRestart(const QString& msiPath) {
        // The application must exit before the installer replaces its files, and nothing would
        // bring it back afterwards. Start a detached helper that waits for this process to exit,
        // runs the installer and then launches the application again. The helper runs unelevated,
        // so the restarted application is a normal user process; only msiexec is elevated.
        const auto directory = QFileInfo(msiPath).absolutePath();
        if (directory.isEmpty()) {
            showError(qApp->translate("tremotesf", "Failed to find a temporary directory"));
            return;
        }
        const auto scriptPath = QDir(directory).filePath(QStringLiteral("tremotesf-update-helper.ps1"));
        QFile script(scriptPath);
        if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            showError(qApp->translate("tremotesf", "Failed to create update file: %1").arg(script.errorString()));
            return;
        }
        script.write(R"PS(param([int]$AppPid, [string]$MsiPath, [string]$AppExe)
$log = Join-Path $env:TEMP 'tremotesf-update.log'
while (Get-Process -Id $AppPid -ErrorAction SilentlyContinue) { Start-Sleep -Milliseconds 500 }
try {
    $process = Start-Process -FilePath 'msiexec.exe' -ArgumentList '/i', ('"' + $MsiPath + '"'), '/passive', '/norestart' -Verb RunAs -Wait -PassThru
    if ($process.ExitCode -ne 0 -and $process.ExitCode -ne 3010) {
        "msiexec exit code $($process.ExitCode)" | Add-Content -LiteralPath $log
    }
} catch {
    $_ | Out-String | Add-Content -LiteralPath $log
} finally {
    Start-Process -FilePath $AppExe
    Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force -ErrorAction SilentlyContinue
}
)PS");
        script.close();

        const QStringList arguments{
            QStringLiteral("-NoProfile"),
            QStringLiteral("-ExecutionPolicy"),
            QStringLiteral("Bypass"),
            QStringLiteral("-WindowStyle"),
            QStringLiteral("Hidden"),
            QStringLiteral("-File"),
            scriptPath,
            QStringLiteral("-AppPid"),
            QString::number(QCoreApplication::applicationPid()),
            QStringLiteral("-MsiPath"),
            msiPath,
            QStringLiteral("-AppExe"),
            QCoreApplication::applicationFilePath()
        };
        const auto started = QProcess::startDetached(QStringLiteral("powershell.exe"), arguments);
        if (!started) {
            QFile::remove(scriptPath);
            showError(qApp->translate("tremotesf", "Failed to start the installer"));
            return;
        }
        QCoreApplication::quit();
    }
#endif

    void UpdateChecker::showError(const QString& message) {
        QMessageBox::warning(mParentWindow, qApp->translate("tremotesf", "Check for Updates"), message);
    }

    void UpdateChecker::closeProgress() {
        if (mProgress) {
            mProgress->close();
            mProgress->deleteLater();
            mProgress = nullptr;
        }
    }
}
