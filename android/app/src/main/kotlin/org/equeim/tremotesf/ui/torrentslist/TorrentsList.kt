// SPDX-FileCopyrightText: 2017-2026 Alexey Rochev <equeim@gmail.com>
//
// SPDX-License-Identifier: GPL-3.0-or-later

package org.equeim.tremotesf.ui.torrentslist

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.foundation.layout.calculateStartPadding
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyItemScope
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Share
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ElevatedCard
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ProvideTextStyle
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.tooling.preview.PreviewParameter
import androidx.compose.ui.tooling.preview.datasource.CollectionPreviewParameterProvider
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.flow.emptyFlow
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.flow.first
import org.equeim.tremotesf.R
import org.equeim.tremotesf.rpc.GlobalRpcClient
import org.equeim.tremotesf.rpc.normalizePath
import org.equeim.tremotesf.rpc.requests.FileSize
import org.equeim.tremotesf.rpc.requests.ScriptRunResponseArguments
import org.equeim.tremotesf.rpc.requests.ScriptSelection
import org.equeim.tremotesf.rpc.requests.Torrent
import org.equeim.tremotesf.rpc.requests.TorrentStatus
import org.equeim.tremotesf.rpc.requests.TransferRate
import org.equeim.tremotesf.rpc.toNativeSeparators
import org.equeim.tremotesf.ui.scripts.ScriptJobDialog
import org.equeim.tremotesf.ui.scripts.ScriptsBottomSheet
import org.equeim.tremotesf.ui.ArrowDownward
import org.equeim.tremotesf.ui.ArrowUpward
import org.equeim.tremotesf.ui.ComponentPreview
import org.equeim.tremotesf.ui.Dimens
import org.equeim.tremotesf.ui.HourglassEmpty
import org.equeim.tremotesf.ui.Pause
import org.equeim.tremotesf.ui.TorrentRenameDialog
import org.equeim.tremotesf.ui.TorrentsRemoveDialog
import org.equeim.tremotesf.ui.components.TremotesfIconButtonWithTooltip
import org.equeim.tremotesf.ui.components.TremotesfIconButtonWithTooltipAndMenu
import org.equeim.tremotesf.ui.components.TremotesfLazyColumnScrollBar
import org.equeim.tremotesf.ui.components.TremotesfMultiSelectionPanel
import org.equeim.tremotesf.ui.components.TremotesfMultiSelectionState
import org.equeim.tremotesf.ui.components.TremotesfPlaceholderText
import org.equeim.tremotesf.ui.components.rememberTremotesfMultiSelectionState
import org.equeim.tremotesf.ui.components.selectableBackground
import org.equeim.tremotesf.ui.components.tremotesfMultiSelectionClickable
import org.equeim.tremotesf.ui.utils.FileSizeFormatter
import org.equeim.tremotesf.ui.utils.Utils
import org.equeim.tremotesf.ui.utils.formatTorrentEta
import org.equeim.tremotesf.ui.utils.formatTorrentProgress
import org.equeim.tremotesf.ui.utils.rememberFileSizeFormatter
import org.equeim.tremotesf.ui.utils.rememberNumberFormat
import java.text.DecimalFormat
import java.text.NumberFormat
import java.time.LocalDate
import java.time.ZoneOffset
import kotlin.time.Duration.Companion.minutes

