// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "whisparrrenamedialog.h"

#include <algorithm>
#include <memory>
#include <ranges>
#include <utility>

#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFont>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressBar>
#include <QPushButton>
#include <QHash>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include "rpc/rpc.h"
#include "rpc/torrent.h"
#include "settings.h"
#include "whisparrutils.h"

using namespace Qt::StringLiterals;

namespace tremotesf {
    namespace {
        QString replaceFileName(const QString& oldPath, const QString& newFileName) {
            const auto directory = QFileInfo(oldPath).path();
            if (directory.isEmpty() || directory == "."_L1) {
                return newFileName;
            }
            return directory + QStringLiteral("/") + newFileName;
        }

        /// Appends the extension of the original file to a base name that came from the torrent
        /// name. The torrent name itself is used as-is, even if it contains dots.
        QString appendOriginalExtension(const QString& baseName, const QString& oldPath) {
            const auto suffix = QFileInfo(oldPath).suffix();
            if (suffix.isEmpty()
                || QFileInfo(baseName).suffix().compare(suffix, Qt::CaseInsensitive) == 0) {
                return baseName;
            }
            return baseName + QStringLiteral(".") + suffix;
        }

        /// True when the torrent contains exactly one video file, ignoring extras such as .nfo,
        /// .txt and files in sample directories.
        bool hasSingleMediaFile(const Torrent* torrent) {
            if (!torrent) {
                return false;
            }
            int count = 0;
            for (const auto& file : torrent->files()) {
                if (whisparr::isVideoFile(file.path) && !whisparr::isInSampleDirectory(file.path)) {
                    if (++count > 1) {
                        return false;
                    }
                }
            }
            return count == 1;
        }
    }

