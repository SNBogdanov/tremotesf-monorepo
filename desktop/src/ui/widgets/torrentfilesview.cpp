// SPDX-FileCopyrightText: 2015-2025 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "torrentfilesview.h"

#include <algorithm>

#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QEvent>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QTimer>

#include "rpc/mounteddirectoriesutils.h"
#include "rpc/serversettings.h"

#include "basetreeview.h"
#include "desktoputils.h"
#include "filemanagerlauncher.h"
#include "settings.h"
#include "rpc/rpc.h"
#include "ui/itemmodels/torrentfilesmodelentry.h"
#include "ui/itemmodels/torrentfilesproxymodel.h"
#include "ui/screens/addtorrent/localtorrentfilesmodel.h"
#include "ui/screens/torrentproperties/torrentfilesmodel.h"
#include "ui/scripts/scriptsmenu.h"

#include "progressbardelegate.h"
#include "textinputdialog.h"
#include "tooltipwhenelideddelegate.h"

using namespace Qt::StringLiterals;

namespace tremotesf {
    namespace {
        /// Selects the file name without its extension when editing starts, so that the extension
        /// is kept when text is pasted from the clipboard.
        class TorrentFilesViewDelegate final : public TooltipWhenElidedDelegate {
        public:
            explicit TorrentFilesViewDelegate(TorrentFilesProxyModel* proxyModel, QObject* parent)
                : TooltipWhenElidedDelegate(parent), mProxyModel(proxyModel) {}

            QWidget* createEditor(
                QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index
            ) const override {
                auto* const editor = TooltipWhenElidedDelegate::createEditor(parent, option, index);
                auto* const lineEdit = qobject_cast<QLineEdit*>(editor);
                if (!lineEdit) {
                    return editor;
                }

                int selectionLength = lineEdit->text().size();
                const auto* const entry = static_cast<const TorrentFilesModelEntry*>(
                    mProxyModel->mapToSource(index).internalPointer()
                );
                if (entry && !entry->isDirectory()) {
                    const auto dotIndex = lineEdit->text().lastIndexOf(u'.');
                    if (dotIndex > 0) {
                        selectionLength = dotIndex;
                    }
                }
                if (selectionLength > 0) {
                    QTimer::singleShot(0, lineEdit, [lineEdit, selectionLength] {
                        lineEdit->setSelection(0, selectionLength);
                    });
                }
                return editor;
            }

        private:
            TorrentFilesProxyModel* mProxyModel;
        };
    }

    TorrentFilesView::TorrentFilesView(LocalTorrentFilesModel* model, Rpc* rpc, QWidget* parent)
        : QTreeView(parent),
          mLocalFile(true),
          mModel(model),
          mProxyModel(new TorrentFilesProxyModel(
              mModel, LocalTorrentFilesModel::SortRole, model->columnNumber(BaseTorrentFilesModel::Column::Name), this
          )),
          mRpc(rpc) {
        init();
        setItemDelegate(new TorrentFilesViewDelegate(mProxyModel, this));
        if (!header()->restoreState(Settings::instance()->get_localTorrentFilesViewHeaderState())) {
            sortByColumn(model->columnNumber(BaseTorrentFilesModel::Column::Name), Qt::AscendingOrder);
        }
    }

    TorrentFilesView::TorrentFilesView(TorrentFilesModel* model, Rpc* rpc, QWidget* parent)
        : QTreeView(parent),
          mLocalFile(false),
          mModel(model),
          mProxyModel(new TorrentFilesProxyModel(
              mModel, TorrentFilesModel::SortRole, model->columnNumber(BaseTorrentFilesModel::Column::Name), this
          )),
          mRpc(rpc) {
        init();
        setItemDelegate(new TorrentFilesViewDelegate(mProxyModel, this));
        setItemDelegateForColumn(
            model->columnNumber(BaseTorrentFilesModel::Column::ProgressBar),
            new ProgressBarDelegate(TorrentFilesModel::SortRole, this)
        );
        if (!header()->restoreState(Settings::instance()->get_torrentFilesViewHeaderState())) {
            sortByColumn(model->columnNumber(BaseTorrentFilesModel::Column::Name), Qt::AscendingOrder);
        }

        QObject::connect(this, &TorrentFilesView::activated, this, [=, this](const auto& index) {
            const QModelIndex sourceIndex(mProxyModel->mapToSource(index));
            auto entry = static_cast<const TorrentFilesModelEntry*>(mProxyModel->mapToSource(index).internalPointer());
            if (!entry->isDirectory()
                && isServerLocalOrTorrentIsMounted(mRpc, static_cast<const TorrentFilesModel*>(mModel)->torrent())
                && entry->wantedState() != TorrentFilesModelEntry::WantedState::Unwanted) {
                desktoputils::openFile(
                    static_cast<const TorrentFilesModel*>(mModel)->localFilePath(sourceIndex),
                    nativeParentWidget()
                );
            }
        });
    }