@Composable
fun TorrentsList(
    innerPadding: PaddingValues,
    torrents: List<Torrent>,
    compactView: Boolean,
    multilineName: Boolean,
    toolbarClicked: Flow<Unit>,
    labelsEnabled: State<Boolean>,
    sortAndFilterSettings: State<TorrentsListScreenViewModel.SortAndFilterSettings?>,
    torrentsOperations: TorrentsOperations,
    navigateToTorrentPropertiesScreen: (torrentHashString: String) -> Unit,
    navigateToSetLocationDialog: (torrentHashStrings: List<String>, location: String) -> Unit,
    navigateToLabelsEditDialog: (torrentHashStrings: List<String>, enabledLabels: List<String>) -> Unit
) {
    val listState = rememberLazyListState()
    LaunchedEffect(toolbarClicked, listState) {
        toolbarClicked.collect { listState.scrollToItem(0) }
    }
    LaunchedEffect(sortAndFilterSettings, listState) {
        val sortAndFilterSettings = snapshotFlow { sortAndFilterSettings.value }.filterNotNull().first()
        combine(sortAndFilterSettings.sortMode, sortAndFilterSettings.sortOrder, ::Pair)
            .drop(1)
            .collect {
                listState.scrollToItem(0)
            }
    }

    val selectionState = rememberTremotesfMultiSelectionState(torrents, Torrent::id)

    var runningScriptName by remember { mutableStateOf("") }
    var runningScriptJob by remember { mutableStateOf<ScriptRunResponseArguments?>(null) }

    val fileSizeFormatter = rememberFileSizeFormatter()
    val progressFormatter = rememberNumberFormat { DecimalFormat("0.#") }
    val ratioFormatter = rememberNumberFormat { DecimalFormat("0.00") }

    val layoutDirection = LocalLayoutDirection.current
    val listPadding = PaddingValues(
        start = innerPadding.calculateStartPadding(layoutDirection),
        top = innerPadding.calculateTopPadding(),
        end = innerPadding.calculateEndPadding(layoutDirection),
        // Account for selection panel
        bottom = innerPadding.calculateBottomPadding() + Dimens.PaddingForSelectionPanel
    )

    Box {
        LazyColumn(
            state = listState,
            modifier = Modifier.fillMaxSize(),
            contentPadding = listPadding
        ) {
            items(
                items = torrents,
                // Do not pass item keys: with keys, LazyColumn keeps the previously visible torrent
                // pinned to the top when the list is re-sorted (e.g. by dynamic download speed), which
                // scrolls the viewport away from the actually first item. Without keys the scroll
                // position is anchored to the numeric index/offset, so the top always shows the
                // torrent that is first in the current sorted order.
                contentType = { if (compactView) ContentType.Compact else ContentType.Card }
            ) { torrent ->
                if (compactView) {
                    TorrentCompactListItem(
                        torrent = torrent,
                        multilineName = multilineName,
                        fileSizeFormatter = fileSizeFormatter,
                        progressFormatter = progressFormatter,
                        selectionState = selectionState,
                        onClick = { navigateToTorrentPropertiesScreen(torrent.hashString) }
                    )
                } else {
                    TorrentCard(
                        torrent = torrent,
                        multilineName = multilineName,
                        fileSizeFormatter = fileSizeFormatter,
                        progressFormatter = progressFormatter,
                        ratioFormatter = ratioFormatter,
                        selectionState = selectionState,
                        onClick = { navigateToTorrentPropertiesScreen(torrent.hashString) }
                    )
                }
            }
        }

        if (torrents.isEmpty()) {
            TremotesfPlaceholderText(
                text = stringResource(R.string.no_torrents),
                modifier = Modifier
                    .align(Alignment.Center)
                    .padding(innerPadding)
                    .padding(Dimens.screenContentPadding())
            )
        }

        TremotesfLazyColumnScrollBar(listState, Modifier.padding(innerPadding))

        SelectionPanel(
            selectionState = selectionState,
            innerPadding = innerPadding,
            labelsEnabled = labelsEnabled,
            torrents = rememberUpdatedState(torrents),
            torrentsOperations = torrentsOperations,
            navigateToSetLocationDialog = navigateToSetLocationDialog,
            navigateToLabelsEditDialog = navigateToLabelsEditDialog,
            onScriptStarted = { scriptName, job ->
                runningScriptName = scriptName
                runningScriptJob = job
            }
        )

        runningScriptJob?.let { job ->
            ScriptJobDialog(
                scriptName = runningScriptName,
                job = job,
                onDismiss = { runningScriptJob = null }
            )
        }
    }
}