    WhisparrRenameDialog::WhisparrRenameDialog(
        Rpc* rpc, QVector<Torrent*> torrents, QString baseUrl, QString apiKey, QWidget* parent
    )
        : QDialog(parent),
          mRpc(rpc),
          mTorrents(std::move(torrents)),
          mBaseUrl(std::move(baseUrl)),
          mApiKey(std::move(apiKey)),
          mNetwork(new QNetworkAccessManager(this)) {
        setWindowTitle(qApp->translate("tremotesf", "Whisparr: recognize and rename"));
        resize(1200, 650);

        auto* layout = new QVBoxLayout(this);

        auto* infoLabel = new QLabel(this);
        infoLabel->setWordWrap(true);
        if (mTorrents.size() == 1 && mTorrents.first()) {
            infoLabel->setText(qApp->translate("tremotesf", "Torrent: %1").arg(mTorrents.first()->data().name));
        } else {
            infoLabel->setText(qApp->translate("tremotesf", "Torrents: %1").arg(mTorrents.size()));
        }
        layout->addWidget(infoLabel);

        const bool multipleTorrents = mTorrents.size() > 1;
        mNewNameColumn = multipleTorrents ? 2 : 1;
        mTable = new QTableWidget(this);
        mTable->setColumnCount(multipleTorrents ? 3 : 2);
        if (multipleTorrents) {
            mTable->setHorizontalHeaderLabels(
                {qApp->translate("tremotesf", "Torrent"),
                 qApp->translate("tremotesf", "File"),
                 qApp->translate("tremotesf", "New name")}
            );
        } else {
            mTable->setHorizontalHeaderLabels(
                {qApp->translate("tremotesf", "File"), qApp->translate("tremotesf", "New name")}
            );
        }
        auto* header = mTable->horizontalHeader();
        for (int column = 0; column < mTable->columnCount(); ++column) {
            header->setSectionResizeMode(column, QHeaderView::Interactive);
        }
        header->setMinimumSectionSize(120);
        // Long scene names must stay readable: elide in the middle so that the beginning and the
        // file extension remain visible, and show the full text in tooltips.
        mTable->setTextElideMode(Qt::ElideMiddle);
        mTable->setWordWrap(false);
        const auto headerState = multipleTorrents ? Settings::instance()->get_whisparrRenameDialogMultiHeaderState()
                                                  : Settings::instance()->get_whisparrRenameDialogHeaderState();
        if (!headerState.isEmpty()) {
            header->restoreState(headerState);
            for (int column = 0; column < mTable->columnCount(); ++column) {
                if (mTable->columnWidth(column) < header->minimumSectionSize()) {
                    mTable->setColumnWidth(column, header->minimumSectionSize());
                }
            }
        } else if (multipleTorrents) {
            mTable->setColumnWidth(0, 300);
            mTable->setColumnWidth(1, 560);
            mTable->setColumnWidth(2, 560);
        } else {
            mTable->setColumnWidth(0, 620);
            mTable->setColumnWidth(1, 620);
        }
        mTable->verticalHeader()->setVisible(false);
        mTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        mTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        layout->addWidget(mTable);

        mStatusLabel = new QLabel(this);
        mStatusLabel->setWordWrap(true);
        layout->addWidget(mStatusLabel);

        mProgress = new QProgressBar(this);
        mProgress->setTextVisible(false);
        layout->addWidget(mProgress);

        auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        mRenameButton = buttonBox->button(QDialogButtonBox::Ok);
        mRenameButton->setText(qApp->translate("tremotesf", "Rename"));
        mRenameButton->setEnabled(false);
        mCancelButton = buttonBox->button(QDialogButtonBox::Cancel);
        QObject::connect(buttonBox, &QDialogButtonBox::accepted, this, &WhisparrRenameDialog::accept);
        QObject::connect(buttonBox, &QDialogButtonBox::rejected, this, &WhisparrRenameDialog::reject);
        layout->addWidget(buttonBox);

        collectFiles();
        mTable->setRowCount(static_cast<int>(mEntries.size()));
        for (int i = 0; i < mEntries.size(); ++i) {
            const auto& entry = mEntries[i];
            if (multipleTorrents) {
                auto* torrentItem = new QTableWidgetItem(entry.torrentName);
                torrentItem->setToolTip(entry.torrentName);
                mTable->setItem(i, 0, torrentItem);
                auto* fileItem = new QTableWidgetItem(QFileInfo(entry.oldPath).fileName());
                fileItem->setToolTip(entry.oldPath);
                mTable->setItem(i, 1, fileItem);
            } else {
                auto* fileItem = new QTableWidgetItem(QFileInfo(entry.oldPath).fileName());
                fileItem->setToolTip(entry.oldPath);
                mTable->setItem(i, 0, fileItem);
            }
            mTable->setItem(i, mNewNameColumn, new QTableWidgetItem(QStringLiteral("...")));
            updateTableRow(i);
        }

        mProgress->setRange(0, static_cast<int>(mEntries.size()));
        mProgress->setValue(0);

        if (mEntries.isEmpty()) {
            mStatusLabel->setText(qApp->translate("tremotesf", "No video files to rename"));
            mProgress->hide();
            mRenameButton->setEnabled(false);
        } else {
            updateStatus();
            QTimer::singleShot(0, this, &WhisparrRenameDialog::startNextRequest);
        }
    }

    WhisparrRenameDialog::~WhisparrRenameDialog() {
        if (mTable) {
            const auto headerState = mTable->horizontalHeader()->saveState();
            if (mTable->columnCount() > 2) {
                Settings::instance()->set_whisparrRenameDialogMultiHeaderState(headerState);
            } else {
                Settings::instance()->set_whisparrRenameDialogHeaderState(headerState);
            }
        }
        if (mReply) {
            QObject::disconnect(mReply, nullptr, this, nullptr);
            mReply->abort();
            mReply->deleteLater();
            mReply = nullptr;
        }
    }

