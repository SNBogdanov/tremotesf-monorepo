// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "servereditdialog.h"

#include <algorithm>
#include <array>
#include <vector>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "fileutils.h"
#include "log/log.h"
#include "stdutils.h"
#include "target_os.h"
#include "rpc/servers.h"

using namespace Qt::StringLiterals;

namespace tremotesf {
    namespace {
        // Wheel is not used at all for these controls: the form lives in a scroll area, and an
        // accidental wheel step over a spin box or combo box changed the server port or the
        // selected connection without the user noticing.
        class SpinBoxWithoutWheel final : public QSpinBox {
        public:
            explicit SpinBoxWithoutWheel(QWidget* parent = nullptr) : QSpinBox(parent) {
                setFocusPolicy(Qt::StrongFocus);
            }

        protected:
            void wheelEvent(QWheelEvent* event) override { event->ignore(); }
        };

        class ComboBoxWithoutWheel final : public QComboBox {
        public:
            explicit ComboBoxWithoutWheel(QWidget* parent = nullptr) : QComboBox(parent) {
                setFocusPolicy(Qt::StrongFocus);
            }

        protected:
            void wheelEvent(QWheelEvent* event) override { event->ignore(); }
        };

        constexpr std::array proxyTypeComboBoxValues{
            ConnectionConfiguration::ProxyType::Default,
            ConnectionConfiguration::ProxyType::Http,
            ConnectionConfiguration::ProxyType::Socks5,
            ConnectionConfiguration::ProxyType::None,
        };

        ConnectionConfiguration::ProxyType proxyTypeFromComboBoxIndex(int index) {
            if (index == -1) {
                return ConnectionConfiguration::ProxyType::Default;
            }
            return proxyTypeComboBoxValues.at(static_cast<size_t>(index));
        }

        constexpr std::array serverCertificateModeComboBoxValues{
            ConnectionConfiguration::ServerCertificateMode::None,
            ConnectionConfiguration::ServerCertificateMode::SelfSigned,
            ConnectionConfiguration::ServerCertificateMode::CustomRoot
        };

        ConnectionConfiguration::ServerCertificateMode serverCertificateModeFromComboBoxIndex(int index) {
            if (index == -1) {
                return ConnectionConfiguration::ServerCertificateMode::None;
            }
            return serverCertificateModeComboBoxValues.at(static_cast<size_t>(index));
        }
    }

    class CertificateTextField final : public QWidget {
        Q_OBJECT
    public:
        explicit CertificateTextField(const QString& labelText = {}, QWidget* parent = nullptr) : QWidget(parent) {
            auto layout = new QVBoxLayout(this);
            layout->setContentsMargins({});

            layout->addWidget(&label);
            layout->addWidget(&textEdit);
            layout->addWidget(&mLoadFromFileButton);

            label.setText(labelText);
            textEdit.setMinimumHeight(192);

            QObject::connect(
                &mLoadFromFileButton,
                &QPushButton::clicked,
                this,
                &CertificateTextField::loadCertificateFromFile
            );
        }

        QLabel label;
        QPlainTextEdit textEdit;

    private:
        void loadCertificateFromFile() {
            auto* fileDialog = new QFileDialog(
                nativeParentWidget(),
                //: File chooser dialog title
                qApp->translate("tremotesf", "Select Files")
            );
            fileDialog->setAttribute(Qt::WA_DeleteOnClose);
            fileDialog->setFileMode(QFileDialog::ExistingFile);
            fileDialog->setMimeTypeFilters({"application/x-pem-file"_L1});

            QObject::connect(fileDialog, &QFileDialog::accepted, this, [=, this] {
                try {
                    textEdit.setPlainText(readFile(fileDialog->selectedFiles().constFirst()));
                } catch (const QFileError& e) {
                    warning().logWithException(e, "Failed to read certificate from file");
                }
            });

            if constexpr (targetOs == TargetOs::Windows) {
                fileDialog->open();
            } else {
                fileDialog->show();
            }
        }