private enum class ContentType {
    Card,
    Compact
}

private val DownloadSpeedColor = Color(0xFF4CAF50)
private val UploadSpeedColor = Color(0xFFF44336)

@Composable
private fun LazyItemScope.TorrentCard(
    torrent: Torrent,
    multilineName: Boolean,
    fileSizeFormatter: FileSizeFormatter,
    progressFormatter: NumberFormat,
    ratioFormatter: NumberFormat,
    selectionState: TremotesfMultiSelectionState<Torrent, Int>,
    onClick: () -> Unit
) {
    // Prefer the size of the wanted files: sizeWhenDone includes bytes that were already
    // downloaded for files that the user has unselected.
    val totalSize = torrent.wantedSize ?: torrent.sizeWhenDone
    val sourceCompletedSize = torrent.wantedValidSize ?: torrent.completedSize
    val completedSize = if (sourceCompletedSize.bytes > totalSize.bytes) totalSize else sourceCompletedSize

    ElevatedCard(
        colors = CardDefaults.elevatedCardColors(
            containerColor = selectableBackground(selectionState.isSelected(torrent.id))
        ),
        elevation = CardDefaults.elevatedCardElevation(defaultElevation = 2.dp),
        modifier = Modifier
            .padding(horizontal = Dimens.screenContentPaddingHorizontal())
            .padding(top = Dimens.SpacingSmall)
            .animateItem()
            .clip(CardDefaults.elevatedShape)
            .tremotesfMultiSelectionClickable(selectionState, torrent.id, onClick)
    ) {
        Row(
            modifier = Modifier
                .padding(Dimens.SpacingBig)
                .fillMaxWidth(),
            verticalAlignment = Alignment.Top
        ) {
            Box(
                modifier = Modifier.size(40.dp),
                contentAlignment = Alignment.Center
            ) {
                if (selectionState.isSelected(torrent.id)) {
                    Icon(
                        imageVector = Icons.Filled.CheckCircle,
                        contentDescription = stringResource(R.string.selected),
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(28.dp)
                    )
                } else {
                    StatusIcon(torrent.status, Modifier.size(32.dp))
                }
            }

            Column(
                modifier = Modifier
                    .weight(1.0f)
                    .padding(start = Dimens.SpacingSmall)
            ) {
                Text(
                    text = torrent.name,
                    maxLines = if (multilineName) 2 else 1,
                    overflow = TextOverflow.Ellipsis
                )
                ProvideTextStyle(
                    MaterialTheme.typography.bodyMedium.copy(color = MaterialTheme.colorScheme.onSurfaceVariant)
                ) {
                    TorrentInfoRow(
                        leftText = stringResource(
                            R.string.size_of_size,
                            fileSizeFormatter.formatFileSize(completedSize),
                            fileSizeFormatter.formatFileSize(totalSize)
                        ),
                        speed = torrent.downloadSpeed,
                        speedIcon = Icons.Filled.ArrowDownward,
                        speedIconColor = DownloadSpeedColor,
                        fileSizeFormatter = fileSizeFormatter,
                        modifier = Modifier.padding(top = Dimens.SpacingSmall)
                    )
                    TorrentInfoRow(
                        leftText = stringResource(
                            R.string.uploaded_with_ratio,
                            fileSizeFormatter.formatFileSize(torrent.totalUploaded),
                            stringResource(R.string.ratio),
                            ratioFormatter.format(torrent.ratio)
                        ),
                        speed = torrent.uploadSpeed,
                        speedIcon = Icons.Filled.ArrowUpward,
                        speedIconColor = UploadSpeedColor,
                        fileSizeFormatter = fileSizeFormatter,
                        modifier = Modifier.padding(top = 2.dp)
                    )
                    LinearProgressIndicator(
                        progress = { torrent.progress.toFloat() },
                        modifier = Modifier
                            .padding(top = Dimens.SpacingSmall)
                            .fillMaxWidth(),
                        gapSize = 0.dp,
                        drawStopIndicator = {}
                    )
                    Row(
                        modifier = Modifier
                            .padding(top = Dimens.SpacingSmall)
                            .fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Text(
                            text = stringResource(
                                R.string.progress_string,
                                formatTorrentProgress(torrent.progress, progressFormatter)
                            ),
                            maxLines = 1,
                            style = LocalTextStyle.current.copy(fontFeatureSettings = "tnum")
                        )
                        Text(
                            text = if (torrent.status == TorrentStatus.Downloading
                                || torrent.status == TorrentStatus.Seeding
                            ) {
                                if (torrent.eta?.isPositive() == true) {
                                    formatTorrentEta(torrent.eta)
                                } else {
                                    stringResource(R.string.eta_unknown)
                                }
                            } else {
                                torrent.getStatusString(progressFormatter)
                            },
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            textAlign = TextAlign.End,
                            style = LocalTextStyle.current.copy(fontFeatureSettings = "tnum")
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun TorrentInfoRow(
    leftText: String,
    speed: TransferRate,
    speedIcon: ImageVector,
    speedIconColor: Color,
    fileSizeFormatter: FileSizeFormatter,
    modifier: Modifier = Modifier
) {
    Row(
        modifier = modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = leftText,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1.0f)
        )
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
            modifier = Modifier.padding(start = Dimens.SpacingSmall)
        ) {
            Text(
                text = fileSizeFormatter.formatTransferRate(speed),
                maxLines = 1,
                textAlign = TextAlign.End,
                modifier = Modifier.width(96.dp),
                style = LocalTextStyle.current.copy(fontFeatureSettings = "tnum")
            )
            Icon(
                imageVector = speedIcon,
                contentDescription = null,
                tint = speedIconColor,
                modifier = Modifier.size(18.dp)
            )
        }
    }
}

@Composable
private fun LazyItemScope.TorrentCompactListItem(
    torrent: Torrent,
    multilineName: Boolean,
    fileSizeFormatter: FileSizeFormatter,
    progressFormatter: NumberFormat,
    selectionState: TremotesfMultiSelectionState<Torrent, Int>,
    onClick: () -> Unit
) {
    Column {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = 48.dp)
                .animateItem()
                .background(selectableBackground(selectionState.isSelected(torrent.id)))
                .tremotesfMultiSelectionClickable(selectionState, torrent.id, onClick)
                .padding(horizontal = Dimens.screenContentPaddingHorizontal(), vertical = Dimens.SpacingSmall),
            horizontalArrangement = Arrangement.spacedBy(4.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            if (selectionState.isSelected(torrent.id)) {
                Icon(
                    imageVector = Icons.Filled.CheckCircle,
                    contentDescription = stringResource(R.string.selected),
                    tint = MaterialTheme.colorScheme.primary
                )
            } else {
                StatusIcon(torrent.status)
            }
            Text(
                text = torrent.name,
                maxLines = if (multilineName) Int.MAX_VALUE else 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1.0f)
            )
            ProvideTextStyle(
                MaterialTheme.typography.bodyMedium.copy(color = MaterialTheme.colorScheme.onSurfaceVariant)
            ) {
                if (torrent.downloadSpeed.bytesPerSecond != 0L) {
                    Text(
                        stringResource(
                            R.string.download_speed_string,
                            fileSizeFormatter.formatTransferRate(torrent.downloadSpeed),
                        )
                    )
                }
                if (torrent.uploadSpeed.bytesPerSecond != 0L) {
                    Text(
                        stringResource(
                            R.string.upload_speed_string,
                            fileSizeFormatter.formatTransferRate(torrent.uploadSpeed)
                        )
                    )
                }
                Text(
                    stringResource(
                        if (torrent.downloadSpeed.bytesPerSecond != 0L || torrent.uploadSpeed.bytesPerSecond != 0L) {
                            R.string.progress_string_with_dot
                        } else {
                            R.string.progress_string
                        },
                        formatTorrentProgress(torrent.progress, progressFormatter)
                    )
                )
            }
        }
        HorizontalDivider()
    }
}

@Composable
private fun StatusIcon(status: TorrentStatus, modifier: Modifier = Modifier) {
    Icon(
        imageVector = when (status) {
            TorrentStatus.Paused,
            TorrentStatus.PausedDueToSpace -> Icons.Filled.Pause
            TorrentStatus.WaitingForSpaceToMove -> Icons.Filled.HourglassEmpty
            TorrentStatus.RunningScript -> Icons.Filled.Refresh
            TorrentStatus.Moving -> Icons.Filled.Share

            TorrentStatus.Downloading,
            TorrentStatus.QueuedForDownloading -> Icons.Filled.ArrowDownward

            TorrentStatus.Seeding,
            TorrentStatus.QueuedForSeeding -> Icons.Filled.ArrowUpward

            TorrentStatus.QueuedForChecking,
            TorrentStatus.Checking -> Icons.Filled.Refresh
        },
        contentDescription = stringResource(R.string.status),
        modifier = modifier
    )
}

@Composable
private fun Torrent.getStatusString(progressFormatter: NumberFormat): String {
    return when (status) {
        TorrentStatus.Paused -> if (error != null) {
            stringResource(R.string.torrent_paused_with_error, errorString)
        } else {
            stringResource(R.string.torrent_paused)
        }

        TorrentStatus.PausedDueToSpace -> stringResource(R.string.torrent_paused_due_to_space)

        TorrentStatus.WaitingForSpaceToMove -> stringResource(R.string.torrent_waiting_for_space_to_move)

        TorrentStatus.RunningScript -> stringResource(R.string.torrent_running_script)

        TorrentStatus.Moving -> stringResource(R.string.torrent_moving)

        TorrentStatus.Downloading -> if (isDownloadingStalled) {
            if (error != null) {
                stringResource(R.string.torrent_downloading_stalled_with_error, errorString)
            } else {
                stringResource(R.string.torrent_downloading_stalled)
            }
        } else {
            val peers = this.peersSendingToUsCount + this.webSeedersSendingToUsCount
            if (error != null) {
                pluralStringResource(
                    R.plurals.torrent_downloading_with_error,
                    peers,
                    peers,
                    errorString
                )
            } else {
                pluralStringResource(
                    R.plurals.torrent_downloading,
                    peers,
                    peers
                )
            }
        }

        TorrentStatus.Seeding -> if (isSeedingStalled) {
            if (error != null) {
                stringResource(R.string.torrent_seeding_stalled_with_error, errorString)
            } else {
                stringResource(R.string.torrent_seeding_stalled)
            }
        } else {
            if (error != null) {
                pluralStringResource(
                    R.plurals.torrent_seeding_with_error,
                    peersGettingFromUsCount,
                    peersGettingFromUsCount,
                    errorString
                )
            } else {
                pluralStringResource(
                    R.plurals.torrent_seeding,
                    peersGettingFromUsCount,
                    peersGettingFromUsCount
                )
            }
        }

        TorrentStatus.QueuedForDownloading,
        TorrentStatus.QueuedForSeeding,
            -> if (error != null) {
            stringResource(R.string.torrent_queued_with_error, errorString)
        } else {
            stringResource(R.string.torrent_queued)
        }

        TorrentStatus.Checking -> if (error != null) {
            stringResource(
                R.string.torrent_checking_with_error,
                formatTorrentProgress(recheckProgress, progressFormatter),
                errorString
            )
        } else {
            stringResource(
                R.string.torrent_checking,
                formatTorrentProgress(recheckProgress, progressFormatter)
            )
        }

        TorrentStatus.QueuedForChecking -> if (error != null) {
            stringResource(R.string.torrent_queued_for_checking_with_error, errorString)
        } else {
            stringResource(R.string.torrent_queued_for_checking)
        }
    }
}

@Composable
private fun BoxScope.SelectionPanel(
    selectionState: TremotesfMultiSelectionState<Torrent, Int>,
    innerPadding: PaddingValues,
    labelsEnabled: State<Boolean>,
    torrents: State<List<Torrent>>,
    torrentsOperations: TorrentsOperations,
    navigateToSetLocationDialog: (torrentHashStrings: List<String>, location: String) -> Unit,
    navigateToLabelsEditDialog: (torrentHashStrings: List<String>, enabledLabels: List<String>) -> Unit,
    onScriptStarted: (scriptName: String, job: ScriptRunResponseArguments) -> Unit
) {
    TremotesfMultiSelectionPanel(
        state = selectionState,
        selectedItemsString = R.plurals.torrents_selected,
        modifier = Modifier
            .align(Alignment.BottomCenter)
            .padding(innerPadding)
            // Have to handle navigation bar inset manually due to presence of bottomBar in the Scaffold
            // https://issuetracker.google.com/issues/428740551
            .navigationBarsPadding()
    ) {
        val singleSelectedTorrent: Torrent? by remember {
            derivedStateOf {
                if (selectionState.selectedCount != 1) {
                    null
                } else {
                    selectionState.selectedKeys.firstOrNull()?.let { id -> torrents.value.find { it.id == id } }
                }
            }
        }
        val enableStart: Boolean by remember {
            derivedStateOf {
                selectionState.selectedCount > 1 || singleSelectedTorrent?.status == TorrentStatus.Paused
            }
        }
        // "Start now" also applies to a queued torrent: that is what takes it out of the queue.
        val enableStartNow: Boolean by remember {
            derivedStateOf {
                val status = singleSelectedTorrent?.status
                selectionState.selectedCount > 1
                        || status == TorrentStatus.Paused
                        || status == TorrentStatus.QueuedForDownloading
                        || status == TorrentStatus.QueuedForSeeding
            }
        }
        val enablePause: Boolean by remember {
            derivedStateOf {
                selectionState.selectedCount > 1 ||
                        selectionState.selectedKeys
                            .firstOrNull()
                            ?.let { id -> torrents.value.find { it.id == id } }
                            ?.status != TorrentStatus.Paused
            }
        }
        TremotesfIconButtonWithTooltip(icon = Icons.Filled.PlayArrow, textId = R.string.start, enabled = enableStart) {
            torrentsOperations.start(selectionState.selectedKeys)
        }
        TremotesfIconButtonWithTooltip(icon = Icons.Filled.Pause, textId = R.string.pause, enabled = enablePause) {
            torrentsOperations.stop(selectionState.selectedKeys)
        }

        val context = LocalContext.current
        TremotesfIconButtonWithTooltip(Icons.Filled.Share, R.string.share) {
            Utils.shareTorrents(
                magnetLinks = torrents.value.mapNotNull { if (selectionState.isSelected(it.id)) it.magnetLink else null },
                context = context
            )
        }

        var showRenameDialogForHashStringAndName: Pair<String, String>? by rememberSaveable { mutableStateOf(null) }
        var showRemoveDialogForHashStrings: List<String>? by rememberSaveable { mutableStateOf(null) }
        var showScripts by rememberSaveable { mutableStateOf(false) }

        TremotesfIconButtonWithTooltipAndMenu(Icons.Filled.MoreVert, R.string.more_options) {
            DropdownMenuItem(
                text = { Text(stringResource(R.string.start_now)) },
                enabled = enableStartNow,
                onClick = {
                    torrentsOperations.startNow(selectionState.selectedKeys)
                    dismiss()
                }
            )
            DropdownMenuItem(
                text = { Text(stringResource(R.string.check_local_data)) },
                onClick = {
                    torrentsOperations.verify(selectionState.selectedKeys)
                    dismiss()
                }
            )
            DropdownMenuItem(
                text = { Text(stringResource(R.string.reannounce)) },
                onClick = {
                    torrentsOperations.reannounce(selectionState.selectedKeys)
                    dismiss()
                }
            )
            DropdownMenuItem(
                text = { Text(stringResource(R.string.set_location)) },
                onClick = {
                    getSelectedTorrentsHashStringsAndFirstTorrent(
                        torrents.value,
                        selectionState
                    )?.let { (hashStrings, firstTorrent) ->
                        navigateToSetLocationDialog(hashStrings, firstTorrent.downloadDirectory.toNativeSeparators())
                    }
                    dismiss()
                }
            )
            val enableRename: Boolean by remember { derivedStateOf { selectionState.selectedCount == 1 } }
            DropdownMenuItem(
                text = { Text(stringResource(R.string.rename)) },
                enabled = enableRename,
                onClick = {
                    selectionState.selectedKeys.firstOrNull()?.let { id -> torrents.value.find { it.id == id } }?.let {
                        showRenameDialogForHashStringAndName = it.hashString to it.name
                    }
                    dismiss()
                }
            )
            if (labelsEnabled.value) {
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.edit_labels)) },
                    onClick = {
                        var enabledLabels: List<String>? = null
                        val hashStrings = torrents.value.mapNotNull {
                            if (selectionState.selectedKeys.contains(it.id)) {
                                if (enabledLabels == null) {
                                    enabledLabels = it.labels
                                } else if (enabledLabels.isNotEmpty() && it.labels != enabledLabels) {
                                    enabledLabels = emptyList()
                                }
                                it.hashString
                            } else {
                                null
                            }
                        }
                        if (enabledLabels != null) {
                            navigateToLabelsEditDialog(hashStrings, enabledLabels)
                        }
                        dismiss()
                    }
                )
            }
            if (GlobalRpcClient.serverCapabilities?.supportsScriptRunner == true) {
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.script_scripts)) },
                    onClick = {
                        showScripts = true
                        dismiss()
                    }
                )
            }
            DropdownMenuItem(
                text = { Text(stringResource(R.string.remove)) },
                onClick = {
                    getSelectedTorrentsHashStringsAndFirstTorrent(torrents.value, selectionState)?.let { (hashStrings, _) ->
                        showRemoveDialogForHashStrings = hashStrings
                    }
                    dismiss()
                }
            )
        }

        showRenameDialogForHashStringAndName?.let { (hashString, name) ->
            TorrentRenameDialog(
                torrentName = name,
                rename = { torrentsOperations.rename(hashString, name, it) },
                onDismissRequest = { showRenameDialogForHashStringAndName = null }
            )
        }

        showRemoveDialogForHashStrings?.let {
            TorrentsRemoveDialog(
                torrentHashStrings = it,
                removeTorrents = torrentsOperations::remove,
                onDismissRequest = { showRemoveDialogForHashStrings = null }
            )
        }

        if (showScripts) {
            val descriptor = GlobalRpcClient.serverCapabilities?.scriptRunner
            if (descriptor != null) {
                val hashStrings = torrents.value
                    .filter { selectionState.isSelected(it.id) }
                    .map { it.hashString }
                ScriptsBottomSheet(
                    descriptor = descriptor,
                    selection = ScriptSelection(hashes = hashStrings),
                    context = "torrent",
                    onDismiss = { showScripts = false },
                    onStarted = { script, job ->
                        onScriptStarted(script.name, job)
                    }
                )
            } else {
                showScripts = false
            }
        }
    }
}