    void WhisparrRenameDialog::collectFiles() {
        for (auto* torrent : mTorrents) {
            if (!torrent) {
                continue;
            }
            const auto& files = torrent->files();
            const bool singleFile = files.size() == 1;
            const auto torrentName = torrent->data().name;
            const auto downloadDirectory = torrent->data().downloadDirectory;
            for (const auto& file : files) {
                if (!singleFile && (!whisparr::isVideoFile(file.path) || whisparr::isInSampleDirectory(file.path))) {
                    continue;
                }
                Entry entry{};
                entry.torrent = torrent;
                entry.torrentName = torrentName;
                entry.oldPath = file.path;
                entry.fullPath = whisparr::joinRemotePath(downloadDirectory, file.path);
                mEntries.push_back(std::move(entry));
            }
        }
    }

    void WhisparrRenameDialog::startNextRequest() {
        if (mCurrentIndex >= mEntries.size()) {
            finishParsing();
            return;
        }

        const auto& entry = mEntries[mCurrentIndex];
        updateStatus();

        QNetworkRequest request(parseUrl(entry));
        request.setRawHeader("X-Api-Key", mApiKey.toUtf8());
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Tremotesf"));

        auto* reply = mNetwork->get(request);
        auto sslErrors = std::make_shared<QList<QSslError>>();
        QObject::connect(reply, &QNetworkReply::sslErrors, reply, [sslErrors](const QList<QSslError>& errors) {
            *sslErrors = errors;
        });
        whisparr::applySelfSignedCertificatePolicy(reply, Settings::instance()->get_whisparrIgnoreSslErrors());
        mReply = reply;
        auto* timeout = new QTimer(reply);
        timeout->setSingleShot(true);
        timeout->start(15000);
        QObject::connect(timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
        QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, sslErrors] {
            if (reply != mReply) {
                return;
            }
            mReply = nullptr;

            auto& entry = mEntries[mCurrentIndex];
            const auto usedTitle = parseTitle(entry);
            const auto* torrent = entry.torrent.data();
            const bool singleMediaFile = hasSingleMediaFile(torrent);
            bool tryTorrentNameFallback = false;
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto clearCandidates = [&entry] {
                entry.candidateNames.clear();
                entry.parseError.clear();
            };
            if (httpStatus == 401) {
                entry.error = qApp->translate("tremotesf", "Invalid Whisparr API key");
                clearCandidates();
            } else if (reply->error() != QNetworkReply::NoError) {
                if (reply->error() == QNetworkReply::OperationCanceledError) {
                    entry.error = qApp->translate("tremotesf", "Connection to Whisparr timed out");
                } else if (!sslErrors->isEmpty()) {
                    entry.error = qApp->translate("tremotesf", "TLS errors:")
                                  + QStringLiteral("\n")
                                  + whisparr::sslErrorsText(*sslErrors);
                } else {
                    entry.error = reply->errorString();
                }
                clearCandidates();
            } else if (httpStatus == 204) {
                entry.error = entry.candidateNames.size() > 1 ? entry.parseError
                                                              : qApp->translate("tremotesf", "File was not recognized");
                tryTorrentNameFallback = true;
            } else if (httpStatus != 200) {
                entry.error = qApp->translate("tremotesf", "Whisparr returned HTTP status %1").arg(httpStatus);
                clearCandidates();
            } else {
                const auto document = QJsonDocument::fromJson(reply->readAll());
                const auto object = document.object();
                const auto episodes = object.value("episodes"_L1).toArray();
                const auto candidates = object.value("candidates"_L1).toArray();
                const auto oldName = QFileInfo(entry.oldPath).fileName();
                const auto collectCandidateNames = [&oldName](const QJsonArray& candidateArray) {
                    QStringList names{};
                    for (const auto& candidateValue : candidateArray) {
                        const auto fileName = candidateValue.toObject().value("fileName"_L1).toString();
                        if (fileName.isEmpty()) {
                            continue;
                        }
                        const auto finalName = whisparr::ensureFileExtension(fileName, oldName);
                        if (finalName.isEmpty()) {
                            continue;
                        }
                        const auto alreadyPresent = std::ranges::any_of(names, [&](const QString& existing) {
                            return existing.compare(finalName, Qt::CaseInsensitive) == 0;
                        });
                        if (!alreadyPresent) {
                            names.append(finalName);
                        }
                    }
                    return names;
                };

                // episodes[0] is the episode Whisparr matched for this file. The candidates list is
                // not ordered by relevance (it contains every episode of that release), so its first
                // item can be a different episode and must not be used directly.
                QString newFileName{};
                if (!episodes.isEmpty()) {
                    const auto matchedEpisode = episodes.first().toObject();
                    newFileName = matchedEpisode.value("fileName"_L1).toString();
                    if (newFileName.isEmpty()) {
                        const auto episodeId = matchedEpisode.value("id"_L1).toInt();
                        for (const auto& candidateValue : candidates) {
                            const auto candidate = candidateValue.toObject();
                            if (candidate.value("episodeId"_L1).toInt() == episodeId) {
                                newFileName = candidate.value("fileName"_L1).toString();
                                break;
                            }
                        }
                    }
                }
                if (newFileName.isEmpty()) {
                    // Whisparr did not pick an episode, but may offer several candidate names.
                    // Keep them so that the user can choose one manually or go back to the error.
                    const auto responseCandidates = collectCandidateNames(candidates);
                    if (responseCandidates.size() > 1) {
                        for (const auto& name : responseCandidates) {
                            const auto alreadyPresent =
                                std::ranges::any_of(entry.candidateNames, [&](const QString& existing) {
                                    return existing.compare(name, Qt::CaseInsensitive) == 0;
                                });
                            if (!alreadyPresent) {
                                entry.candidateNames.append(name);
                            }
                        }
                        if (entry.parseError.isEmpty()) {
                            entry.parseError = qApp->translate("tremotesf", "Multiple candidates, choose one");
                        }
                    }
                    // Do not fall back to the first candidate when no episode matched: the
                    // candidates list is not ordered by relevance and its first item may belong to
                    // a different scene (for example, a nearby date).
                    if (singleMediaFile && !episodes.isEmpty()
                        && (entry.useTorrentName || entry.torrentName == usedTitle)) {
                        // Whisparr recognized the torrent name but did not return a file name for
                        // it: use the recognized torrent name and keep the original extension.
                        newFileName = appendOriginalExtension(entry.torrentName, entry.oldPath);
                    } else if (!entry.useTorrentName) {
                        tryTorrentNameFallback = true;
                    }
                }

                if (!newFileName.isEmpty()) {
                    const auto newName = whisparr::ensureFileExtension(newFileName, oldName);
                    entry.newPath = replaceFileName(entry.oldPath, newName);
                    entry.parsed = true;
                    entry.changed = entry.newPath != entry.oldPath;
                    entry.error.clear();
                    entry.parseError.clear();
                    entry.candidateNames.clear();
                    entry.selectedCandidate = -1;
                    entry.duplicateConflict = false;
                } else {
                    entry.parsed = false;
                    entry.changed = false;
                    entry.duplicateConflict = false;
                    entry.newPath = entry.oldPath;
                    if (entry.candidateNames.size() > 1) {
                        entry.error = entry.parseError;
                    } else {
                        entry.error = qApp->translate("tremotesf", "File was not recognized");
                    }
                }
            }

            if (tryTorrentNameFallback && singleMediaFile && !entry.useTorrentName && !entry.torrentName.isEmpty()) {
                // The file name was not recognized: try the torrent name without the file path, as
                // the path can make Whisparr resolve the site from the file name instead.
                entry.useTorrentName = true;
                entry.error.clear();
                updateTableRow(static_cast<int>(mCurrentIndex));
                reply->deleteLater();
                QTimer::singleShot(0, this, &WhisparrRenameDialog::startNextRequest);
                return;
            }

            updateTableRow(static_cast<int>(mCurrentIndex));
            ++mCurrentIndex;
            mProgress->setValue(static_cast<int>(mCurrentIndex));
            reply->deleteLater();
            QTimer::singleShot(0, this, &WhisparrRenameDialog::startNextRequest);
        });
    }

    void WhisparrRenameDialog::finishParsing() {
        updateDuplicateConflicts();

        for (int i = 0; i < mEntries.size(); ++i) {
            if (mEntries[i].candidateNames.size() > 1) {
                createCandidateCombo(i);
            }
            updateTableRow(i);
            updateCandidateCombo(i);
        }

        mProgress->hide();
        updateParsingSummary();
    }

    void WhisparrRenameDialog::updateDuplicateConflicts() {
        // When two files resolve to the same name, Whisparr recognized them as the same scene and
        // one of them is necessarily wrong. Renaming would then produce a collision (or a made-up
        // "name (2).mkv"), so mark such rows as conflicting instead of changing their targets.
        QHash<QString, int> targetCounts{};
        for (const auto& entry : mEntries) {
            const auto target =
                (entry.parsed && entry.changed ? entry.targetFullPath() : entry.fullPath).toLower();
            ++targetCounts[target];
        }
        for (auto& entry : mEntries) {
            entry.duplicateConflict =
                entry.parsed && entry.changed && targetCounts.value(entry.targetFullPath().toLower()) > 1;
        }
    }

    void WhisparrRenameDialog::createCandidateCombo(int row) {
        if (row < 0 || row >= mEntries.size()) {
            return;
        }
        if (qobject_cast<QComboBox*>(mTable->cellWidget(row, mNewNameColumn))) {
            return;
        }
        const auto& entry = mEntries[row];
        auto* const combo = new QComboBox(mTable);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(20);
        combo->addItem(entry.parseError);
        for (const auto& name : entry.candidateNames) {
            combo->addItem(name);
        }
        combo->setCurrentIndex(entry.selectedCandidate + 1);
        mTable->setCellWidget(row, mNewNameColumn, combo);
        QObject::connect(combo, &QComboBox::currentIndexChanged, this, [this, row](int index) {
            applyCandidateSelection(row, index);
        });
        updateCandidateCombo(row);
    }

    void WhisparrRenameDialog::applyCandidateSelection(int row, int index) {
        if (row < 0 || row >= mEntries.size()) {
            return;
        }
        auto& entry = mEntries[row];
        if (index <= 0) {
            entry.selectedCandidate = -1;
            entry.parsed = false;
            entry.changed = false;
            entry.duplicateConflict = false;
            entry.error = entry.parseError;
            entry.newPath = entry.oldPath;
        } else {
            const auto candidateIndex = index - 1;
            if (candidateIndex >= entry.candidateNames.size()) {
                return;
            }
            entry.selectedCandidate = candidateIndex;
            entry.newPath = replaceFileName(entry.oldPath, entry.candidateNames.at(candidateIndex));
            entry.parsed = true;
            entry.changed = entry.newPath != entry.oldPath;
            entry.error.clear();
        }

        updateDuplicateConflicts();
        for (int i = 0; i < mEntries.size(); ++i) {
            updateTableRow(i);
            updateCandidateCombo(i);
        }
        updateParsingSummary();
    }

    void WhisparrRenameDialog::updateCandidateCombo(int row) {
        auto* const combo = qobject_cast<QComboBox*>(mTable->cellWidget(row, mNewNameColumn));
        if (!combo) {
            return;
        }
        const auto& entry = mEntries[row];
        if (entry.duplicateConflict) {
            combo->setStyleSheet(QStringLiteral("QComboBox { color: #c62828; }"));
            combo->setToolTip(qApp->translate("tremotesf", "Another file would get the same name, not renamed"));
        } else {
            combo->setStyleSheet({});
            combo->setToolTip(combo->currentIndex() == 0 ? entry.parseError : entry.newPath);
        }
    }

    void WhisparrRenameDialog::updateParsingSummary() {
        const auto parsedCount =
            static_cast<int>(std::ranges::count_if(mEntries, [](const Entry& entry) { return entry.parsed; }));
        const auto changedCount = static_cast<int>(std::ranges::count_if(mEntries, [](const Entry& entry) {
            return entry.changed && !entry.duplicateConflict;
        }));
        if (parsedCount == 0) {
            mStatusLabel->setText(qApp->translate("tremotesf", "Whisparr could not recognize any files"));
        } else {
            mStatusLabel->setText(
                qApp->translate("tremotesf", "Recognized: %1, to rename: %2").arg(parsedCount).arg(changedCount)
            );
        }
        mRenameButton->setEnabled(changedCount > 0);
    }

    void WhisparrRenameDialog::updateTableRow(int row) {
        if (row < 0 || row >= mEntries.size()) {
            return;
        }
        const auto& entry = mEntries[row];
        auto* nameItem = mTable->item(row, mNewNameColumn);
        if (!nameItem) {
            return;
        }

        static const QColor successColor(0x2e, 0x7d, 0x32);
        static const QColor errorColor(0xc6, 0x28, 0x28);

        auto font = nameItem->font();
        font.setBold(false);
        font.setItalic(false);
        if (!entry.renameError.isEmpty()) {
            // Renaming failed: show the server's error and keep the row marked in red.
            nameItem->setText(entry.renameError);
            font.setItalic(true);
            nameItem->setForeground(errorColor);
        } else if (entry.renamed) {
            nameItem->setText(QFileInfo(entry.newPath).fileName());
            font.setBold(true);
            nameItem->setForeground(successColor);
        } else if (entry.duplicateConflict) {
            nameItem->setText(qApp->translate("tremotesf", "Another file would get the same name, not renamed"));
            font.setItalic(true);
            nameItem->setData(Qt::ForegroundRole, QVariant{});
        } else if (!entry.error.isEmpty()) {
            nameItem->setText(entry.error);
            font.setItalic(true);
            nameItem->setData(Qt::ForegroundRole, QVariant{});
        } else if (entry.changed) {
            nameItem->setText(QFileInfo(entry.newPath).fileName());
            font.setBold(true);
            nameItem->setData(Qt::ForegroundRole, QVariant{});
        } else if (entry.parsed) {
            nameItem->setText(QFileInfo(entry.newPath).fileName());
            nameItem->setData(Qt::ForegroundRole, QVariant{});
        } else {
            nameItem->setText(QStringLiteral("..."));
            nameItem->setData(Qt::ForegroundRole, QVariant{});
        }
        nameItem->setFont(font);
        if (!entry.renameError.isEmpty()) {
            nameItem->setToolTip(entry.renameError);
        } else if (entry.duplicateConflict) {
            nameItem->setToolTip(qApp->translate("tremotesf", "Another file would get the same name, not renamed"));
        } else {
            nameItem->setToolTip(entry.error.isEmpty() ? entry.newPath : entry.error);
        }
    }

    void WhisparrRenameDialog::updateStatus() {
        mStatusLabel->setText(qApp->translate("tremotesf", "Recognizing: %1 (%2/%3)")
                                  .arg(QFileInfo(mEntries[mCurrentIndex].oldPath).fileName())
                                  .arg(mCurrentIndex + 1)
                                  .arg(mEntries.size()));
    }

    QString WhisparrRenameDialog::parseTitle(const Entry& entry) const {
        const auto fileName = QFileInfo(entry.oldPath).fileName();
        const auto* torrent = entry.torrent.data();
        if (!hasSingleMediaFile(torrent)) {
            return fileName;
        }
        if (entry.useTorrentName) {
            return entry.torrentName;
        }
        // A single file is the whole torrent, so the topic name describes it better. The torrent
        // name is tried as a fallback when the file name is not recognized.
        return whisparr::preferredTitle(torrent->data().topicName, fileName);
    }

    QUrl WhisparrRenameDialog::parseUrl(const Entry& entry) const {
        // When parsing the torrent name, omit the path: the individual file path makes Whisparr
        // resolve the site from the file name and can override the recognized torrent title.
        return whisparr::parseUrl(
            mBaseUrl,
            parseTitle(entry),
            entry.useTorrentName ? QString{} : entry.fullPath
        );
    }

    void WhisparrRenameDialog::accept() {
        if (mRenaming) {
            return;
        }
        if (mRenamingFinished) {
            QDialog::accept();
            return;
        }
        startRenaming();
    }

    void WhisparrRenameDialog::reject() {
        // Closing is allowed only when nothing is being renamed: a half-finished rename would leave
        // the dialog with no way to report per-file results.
        if (mRenaming) {
            return;
        }
        QDialog::reject();
    }

    void WhisparrRenameDialog::startRenaming() {
        mRenames.clear();
        for (qsizetype i = 0; i < mEntries.size(); ++i) {
            const auto& entry = mEntries[i];
            if (entry.changed && !entry.duplicateConflict && entry.torrent) {
                mRenames.push_back(i);
            }
        }
        if (mRenames.isEmpty()) {
            QDialog::accept();
            return;
        }

        // Replace candidate selectors with plain cells before renaming, so that per-row results
        // (success or rename error) are visible.
        for (int i = 0; i < mEntries.size(); ++i) {
            if (mTable->cellWidget(i, mNewNameColumn)) {
                mTable->setCellWidget(i, mNewNameColumn, nullptr);
                updateTableRow(i);
            }
        }

        mRenaming = true;
        mRenameIndex = 0;
        mRenameButton->setEnabled(false);
        mCancelButton->setEnabled(false);
        mProgress->setRange(0, static_cast<int>(mRenames.size()));
        mProgress->setValue(0);
        mProgress->setVisible(true);
        startNextRename();
    }

    void WhisparrRenameDialog::startNextRename() {
        if (mRenameIndex >= mRenames.size()) {
            finishRenaming();
            return;
        }
        const auto entryIndex = mRenames[mRenameIndex];
        auto& entry = mEntries[entryIndex];
        auto* torrent = entry.torrent.data();
        if (!torrent) {
            entry.renameError = qApp->translate("tremotesf", "Torrent is no longer available");
            updateTableRow(static_cast<int>(entryIndex));
            ++mRenameIndex;
            mProgress->setValue(static_cast<int>(mRenameIndex));
            QTimer::singleShot(0, this, &WhisparrRenameDialog::startNextRename);
            return;
        }

        mStatusLabel->setText(qApp->translate("tremotesf", "Renaming: %1 (%2/%3)")
                                  .arg(QFileInfo(entry.oldPath).fileName())
                                  .arg(mRenameIndex + 1)
                                  .arg(mRenames.size()));

        mRpc->renameTorrentFile(
            torrent->data().id,
            entry.oldPath,
            QFileInfo(entry.newPath).fileName(),
            this,
            [this, entryIndex](const QString& error) {
                auto& renamedEntry = mEntries[entryIndex];
                renamedEntry.renamed = error.isEmpty();
                renamedEntry.renameError = error;
                updateTableRow(static_cast<int>(entryIndex));
                ++mRenameIndex;
                mProgress->setValue(static_cast<int>(mRenameIndex));
                QTimer::singleShot(0, this, &WhisparrRenameDialog::startNextRename);
            }
        );
    }

    void WhisparrRenameDialog::finishRenaming() {
        mRenaming = false;
        mRenamingFinished = true;
        mProgress->setVisible(false);
        const auto renamedCount =
            static_cast<int>(std::ranges::count_if(mEntries, [](const Entry& entry) { return entry.renamed; }));
        const auto failedCount = static_cast<int>(mRenames.size()) - renamedCount;
        if (failedCount == 0) {
            mStatusLabel->setText(
                qApp->translate("tremotesf", "Renamed %n file(s)", nullptr, renamedCount)
            );
        } else {
            mStatusLabel->setText(
                qApp->translate("tremotesf", "Renamed: %1, failed: %2").arg(renamedCount).arg(failedCount)
            );
        }
        // Reuse the Cancel button for closing so that it keeps its place in the right corner,
        // instead of showing the OK button slightly towards the centre.
        mRenameButton->setVisible(false);
        mCancelButton->setText(qApp->translate("tremotesf", "Close"));
        mCancelButton->setEnabled(true);
    }
}