    void TorrentFilesView::showFileRenameDialog(
        const QString& fileName, QWidget* parent, const std::function<void(const QString&)>& onAccepted
    ) {
        auto dialog = new TextInputDialog(
            //: Dialog title
            qApp->translate("tremotesf", "Rename"),
            qApp->translate("tremotesf", "File name:"),
            fileName,
            //: Dialog confirmation button
            qApp->translate("tremotesf", "Rename"),
            false,
            parent
        );
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(dialog, &QDialog::accepted, parent, [=] { onAccepted(dialog->text()); });
        dialog->show();
    }

    void TorrentFilesView::saveState() {
        if (mLocalFile) {
            Settings::instance()->set_localTorrentFilesViewHeaderState(header()->saveState());
        } else {
            Settings::instance()->set_torrentFilesViewHeaderState(header()->saveState());
        }
    }

    bool TorrentFilesView::event(QEvent* event) {
        switch (event->type()) {
        case QEvent::DevicePixelRatioChange:
        case QEvent::ScreenChangeInternal:
            updateFontSize();
            break;
        default:
            break;
        }
        return QTreeView::event(event);
    }

    void TorrentFilesView::updateFontSize() {
        setFont(desktoputils::scaledFont(mBaseFont, devicePixelRatioF(), Settings::instance()->get_enlargedIcons()));
        if (model()) {
            doItemsLayout();
        }
    }

    void TorrentFilesView::keyPressEvent(QKeyEvent* event) {
        if (event->key() == Qt::Key_F2 && (mLocalFile || mRpc->serverSettings()->data().canRenameFiles())) {
            const auto current = currentIndex();
            if (current.isValid()) {
                const auto nameIndex =
                    current.siblingAtColumn(mModel->columnNumber(BaseTorrentFilesModel::Column::Name));
                if (nameIndex.isValid()) {
                    edit(nameIndex);
                    event->accept();
                    return;
                }
            }
        }
        QTreeView::keyPressEvent(event);
    }

    TorrentFilesProxyModel* TorrentFilesView::proxyModel() const { return mProxyModel; }

    void TorrentFilesView::init() {
        mBaseFont = font();
        updateFontSize();
        QObject::connect(
            Settings::instance(),
            &Settings::enlargedIconsChanged,
            this,
            &TorrentFilesView::updateFontSize
        );
        setCommonTreeViewProperties(this, false);
        header()->setFirstSectionMovable(true);
        setContextMenuPolicy(Qt::CustomContextMenu);
        setModel(mProxyModel);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setEditTriggers(QAbstractItemView::EditKeyPressed);

        QObject::connect(mModel, &BaseTorrentFilesModel::modelReset, this, &TorrentFilesView::onModelReset);
        QObject::connect(this, &TorrentFilesView::customContextMenuRequested, this, &TorrentFilesView::showContextMenu);
        QObject::connect(
            selectionModel(),
            &QItemSelectionModel::selectionChanged,
            this,
            &TorrentFilesView::updateSelectedFilesSize
        );
        // The size shown for a selected directory depends on the active filters, and hiding rows
        // can change the selection, so recompute the total when the proxy model changes.
        QObject::connect(
            mProxyModel,
            &QAbstractItemModel::dataChanged,
            this,
            &TorrentFilesView::updateSelectedFilesSize
        );
        QObject::connect(
            mProxyModel,
            &QAbstractItemModel::layoutChanged,
            this,
            &TorrentFilesView::updateSelectedFilesSize
        );
        QObject::connect(
            mProxyModel,
            &QAbstractItemModel::rowsInserted,
            this,
            &TorrentFilesView::updateSelectedFilesSize
        );
        QObject::connect(
            mProxyModel,
            &QAbstractItemModel::rowsRemoved,
            this,
            &TorrentFilesView::updateSelectedFilesSize
        );
        QObject::connect(
            mProxyModel,
            &QAbstractItemModel::modelReset,
            this,
            &TorrentFilesView::updateSelectedFilesSize
        );

        onModelReset();
    }

    void TorrentFilesView::onModelReset() {
        if (mModel->rowCount() > 0) {
            if (mModel->rowCount(mModel->index(0, 0)) == 0) {
                setRootIsDecorated(false);
            } else {
                setRootIsDecorated(true);
                expand(mProxyModel->index(0, 0));
            }
        }
        emit selectedFilesSizeChanged(std::nullopt);
    }