        QPushButton mLoadFromFileButton{//: Button
                                        qApp->translate("tremotesf", "Load from file...")
        };
    };

    ServerEditWidget::ServerEditWidget(QWidget* parent) : QWidget(parent) {
        auto* formLayout = new QFormLayout(this);
        formLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

        mNameLineEdit = new QLineEdit(this);
        mNameLineEdit->setValidator(new QRegularExpressionValidator(QRegularExpression(R"(^\S.*)"_L1), this));
        formLayout->addRow(qApp->translate("tremotesf", "Name:"), mNameLineEdit);

        mAddressLineEdit = new QLineEdit(this);
        auto addressValidator = new QRegularExpressionValidator(QRegularExpression(R"(^\S+)"_L1), this);
        mAddressLineEdit->setValidator(addressValidator);
        formLayout->addRow(qApp->translate("tremotesf", "Address:"), mAddressLineEdit);

        mPortSpinBox = new SpinBoxWithoutWheel(this);
        const int maxPort = 65535;
        mPortSpinBox->setMaximum(maxPort);
        formLayout->addRow(qApp->translate("tremotesf", "Port:"), mPortSpinBox);

        mApiPathLineEdit = new QLineEdit(this);
        formLayout->addRow(qApp->translate("tremotesf", "API path:"), mApiPathLineEdit);

        auto proxyGroupBox = new QGroupBox(qApp->translate("tremotesf", "Proxy"), this);
        mProxyLayout = new QFormLayout(proxyGroupBox);
        mProxyLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

        mProxyTypeComboBox = new ComboBoxWithoutWheel(this);
        mProxyTypeComboBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        for (const auto type : proxyTypeComboBoxValues) {
            switch (type) {
            case ConnectionConfiguration::ProxyType::Default:
                //: Default proxy option
                mProxyTypeComboBox->addItem(qApp->translate("tremotesf", "Default"));
                break;
            case ConnectionConfiguration::ProxyType::Http:
                //: HTTP proxy option
                mProxyTypeComboBox->addItem(qApp->translate("tremotesf", "HTTP"));
                break;
            case ConnectionConfiguration::ProxyType::Socks5:
                //: SOCKS5 proxy option
                mProxyTypeComboBox->addItem(qApp->translate("tremotesf", "SOCKS5"));
                break;
            case ConnectionConfiguration::ProxyType::None:
                //: None proxy option
                mProxyTypeComboBox->addItem(qApp->translate("tremotesf", "None"));
                break;
            }
        }
        mProxyLayout->addRow(qApp->translate("tremotesf", "Proxy type:"), mProxyTypeComboBox);

        mProxyHostnameLineEdit = new QLineEdit(this);
        mProxyHostnameLineEdit->setValidator(addressValidator);
        mProxyLayout->addRow(qApp->translate("tremotesf", "Address:"), mProxyHostnameLineEdit);

        mProxyPortSpinBox = new SpinBoxWithoutWheel(this);
        mProxyPortSpinBox->setMaximum(maxPort);
        mProxyLayout->addRow(qApp->translate("tremotesf", "Port:"), mProxyPortSpinBox);

        mProxyUserLineEdit = new QLineEdit(this);
        mProxyLayout->addRow(qApp->translate("tremotesf", "Username:"), mProxyUserLineEdit);
        mProxyPasswordLineEdit = new QLineEdit(this);
        mProxyPasswordLineEdit->setEchoMode(QLineEdit::Password);
        mProxyLayout->addRow(qApp->translate("tremotesf", "Password:"), mProxyPasswordLineEdit);

        formLayout->addRow(proxyGroupBox);

        mHttpsGroupBox = new QGroupBox(qApp->translate("tremotesf", "HTTPS"), this);
        mHttpsGroupBox->setCheckable(true);

        auto httpsGroupBoxLayout = new QFormLayout(mHttpsGroupBox);
        httpsGroupBoxLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

        mServerCertificateModeComboBox = new ComboBoxWithoutWheel(this);
        mServerCertificateModeComboBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        for (const auto type : serverCertificateModeComboBoxValues) {
            switch (type) {
            case ConnectionConfiguration::ServerCertificateMode::None:
                //: Server does not use custom certificates
                mServerCertificateModeComboBox->addItem(qApp->translate("tremotesf", "No"));
                break;
            case ConnectionConfiguration::ServerCertificateMode::SelfSigned:
                mServerCertificateModeComboBox->addItem(qApp->translate("tremotesf", "Self-signed certificate"));
                break;
            case ConnectionConfiguration::ServerCertificateMode::CustomRoot:
                mServerCertificateModeComboBox->addItem(qApp->translate("tremotesf", "Custom CA root certificate"));
                break;
            }
        }

        httpsGroupBoxLayout->addRow(
            qApp->translate("tremotesf", "Server uses custom certificates:"),
            mServerCertificateModeComboBox
        );

        mServerRootCertificateField = new CertificateTextField({}, this);
        httpsGroupBoxLayout->addRow(mServerRootCertificateField);

        mServerLeafCertificateNotice = new QLabel(
            qApp->translate(
                "tremotesf",
                "If server's leaf certificate does not have correct host name, you need to provide it too for "
                "certificate validation to pass"
            ),
            this
        );
        mServerLeafCertificateNotice->setWordWrap(true);
        httpsGroupBoxLayout->addRow(mServerLeafCertificateNotice);

        mServerLeafCertificateField =
            new CertificateTextField(qApp->translate("tremotesf", "Server's leaf certificate in PEM format:"), this);
        httpsGroupBoxLayout->addRow(mServerLeafCertificateField);

        mClientCertificateCheckBox = new QCheckBox(
            //: Check box label
            qApp->translate("tremotesf", "Use client certificate authentication"),
            this
        );
        httpsGroupBoxLayout->addRow(mClientCertificateCheckBox);
        mClientCertificateField = new CertificateTextField(
            qApp->translate("tremotesf", "Client certificate with private key in PEM format:"),
            this
        );
        httpsGroupBoxLayout->addRow(mClientCertificateField);

        formLayout->addRow(mHttpsGroupBox);

        //: Check box label
        mAuthenticationGroupBox = new QGroupBox(qApp->translate("tremotesf", "Authentication"), this);
        mAuthenticationGroupBox->setCheckable(true);
        auto authenticationGroupBoxLayout = new QFormLayout(mAuthenticationGroupBox);
        authenticationGroupBoxLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        mUsernameLineEdit = new QLineEdit(this);
        authenticationGroupBoxLayout->addRow(qApp->translate("tremotesf", "Username:"), mUsernameLineEdit);
        mPasswordLineEdit = new QLineEdit(this);
        mPasswordLineEdit->setEchoMode(QLineEdit::Password);
        authenticationGroupBoxLayout->addRow(qApp->translate("tremotesf", "Password:"), mPasswordLineEdit);
        formLayout->addRow(mAuthenticationGroupBox);

        mUpdateIntervalSpinBox = new SpinBoxWithoutWheel(this);
        mUpdateIntervalSpinBox->setMinimum(1);
        mUpdateIntervalSpinBox->setMaximum(3600);
        //: Suffix that is added to input field with number of seconds, e.g. "30 s"
        mUpdateIntervalSpinBox->setSuffix(qApp->translate("tremotesf", " s"));
        formLayout->addRow(qApp->translate("tremotesf", "Update interval:"), mUpdateIntervalSpinBox);

        mTimeoutSpinBox = new SpinBoxWithoutWheel(this);
        mTimeoutSpinBox->setMinimum(5);
        mTimeoutSpinBox->setMaximum(60);
        //: Suffix that is added to input field with number of seconds, e.g. "30 s"
        mTimeoutSpinBox->setSuffix(qApp->translate("tremotesf", " s"));
        formLayout->addRow(qApp->translate("tremotesf", "Timeout:"), mTimeoutSpinBox);

        //: Check box label
        mAutoReconnectGroupBox = new QGroupBox(qApp->translate("tremotesf", "Auto reconnect on error"), this);
        mAutoReconnectGroupBox->setCheckable(true);
        formLayout->addRow(mAutoReconnectGroupBox);
        auto* autoReconnectFormLayout = new QFormLayout(mAutoReconnectGroupBox);
        autoReconnectFormLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        mAutoReconnectSpinBox = new SpinBoxWithoutWheel(this);
        mAutoReconnectSpinBox->setMinimum(1);
        mAutoReconnectSpinBox->setMaximum(3600);
        //: Suffix that is added to input field with number of seconds, e.g. "30 s"
        mAutoReconnectSpinBox->setSuffix(qApp->translate("tremotesf", " s"));
        autoReconnectFormLayout->addRow(
            qApp->translate("tremotesf", "Auto reconnect interval:"),
            mAutoReconnectSpinBox
        );

        QObject::connect(mProxyTypeComboBox, &QComboBox::currentTextChanged, this, [this] {
            updateProxyFieldsVisibility();
        });
        QObject::connect(mServerCertificateModeComboBox, &QComboBox::currentTextChanged, this, [this] {
            updateServerCertificateFieldsState();
        });
        QObject::connect(mClientCertificateCheckBox, &QCheckBox::toggled, this, [this] {
            updateClientCertificateFieldVisibility();
        });
        QObject::connect(mNameLineEdit, &QLineEdit::textChanged, this, &ServerEditWidget::inputChanged);
        QObject::connect(mAddressLineEdit, &QLineEdit::textChanged, this, &ServerEditWidget::inputChanged);

        updateProxyFieldsVisibility();
        updateServerCertificateFieldsState();
        updateClientCertificateFieldVisibility();
    }

