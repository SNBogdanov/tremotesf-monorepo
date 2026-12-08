// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TREMOTESF_SERVEREDITDIALOG_H
#define TREMOTESF_SERVEREDITDIALOG_H

#include <QDialog>
#include <QString>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace tremotesf {
    struct ConnectionConfiguration;
    struct Server;
    class CertificateTextField;

    class ServerEditWidget final : public QWidget {
        Q_OBJECT

    public:
        explicit ServerEditWidget(QWidget* parent = nullptr);

        void setServer(const Server& server);
        void setNewServerDefaults();

        [[nodiscard]] QString name() const;
        [[nodiscard]] bool hasAcceptableInput() const;
        [[nodiscard]] ConnectionConfiguration connectionConfiguration() const;

    signals:
        void inputChanged();

    private:
        void updateProxyFieldsVisibility();
        void updateServerCertificateFieldsState();
        void updateClientCertificateFieldVisibility();

        QLineEdit* mNameLineEdit = nullptr;
        QLineEdit* mAddressLineEdit = nullptr;
        QSpinBox* mPortSpinBox = nullptr;
        QLineEdit* mApiPathLineEdit = nullptr;

        QFormLayout* mProxyLayout = nullptr;
        QComboBox* mProxyTypeComboBox = nullptr;
        QLineEdit* mProxyHostnameLineEdit = nullptr;
        QSpinBox* mProxyPortSpinBox = nullptr;
        QLineEdit* mProxyUserLineEdit = nullptr;
        QLineEdit* mProxyPasswordLineEdit = nullptr;

        QGroupBox* mHttpsGroupBox = nullptr;
        QComboBox* mServerCertificateModeComboBox = nullptr;
        CertificateTextField* mServerRootCertificateField = nullptr;
        QLabel* mServerLeafCertificateNotice = nullptr;
        CertificateTextField* mServerLeafCertificateField = nullptr;
        QCheckBox* mClientCertificateCheckBox = nullptr;
        CertificateTextField* mClientCertificateField = nullptr;

        QGroupBox* mAuthenticationGroupBox = nullptr;
        QLineEdit* mUsernameLineEdit = nullptr;
        QLineEdit* mPasswordLineEdit = nullptr;

        QSpinBox* mUpdateIntervalSpinBox = nullptr;
        QSpinBox* mTimeoutSpinBox = nullptr;
        QGroupBox* mAutoReconnectGroupBox = nullptr;
        QSpinBox* mAutoReconnectSpinBox = nullptr;
    };

    class ServerEditDialog final : public QDialog {
        Q_OBJECT

    public:
        explicit ServerEditDialog(QWidget* parent = nullptr);
        void accept() override;

    private:
        ServerEditWidget* mEditWidget = nullptr;
        QDialogButtonBox* mDialogButtonBox = nullptr;
    };
}

#endif // TREMOTESF_SERVEREDITDIALOG_H