private fun getSelectedTorrentsHashStringsAndFirstTorrent(
    torrents: List<Torrent>,
    selectionState: TremotesfMultiSelectionState<Torrent, Int>
): Pair<List<String>, Torrent>? {
    var firstSelectedTorrent: Torrent? = null
    val hashStrings = torrents.mapNotNull {
        if (selectionState.selectedKeys.contains(it.id)) {
            if (firstSelectedTorrent == null) {
                firstSelectedTorrent = it
            }
            it.hashString
        } else {
            null
        }
    }
    return firstSelectedTorrent?.let { hashStrings to it }
}

@Preview
@Composable
private fun TorrentsListPreview(
    @PreviewParameter(PreviewParametersProvider::class) params: PreviewParameters,
) = ComponentPreview {
    TorrentsList(
        innerPadding = PaddingValues(),
        torrents = remember {
            listOf(
                Torrent(
                    id = 0,
                    hashString = "",
                    magnetLink = "",
                    name = "enwiki-20250601-pages-articles-multistream.xml.bz2",
                    status = TorrentStatus.Downloading,
                    error = null,
                    errorString = "",
                    downloadDirectory = "/".normalizePath(null),
                    percentDone = 0.69,
                    recheckProgress = 0.0,
                    eta = 44.minutes,
                    ratio = 0.5,
                    totalSize = FileSize.fromBytes(25000000000),
                    completedSize = FileSize.fromBytes(17250000000),
                    leftUntilDone = FileSize.fromBytes(7750000000),
                    sizeWhenDone = FileSize.fromBytes(25000000000),
                    totalUploaded = FileSize.fromBytes(8625000000),
                    downloadSpeed = TransferRate.fromKiloBytesPerSecond(55555),
                    uploadSpeed = TransferRate.fromKiloBytesPerSecond(9999),
                    peersSendingToUsCount = 555,
                    peersGettingFromUsCount = 44,
                    webSeedersSendingToUsCount = 3,
                    addedDate = LocalDate.of(2025, 1, 1).atStartOfDay().toInstant(ZoneOffset.UTC),
                    trackerSites = listOf("http://example.com"),
                    labels = listOf("wiki", "porn?", "lol", "hmm"),
                    activityDate = null
                ),
                Torrent(
                    id = 1,
                    hashString = "",
                    magnetLink = "",
                    name = "AAAAAAAAAAAAAAAaenwiki-20250601-pages-articles-multistream.xml.bz2",
                    status = TorrentStatus.Downloading,
                    error = Torrent.Error.LocalError,
                    errorString = "NOPE",
                    downloadDirectory = "/".normalizePath(null),
                    percentDone = 0.69,
                    recheckProgress = 0.0,
                    eta = 44.minutes,
                    ratio = 0.5,
                    totalSize = FileSize.fromBytes(25000000000),
                    completedSize = FileSize.fromBytes(17250000000),
                    leftUntilDone = FileSize.fromBytes(7750000000),
                    sizeWhenDone = FileSize.fromBytes(25000000000),
                    totalUploaded = FileSize.fromBytes(8625000000),
                    downloadSpeed = TransferRate.fromKiloBytesPerSecond(55555),
                    uploadSpeed = TransferRate.fromKiloBytesPerSecond(9999),
                    peersSendingToUsCount = 555,
                    peersGettingFromUsCount = 44,
                    webSeedersSendingToUsCount = 3,
                    addedDate = LocalDate.of(2025, 1, 1).atStartOfDay().toInstant(ZoneOffset.UTC),
                    trackerSites = listOf("http://example.com"),
                    activityDate = null
                )
            )
        },
        compactView = params.compactView,
        multilineName = params.multilineName,
        toolbarClicked = remember { emptyFlow() },
        labelsEnabled = remember { mutableStateOf(true) },
        sortAndFilterSettings = remember { mutableStateOf(null) },
        navigateToTorrentPropertiesScreen = {},
        torrentsOperations = remember { FakeTorrentsOperations() },
        navigateToSetLocationDialog = { _, _ -> },
        navigateToLabelsEditDialog = { _, _ -> },
    )
}

private data class PreviewParameters(
    val compactView: Boolean,
    val multilineName: Boolean
)

private class PreviewParametersProvider : CollectionPreviewParameterProvider<PreviewParameters>(
    buildList {
        for (compactView in listOf(false, true)) {
            for (multilineName in listOf(false, true)) {
                add(PreviewParameters(compactView, multilineName))
            }
        }
    }
)