    void ServerEditWidget::setNewServerDefaults() {
        mPortSpinBox->setValue(9091);
        mApiPathLineEdit->setText("/transmission/rpc"_L1);
        mProxyTypeComboBox->setCurrentIndex(
            // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
            indexOfCasted<int>(proxyTypeComboBoxValues, ConnectionConfiguration::ProxyType::Default).value()
        );
        mHttpsGroupBox->setChecked(false);
        mServerCertificateModeComboBox->setCurrentIndex(
            // NOLINTBEGIN(bugprone-unchecked-optional-access)
            indexOfCasted<int>(serverCertificateModeComboBoxValues, ConnectionConfiguration::ServerCertificateMode::None)
                .value()
            // NOLINTEND(bugprone-unchecked-optional-access)
        );
        mAuthenticationGroupBox->setChecked(false);
        mUpdateIntervalSpinBox->setValue(5);
        mTimeoutSpinBox->setValue(30);
        mAutoReconnectGroupBox->setChecked(false);
        mAutoReconnectSpinBox->setValue(30);
    }

    void ServerEditWidget::setServer(const Server& server) {
        mNameLineEdit->setText(server.name);
        mAddressLineEdit->setText(server.connectionConfiguration.address);
        mPortSpinBox->setValue(server.connectionConfiguration.port);
        mApiPathLineEdit->setText(server.connectionConfiguration.apiPath);

        mProxyTypeComboBox->setCurrentIndex(
            // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
            indexOfCasted<int>(proxyTypeComboBoxValues, server.connectionConfiguration.proxyType).value()
        );
        mProxyHostnameLineEdit->setText(server.connectionConfiguration.proxyHostname);
        mProxyPortSpinBox->setValue(server.connectionConfiguration.proxyPort);
        mProxyUserLineEdit->setText(server.connectionConfiguration.proxyUser);
        mProxyPasswordLineEdit->setText(server.connectionConfiguration.proxyPassword);

        mHttpsGroupBox->setChecked(server.connectionConfiguration.https);
        mServerCertificateModeComboBox->setCurrentIndex(
            // NOLINTBEGIN(bugprone-unchecked-optional-access)
            indexOfCasted<int>(
                serverCertificateModeComboBoxValues,
                server.connectionConfiguration.serverCertificateMode
            )
                .value()
            // NOLINTEND(bugprone-unchecked-optional-access)
        );
        mServerRootCertificateField->textEdit.setPlainText(server.connectionConfiguration.serverRootCertificate);
        mServerLeafCertificateField->textEdit.setPlainText(server.connectionConfiguration.serverLeafCertificate);
        mClientCertificateCheckBox->setChecked(server.connectionConfiguration.clientCertificateEnabled);
        mClientCertificateField->textEdit.setPlainText(server.connectionConfiguration.clientCertificate);

        mAuthenticationGroupBox->setChecked(server.connectionConfiguration.authentication);
        mUsernameLineEdit->setText(server.connectionConfiguration.username);
        mPasswordLineEdit->setText(server.connectionConfiguration.password);

        mUpdateIntervalSpinBox->setValue(server.connectionConfiguration.updateInterval);
        mTimeoutSpinBox->setValue(server.connectionConfiguration.timeout);

        mAutoReconnectGroupBox->setChecked(server.connectionConfiguration.autoReconnectEnabled);
        mAutoReconnectSpinBox->setValue(server.connectionConfiguration.autoReconnectInterval);

        updateProxyFieldsVisibility();
        updateServerCertificateFieldsState();
        updateClientCertificateFieldVisibility();
    }