    void TorrentFilesView::updateSelectedFilesSize() {
        const auto selectedRows = selectionModel()->selectedRows();
        if (selectedRows.isEmpty()) {
            emit selectedFilesSizeChanged(std::nullopt);
            return;
        }
        // Ask the model for the displayed size: it takes the files hidden by the active filter into
        // account for directories.
        const int sizeColumn = mModel->columnNumber(BaseTorrentFilesModel::Column::Size);
        qint64 size = 0;
        for (const auto& index : selectedRows) {
            size += index.siblingAtColumn(sizeColumn).data(BaseTorrentFilesModel::SortRole).toLongLong();
        }
        emit selectedFilesSizeChanged(size);
    }

    void TorrentFilesView::showContextMenu(QPoint pos) {
        QMenu contextMenu;
        if (indexAt(pos).isValid()) {
            showFileActionsMenu(contextMenu);
            contextMenu.addSeparator();
        }
        contextMenu.addAction(qApp->translate("tremotesf", "Expand All"), this, &QTreeView::expandAll);
        contextMenu.addAction(qApp->translate("tremotesf", "Collapse All"), this, &QTreeView::collapseAll);
        contextMenu.exec(viewport()->mapToGlobal(pos));
    }

    void TorrentFilesView::showFileActionsMenu(QMenu& contextMenu) {
        const QModelIndexList sourceIndexes(mProxyModel->sourceIndexes(selectionModel()->selectedRows()));

        if (!mLocalFile) {
            bool show = true;
            for (const QModelIndex& index : sourceIndexes) {
                if (static_cast<const TorrentFilesModelEntry*>(index.internalPointer())->wantedState()
                    == TorrentFilesModelEntry::WantedState::Unwanted) {
                    show = false;
                    break;
                }
            }
            if (show) {
                const bool localOrMounted =
                    isServerLocalOrTorrentIsMounted(mRpc, static_cast<const TorrentFilesModel*>(mModel)->torrent());
                QAction* openAction = contextMenu.addAction(
                    QIcon::fromTheme("document-open"_L1),
                    //: Context menu item
                    qApp->translate("tremotesf", "&Open")
                );
                openAction->setEnabled(localOrMounted);
                QObject::connect(openAction, &QAction::triggered, this, [sourceIndexes, this] {
                    for (const QModelIndex& index : sourceIndexes) {
                        desktoputils::openFile(
                            static_cast<const TorrentFilesModel*>(mModel)->localFilePath(index),
                            nativeParentWidget()
                        );
                    }
                });

                QAction* openDownloadDirectoryAction = contextMenu.addAction(
                    QIcon::fromTheme("go-jump"_L1),
                    //: Context menu item
                    qApp->translate("tremotesf", "Open &Download Directory")
                );
                openDownloadDirectoryAction->setEnabled(localOrMounted);
                QObject::connect(openDownloadDirectoryAction, &QAction::triggered, this, [sourceIndexes, this] {
                    std::vector<QString> files{};
                    files.reserve(static_cast<size_t>(sourceIndexes.size()));
                    for (const QModelIndex& index : sourceIndexes) {
                        files.push_back(static_cast<const TorrentFilesModel*>(mModel)->localFilePath(index));
                    }
                    launchFileManagerAndSelectFiles(files, nativeParentWidget());
                });
            }
        }

        contextMenu.addSeparator();

        QAction* downloadAction = contextMenu.addAction(
            QIcon::fromTheme("download"_L1),
            //: Context menu item to select file for downloading
            qApp->translate("tremotesf", "&Download")
        );
        QObject::connect(downloadAction, &QAction::triggered, this, [=, this] {
            mModel->setFilesWanted(sourceIndexes, true);
        });

        QAction* notDownloadAction = contextMenu.addAction(
            QIcon::fromTheme("dialog-cancel"_L1),
            //: Context menu item to unselect file for downloading
            qApp->translate("tremotesf", "&Not Download")
        );
        QObject::connect(notDownloadAction, &QAction::triggered, this, [=, this] {
            mModel->setFilesWanted(sourceIndexes, false);
        });

        contextMenu.addSeparator();

        QMenu* priorityMenu = contextMenu.addMenu(qApp->translate("tremotesf", "&Priority"));
        // The group must outlive showFileActionsMenu(): the menu is executed after this function
        // returns, so a stack-allocated group would destroy its actions before the menu is shown.
        auto* const priorityGroup = new QActionGroup(priorityMenu);
        priorityGroup->setExclusive(true);

        //: File loading priority
        QAction* highPriorityAction = priorityGroup->addAction(qApp->translate("tremotesf", "&High"));
        highPriorityAction->setIcon(desktoputils::priorityIcon(desktoputils::Priority::High));
        highPriorityAction->setCheckable(true);
        QObject::connect(highPriorityAction, &QAction::triggered, this, [=, this](bool checked) {
            if (checked) {
                mModel->setFilesPriority(sourceIndexes, TorrentFilesModelEntry::Priority::High);
            }
        });

        //: File loading priority
        QAction* normalPriorityAction = priorityGroup->addAction(qApp->translate("tremotesf", "&Normal"));
        normalPriorityAction->setIcon(desktoputils::priorityIcon(desktoputils::Priority::Normal));
        normalPriorityAction->setCheckable(true);
        QObject::connect(normalPriorityAction, &QAction::triggered, this, [=, this](bool checked) {
            if (checked) {
                mModel->setFilesPriority(sourceIndexes, TorrentFilesModelEntry::Priority::Normal);
            }
        });

        //: File loading priority
        QAction* lowPriorityAction = priorityGroup->addAction(qApp->translate("tremotesf", "&Low"));
        lowPriorityAction->setIcon(desktoputils::priorityIcon(desktoputils::Priority::Low));
        lowPriorityAction->setCheckable(true);
        QObject::connect(lowPriorityAction, &QAction::triggered, this, [=, this](bool checked) {
            if (checked) {
                mModel->setFilesPriority(sourceIndexes, TorrentFilesModelEntry::Priority::Low);
            }
        });

        //: File loading priority
        QAction* mixedPriorityAction = priorityGroup->addAction(qApp->translate("tremotesf", "Mixed"));
        mixedPriorityAction->setCheckable(true);
        mixedPriorityAction->setVisible(false);

        priorityMenu->addActions(priorityGroup->actions());

        if (sourceIndexes.size() == 1) {
            auto entry = static_cast<const TorrentFilesModelEntry*>(sourceIndexes.first().internalPointer());
            if (entry->wantedState() == TorrentFilesModelEntry::WantedState::Wanted) {
                downloadAction->setEnabled(false);
            } else if (entry->wantedState() == TorrentFilesModelEntry::WantedState::Unwanted) {
                notDownloadAction->setEnabled(false);
            }
        }

        if (!sourceIndexes.isEmpty()) {
            auto priority =
                static_cast<const TorrentFilesModelEntry*>(sourceIndexes.first().internalPointer())->priority();
            for (const QModelIndex& index : sourceIndexes) {
                if (static_cast<const TorrentFilesModelEntry*>(index.internalPointer())->priority() != priority) {
                    priority = TorrentFilesModelEntry::Priority::Mixed;
                    break;
                }
            }
            switch (priority) {
            case TorrentFilesModelEntry::Priority::Low:
                lowPriorityAction->setChecked(true);
                break;
            case TorrentFilesModelEntry::Priority::Normal:
                normalPriorityAction->setChecked(true);
                break;
            case TorrentFilesModelEntry::Priority::High:
                highPriorityAction->setChecked(true);
                break;
            case TorrentFilesModelEntry::Priority::Mixed:
                mixedPriorityAction->setVisible(true);
                mixedPriorityAction->setChecked(true);
            }
        }

        if (mRpc->serverSettings()->data().canRenameFiles()) {
            contextMenu.addSeparator();
            QAction* renameAction = contextMenu.addAction(
                QIcon::fromTheme("edit-rename"_L1),
                //: Context menu item
                qApp->translate("tremotesf", "&Rename")
            );
            renameAction->setEnabled(sourceIndexes.size() == 1);
            QObject::connect(renameAction, &QAction::triggered, this, [=, this] {
                const auto sourceIndex =
                    sourceIndexes.first().siblingAtColumn(mModel->columnNumber(BaseTorrentFilesModel::Column::Name));
                const auto proxyIndex = mProxyModel->mapFromSource(sourceIndex);
                setCurrentIndex(proxyIndex);
                edit(proxyIndex);
            });
        }

        if (!mLocalFile && mRpc->serverSettings()->data().hasScriptRunner()) {
            const auto* torrent = static_cast<const TorrentFilesModel*>(mModel)->torrent();
            if (torrent) {
                std::vector<int> fileIds{};
                for (const auto& index : sourceIndexes) {
                    static_cast<const TorrentFilesModelEntry*>(index.internalPointer())->getFileIds(fileIds);
                }
                std::ranges::sort(fileIds);
                fileIds.erase(std::ranges::unique(fileIds).begin(), fileIds.end());
                if (!fileIds.empty()) {
                    ScriptSelection selection{};
                    selection.files.reserve(static_cast<qsizetype>(fileIds.size()));
                    for (const int fileId : fileIds) {
                        selection.files.push_back({torrent->data().hashString, fileId});
                    }
                    contextMenu.addSeparator();
                    QMenu* scriptsMenu = contextMenu.addMenu(
                        QIcon::fromTheme("tremotesf-scripts"_L1),
                        qApp->translate("tremotesf", "Scripts")
                    );
                    scripts::populateScriptsMenu(
                        scriptsMenu,
                        mRpc,
                        ScriptContext::File,
                        selection,
                        nativeParentWidget() ? nativeParentWidget() : this
                    );
                }
            }
        }
    }
}
