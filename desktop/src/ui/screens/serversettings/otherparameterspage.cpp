// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "otherparameterspage.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QAbstractItemView>
#include <QApplication>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QLocale>
#include <QSet>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace tremotesf {
    namespace {
        const QSet<QString>& excludedKeys() {
            // Keys handled by the dedicated pages of ServerSettingsDialog and read-only session-get keys.
            static const QSet<QString> keys{
                // Handled by dedicated pages
                "download-dir"_L1,
                "start-added-torrents"_L1,
                "rename-partial-files"_L1,
                "sequential_download"_L1,
                "incomplete-dir-enabled"_L1,
                "incomplete-dir"_L1,
                "seedRatioLimited"_L1,
                "seedRatioLimit"_L1,
                "idle-seeding-limit-enabled"_L1,
                "idle-seeding-limit"_L1,
                "download-queue-enabled"_L1,
                "download-queue-size"_L1,
                "seed-queue-enabled"_L1,
                "seed-queue-size"_L1,
                "queue-stalled-enabled"_L1,
                "queue-stalled-minutes"_L1,
                "auto_priority_enabled"_L1,
                "auto_priority_max_high"_L1,
                "auto_priority_sort"_L1,
                "queue_move_to_end_enabled"_L1,
                "queue_move_to_end_minutes"_L1,
                "min-free-space"_L1,
                "min-free-space-resume-margin"_L1,
                "move_completed_torrents_enabled"_L1,
                "move_partial_files_enabled"_L1,
                "force_finish_partial_files_enabled"_L1,
                "script-torrent-added-enabled"_L1,
                "script-torrent-added-filename"_L1,
                "script-torrent-done-enabled"_L1,
                "script-torrent-done-filename"_L1,
                "script-torrent-done-seeding-enabled"_L1,
                "script-torrent-done-seeding-filename"_L1,
                "script_torrent_done_remove_torrent_enabled"_L1,
                "script_torrent_done_remove_temp_files_enabled"_L1,
                "script_torrent_done_remove_all_files_enabled"_L1,
                "speed-limit-down-enabled"_L1,
                "speed-limit-down"_L1,
                "speed-limit-up-enabled"_L1,
                "speed-limit-up"_L1,
                "alt-speed-enabled"_L1,
                "alt-speed-down"_L1,
                "alt-speed-up"_L1,
                "alt-speed-time-enabled"_L1,
                "alt-speed-time-begin"_L1,
                "alt-speed-time-end"_L1,
                "alt-speed-time-day"_L1,
                "peer-port"_L1,
                "peer-port-random-on-start"_L1,
                "port-forwarding-enabled"_L1,
                "encryption"_L1,
                "utp-enabled"_L1,
                "pex-enabled"_L1,
                "dht-enabled"_L1,
                "lpd-enabled"_L1,
                "peer-limit-per-torrent"_L1,
                "peer-limit-global"_L1,
                // Read-only or deprecated session-get keys that session-set does not accept
                "version"_L1,
                "rpc-version"_L1,
                "rpc-version-minimum"_L1,
                "rpc-version-semver"_L1,
                "rpc_version"_L1,
                "rpc_version_minimum"_L1,
                "rpc_version_semver"_L1,
                "session-id"_L1,
                "session_id"_L1,
                "config-dir"_L1,
                "config_dir"_L1,
                "download-dir-free-space"_L1,
                "download_dir_free_space"_L1,
                "incomplete-dir-free-space"_L1,
                "incomplete_dir_free_space"_L1,
                "units"_L1,
                "blocklist-size"_L1,
                "blocklist_size"_L1,
                "fork-features"_L1,
                "fork_features"_L1,
                "script_runner"_L1,
                "tcp-enabled"_L1,
                "tcp_enabled"_L1,
            };
            return keys;
        }

        bool parseNumber(const QString& text, double& value) {
            const QString trimmed = text.trimmed();
            bool ok = false;
            value = QLocale::c().toDouble(trimmed, &ok);
            if (!ok) {
                const QLocale locale;
                value = locale.toDouble(trimmed, &ok);
            }
            return ok;
        }

        bool isIntegerValue(double value) {
            return std::isfinite(value) && std::trunc(value) == value &&
                   value >= static_cast<double>(std::numeric_limits<int>::min()) &&
                   value <= static_cast<double>(std::numeric_limits<int>::max());
        }

        QString jsonText(const QJsonValue& value) {
            if (value.isArray()) {
                return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
            }
            if (value.isObject()) {
                return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
            }
            return {};
        }
    }

    OtherParametersPage::OtherParametersPage(QWidget* parent) : QWidget(parent) {
        auto* layout = new QVBoxLayout(this);

        mHintLabel = new QLabel(
            qApp->translate(
                "tremotesf",
                "Daemon parameters that are not shown on the other pages. Changes are applied with session-set."
            ),
            this
        );
        mHintLabel->setWordWrap(true);
        layout->addWidget(mHintLabel);

        mTable = new QTableWidget(0, 2, this);
        mTable->setHorizontalHeaderLabels(
            {qApp->translate("tremotesf", "Parameter"), qApp->translate("tremotesf", "Value")}
        );
        mTable->verticalHeader()->setVisible(false);
        mTable->setWordWrap(false);
        mTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        mTable->setSelectionMode(QAbstractItemView::SingleSelection);
        mTable->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        mTable->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
        auto* header = mTable->horizontalHeader();
        header->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        header->setSectionResizeMode(1, QHeaderView::Stretch);
        layout->addWidget(mTable);
    }

    void OtherParametersPage::setParameters(const QJsonObject& sessionSettings) {
        mTable->setRowCount(0);
        mRows.clear();

        QStringList keys;
        keys.reserve(sessionSettings.size());
        for (auto it = sessionSettings.begin(); it != sessionSettings.end(); ++it) {
            if (!excludedKeys().contains(it.key())) {
                keys.push_back(it.key());
            }
        }
        std::sort(keys.begin(), keys.end(), [](const QString& left, const QString& right) {
            const int result = left.compare(right, Qt::CaseInsensitive);
            return result != 0 ? result < 0 : left < right;
        });

        for (const auto& key : keys) {
            const QJsonValue value = sessionSettings.value(key);
            Kind kind{};
            if (value.isBool()) {
                kind = Kind::Boolean;
            } else if (value.isDouble()) {
                kind = isIntegerValue(value.toDouble()) ? Kind::Integer : Kind::Number;
            } else if (value.isString()) {
                kind = Kind::String;
            } else if (value.isArray() || value.isObject()) {
                kind = Kind::Json;
            } else {
                continue;
            }

            const int row = static_cast<int>(mRows.size());
            mRows.push_back({.key = key, .kind = kind, .original = value});
            mTable->insertRow(row);

            auto* keyItem = new QTableWidgetItem(key);
            keyItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            mTable->setItem(row, 0, keyItem);

            switch (kind) {
            case Kind::Boolean: {
                auto* valueItem = new QTableWidgetItem();
                valueItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
                valueItem->setCheckState(value.toBool() ? Qt::Checked : Qt::Unchecked);
                mTable->setItem(row, 1, valueItem);
                break;
            }
            case Kind::Integer: {
                auto* spinBox = new QSpinBox(mTable);
                spinBox->setRange(std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
                spinBox->setValue(static_cast<int>(value.toDouble()));
                spinBox->setFrame(false);
                mTable->setCellWidget(row, 1, spinBox);
                break;
            }
            case Kind::Number: {
                auto* lineEdit = new QLineEdit(mTable);
                lineEdit->setText(QString::number(value.toDouble(), 'g', 15));
                lineEdit->setFrame(false);
                mTable->setCellWidget(row, 1, lineEdit);
                break;
            }
            case Kind::String: {
                auto* valueItem = new QTableWidgetItem(value.toString());
                valueItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
                mTable->setItem(row, 1, valueItem);
                break;
            }
            case Kind::Json: {
                auto* valueItem = new QTableWidgetItem(jsonText(value));
                valueItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
                mTable->setItem(row, 1, valueItem);
                break;
            }
            }
        }
    }

    bool OtherParametersPage::changes(QJsonObject& properties, QString& error) const {
        for (int row = 0; row < static_cast<int>(mRows.size()); ++row) {
            const auto& parameter = mRows.at(row);
            switch (parameter.kind) {
            case Kind::Boolean: {
                const auto* valueItem = mTable->item(row, 1);
                const bool value = valueItem && valueItem->checkState() == Qt::Checked;
                if (value != parameter.original.toBool()) {
                    properties.insert(parameter.key, value);
                }
                break;
            }
            case Kind::Integer: {
                const auto* spinBox = qobject_cast<QSpinBox*>(mTable->cellWidget(row, 1));
                if (!spinBox) {
                    break;
                }
                const int value = spinBox->value();
                if (value != static_cast<int>(parameter.original.toDouble())) {
                    properties.insert(parameter.key, value);
                }
                break;
            }
            case Kind::Number: {
                const auto* lineEdit = qobject_cast<QLineEdit*>(mTable->cellWidget(row, 1));
                if (!lineEdit) {
                    break;
                }
                double value = 0.0;
                if (!parseNumber(lineEdit->text(), value)) {
                    error = qApp->translate("tremotesf", "Invalid value for parameter \"%1\"").arg(parameter.key);
                    return false;
                }
                if (value != parameter.original.toDouble()) {
                    properties.insert(parameter.key, value);
                }
                break;
            }
            case Kind::String: {
                const auto* valueItem = mTable->item(row, 1);
                const QString value = valueItem ? valueItem->text() : QString();
                if (value != parameter.original.toString()) {
                    properties.insert(parameter.key, value);
                }
                break;
            }
            case Kind::Json: {
                const auto* valueItem = mTable->item(row, 1);
                const QString text = valueItem ? valueItem->text() : QString();
                QJsonParseError parseError{};
                const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &parseError);
                if (parseError.error != QJsonParseError::NoError ||
                    (parameter.original.isArray() && !document.isArray()) ||
                    (parameter.original.isObject() && !document.isObject())) {
                    error = qApp->translate("tremotesf", "Invalid value for parameter \"%1\"").arg(parameter.key);
                    return false;
                }
                const QJsonValue value = document.isArray() ? QJsonValue(document.array())
                                                             : QJsonValue(document.object());
                if (value != parameter.original) {
                    properties.insert(parameter.key, value);
                }
                break;
            }
            }
        }
        return true;
    }
}