    QString ServerEditWidget::name() const { return mNameLineEdit->text(); }

    bool ServerEditWidget::hasAcceptableInput() const {
        return mNameLineEdit->hasAcceptableInput() && mAddressLineEdit->hasAcceptableInput();
    }

    ConnectionConfiguration ServerEditWidget::connectionConfiguration() const {
        return {
            .address = mAddressLineEdit->text(),
            .port = mPortSpinBox->value(),
            .apiPath = mApiPathLineEdit->text(),

            .proxyType = proxyTypeFromComboBoxIndex(mProxyTypeComboBox->currentIndex()),
            .proxyHostname = mProxyHostnameLineEdit->text(),
            .proxyPort = mProxyPortSpinBox->value(),
            .proxyUser = mProxyUserLineEdit->text(),
            .proxyPassword = mProxyPasswordLineEdit->text(),

            .https = mHttpsGroupBox->isChecked(),

            .serverCertificateMode =
                serverCertificateModeFromComboBoxIndex(mServerCertificateModeComboBox->currentIndex()),
            .serverRootCertificate = mServerRootCertificateField->textEdit.toPlainText().toUtf8(),
            .serverLeafCertificate = mServerLeafCertificateField->textEdit.toPlainText().toUtf8(),

            .clientCertificateEnabled = mClientCertificateCheckBox->isChecked(),
            .clientCertificate = mClientCertificateField->textEdit.toPlainText().toUtf8(),

            .authentication = mAuthenticationGroupBox->isChecked(),
            .username = mUsernameLineEdit->text(),
            .password = mPasswordLineEdit->text(),

            .updateInterval = mUpdateIntervalSpinBox->value(),
            .timeout = mTimeoutSpinBox->value(),

            .autoReconnectEnabled = mAutoReconnectGroupBox->isChecked(),
            .autoReconnectInterval = mAutoReconnectSpinBox->value(),
        };
    }

