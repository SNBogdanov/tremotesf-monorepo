// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TREMOTESF_UI_SCREENS_SERVERSETTINGS_OTHERPARAMETERSPAGE_H
#define TREMOTESF_UI_SCREENS_SERVERSETTINGS_OTHERPARAMETERSPAGE_H

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace tremotesf {
    class OtherParametersPage final : public QWidget {
        Q_OBJECT

    public:
        explicit OtherParametersPage(QWidget* parent = nullptr);

        void setParameters(const QJsonObject& sessionSettings);
        [[nodiscard]] bool changes(QJsonObject& properties, QString& error) const;

    private:
        enum class Kind { Boolean, Integer, Number, String, Json };

        struct Row {
            QString key;
            Kind kind;
            QJsonValue original;
        };

        QLabel* mHintLabel{};
        QTableWidget* mTable{};
        QList<Row> mRows;
    };
}

#endif // TREMOTESF_UI_SCREENS_SERVERSETTINGS_OTHERPARAMETERSPAGE_H