    void ServerEditWidget::updateProxyFieldsVisibility() {
        bool visible{};
        switch (proxyTypeFromComboBoxIndex(mProxyTypeComboBox->currentIndex())) {
        case ConnectionConfiguration::ProxyType::Default:
        case ConnectionConfiguration::ProxyType::None:
            visible = false;
            break;
        default:
            visible = true;
        }
        for (int i = 1, max = mProxyLayout->rowCount(); i < max; ++i) {
            mProxyLayout->itemAt(i, QFormLayout::LabelRole)->widget()->setVisible(visible);
            mProxyLayout->itemAt(i, QFormLayout::FieldRole)->widget()->setVisible(visible);
        }
    }

    void ServerEditWidget::updateServerCertificateFieldsState() {
        switch (serverCertificateModeFromComboBoxIndex(mServerCertificateModeComboBox->currentIndex())) {
        case ConnectionConfiguration::ServerCertificateMode::SelfSigned:
            mServerRootCertificateField->label.setText(
                qApp->translate("tremotesf", "Server's leaf certificate in PEM format:")
            );
            mServerRootCertificateField->show();
            mServerLeafCertificateNotice->hide();
            mServerLeafCertificateField->hide();
            break;
        case ConnectionConfiguration::ServerCertificateMode::CustomRoot:
            mServerRootCertificateField->label.setText(
                qApp->translate("tremotesf", "Server's CA root certificate in PEM format:")
            );
            mServerRootCertificateField->show();
            mServerLeafCertificateNotice->show();
            mServerLeafCertificateField->show();
            break;
        case ConnectionConfiguration::ServerCertificateMode::None:
        default:
            mServerRootCertificateField->hide();
            mServerLeafCertificateNotice->hide();
            mServerLeafCertificateField->hide();
            break;
        }
    }

    void ServerEditWidget::updateClientCertificateFieldVisibility() {
        mClientCertificateField->setVisible(mClientCertificateCheckBox->isChecked());
    }

    ServerEditDialog::ServerEditDialog(QWidget* parent) : QDialog(parent) {
        auto* topLayout = new QVBoxLayout(this);
        auto* scrollArea = new QScrollArea(this);
        scrollArea->setFrameShape(QFrame::NoFrame);
        scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        scrollArea->setWidgetResizable(true);
        topLayout->addWidget(scrollArea);

        mEditWidget = new ServerEditWidget(this);
        scrollArea->setWidget(mEditWidget);

        mDialogButtonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        QObject::connect(mDialogButtonBox, &QDialogButtonBox::accepted, this, &ServerEditDialog::accept);
        QObject::connect(mDialogButtonBox, &QDialogButtonBox::rejected, this, &ServerEditDialog::reject);
        topLayout->addWidget(mDialogButtonBox);

        //: Dialog title
        setWindowTitle(qApp->translate("tremotesf", "Add Server"));
        mEditWidget->setNewServerDefaults();

        const auto updateAcceptButtonState = [this] {
            mDialogButtonBox->button(QDialogButtonBox::Ok)->setEnabled(mEditWidget->hasAcceptableInput());
        };
        QObject::connect(mEditWidget, &ServerEditWidget::inputChanged, this, updateAcceptButtonState);
        updateAcceptButtonState();

        resize(sizeHint().expandedTo(QSize(384, 512)));
    }

    void ServerEditDialog::accept() {
        const QString name(mEditWidget->name());
        const auto servers = Servers::instance()->servers();
        std::vector<MountedDirectory> mountedDirectories{};
        const auto found = std::ranges::find(servers, name, &Server::name);
        if (found != servers.cend()) {
            QMessageBox messageBox(
                QMessageBox::Warning,
                //: Dialog title
                qApp->translate("tremotesf", "Overwrite Server"),
                qApp->translate("tremotesf", "Server already exists"),
                QMessageBox::Ok | QMessageBox::Cancel,
                this
            );
            messageBox.setDefaultButton(QMessageBox::Cancel);
            //: Dialog's confirmation button
            messageBox.button(QMessageBox::Ok)->setText(qApp->translate("tremotesf", "Overwrite"));
            if (messageBox.exec() != QMessageBox::Ok) {
                return;
            }
            mountedDirectories = found->mountedDirectories;
        }
        Servers::instance()->setServer(
            {},
            name,
            mEditWidget->connectionConfiguration(),
            std::move(mountedDirectories)
        );
        if (Servers::instance()->currentServerName().isEmpty()) {
            Servers::instance()->setCurrentServer(name);
        }
        QDialog::accept();
    }
}

#include "servereditdialog.moc"
