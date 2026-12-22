// SPDX-FileCopyrightText: 2017-2026 Alexey Rochev <equeim@gmail.com>
//
// SPDX-License-Identifier: GPL-3.0-or-later

package org.equeim.tremotesf.ui.torrentslist

import android.app.Application
import androidx.annotation.StringRes
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.State
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.snapshotFlow
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.application
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.SavedStateHandleSaveableApi
import androidx.lifecycle.viewmodel.compose.saveable
import kotlinx.coroutines.DelicateCoroutinesApi
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.GlobalScope
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.emitAll
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.onCompletion
import kotlinx.coroutines.flow.onEach
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.flow.transform
import kotlinx.coroutines.launch
import kotlinx.coroutines.plus
import org.equeim.tremotesf.R
import org.equeim.tremotesf.common.AlphanumericComparator
import org.equeim.tremotesf.rpc.GlobalRpcClient
import org.equeim.tremotesf.rpc.GlobalServers
import org.equeim.tremotesf.rpc.PeriodicServerStateUpdater
import org.equeim.tremotesf.rpc.requests.FileSize
import org.equeim.tremotesf.rpc.RpcClient
import org.equeim.tremotesf.rpc.RpcRequestError
import org.equeim.tremotesf.rpc.RpcRequestState
import org.equeim.tremotesf.rpc.Server
import org.equeim.tremotesf.rpc.normalizePath
import org.equeim.tremotesf.rpc.performPeriodicRequest
import org.equeim.tremotesf.rpc.requests.NormalizedRpcPath
import org.equeim.tremotesf.rpc.requests.Torrent
import org.equeim.tremotesf.rpc.requests.TorrentStatus
import org.equeim.tremotesf.rpc.requests.TransferRate
import org.equeim.tremotesf.rpc.requests.getTorrentsList
import org.equeim.tremotesf.rpc.requests.reannounceTorrents
import org.equeim.tremotesf.rpc.requests.removeTorrents
import org.equeim.tremotesf.rpc.requests.serversettings.checkIfAlternativeSpeedLimitsEnabled
import org.equeim.tremotesf.rpc.requests.serversettings.setAlternativeLimitsEnabled
import org.equeim.tremotesf.rpc.requests.startTorrents
import org.equeim.tremotesf.rpc.requests.startTorrentsNow
import org.equeim.tremotesf.rpc.requests.stopTorrents
import org.equeim.tremotesf.rpc.requests.torrentproperties.renameTorrentFile
import org.equeim.tremotesf.rpc.requests.verifyTorrents
import org.equeim.tremotesf.rpc.stateInRpcRequest
import org.equeim.tremotesf.ui.Settings
import org.equeim.tremotesf.ui.addtorrent.MergingTrackersMessage
import org.equeim.tremotesf.ui.utils.localeChangedEvents
import java.time.Instant
import java.util.Locale
import kotlin.time.Duration

class TorrentsListScreenViewModel(application: Application, savedStateHandle: SavedStateHandle) :
    AndroidViewModel(application) {
    data class TitleState(val serverName: String, val serverAddress: String) {
        constructor(server: Server) : this(serverName = server.name, serverAddress = server.address)
    }

    val titleState: StateFlow<TitleState?> = GlobalServers.currentServer.map {
        it?.let(::TitleState)
    }.stateIn(viewModelScope, SharingStarted.Eagerly, GlobalServers.serversState.value.currentServer?.let(::TitleState))

    data class SubtitleState(val downloadSpeed: TransferRate, val uploadSpeed: TransferRate, val freeSpace: FileSize?)

    val subtitleState: StateFlow<SubtitleState?> =
        combine(
            PeriodicServerStateUpdater.sessionStats,
            PeriodicServerStateUpdater.downloadDirFreeSpace
        ) { stats, freeSpace ->
            (stats as? RpcRequestState.Loaded)?.let { loaded ->
                SubtitleState(
                    loaded.response.downloadSpeed,
                    loaded.response.uploadSpeed,
                    (freeSpace as? RpcRequestState.Loaded)?.response
                )
            }
        }
            .stateIn(viewModelScope, SharingStarted.WhileSubscribed(), null)

    val currentServer: StateFlow<String?> = GlobalServers.currentServer.map { it?.name }.stateIn(
        viewModelScope,
        SharingStarted.Eagerly,
        GlobalServers.serversState.value.currentServer?.name
    )

    val servers: StateFlow<List<String>> = GlobalServers.servers.map { it.map(Server::name) }.stateIn(
        viewModelScope,
        SharingStarted.Eagerly,
        GlobalServers.serversState.value.servers.map(Server::name)
    )

    init {
        viewModelScope.launch {
            var previousServer: Server? = null
            GlobalServers.currentServer.collect { server ->
                val previous = previousServer
                if (previous != null && previous != server) {
                    PerServerFilters.setLabel(previous, Settings.torrentsLabelFilter.get())
                    PerServerFilters.setTracker(previous, Settings.torrentsTrackerFilter.get())
                    PerServerFilters.setDirectory(previous, Settings.torrentsDirectoryFilter.get())
                }
                if (server != null) {
                    Settings.torrentsLabelFilter.set(PerServerFilters.label(server))
                    Settings.torrentsTrackerFilter.set(PerServerFilters.tracker(server))
                    Settings.torrentsDirectoryFilter.set(PerServerFilters.directory(server))
                } else {
                    Settings.torrentsLabelFilter.set("")
                    Settings.torrentsTrackerFilter.set("")
                    Settings.torrentsDirectoryFilter.set("")
                }
                previousServer = server
            }
        }
    }

    private val alternativeSpeedLimitsRefreshRequests = MutableSharedFlow<Unit>()

    /**
     * Set while the user's toggle has not been confirmed by the server yet. The switch must react
     * to the tap immediately, but only the server knows the actual state, so the requested value
     * is shown until the server reports it.
     */
    private val pendingAlternativeSpeedLimitsEnabled = MutableStateFlow<Boolean?>(null)

    private val serverAlternativeSpeedLimitsEnabled: StateFlow<RpcRequestState<Boolean>> =
        GlobalRpcClient.performPeriodicRequest(alternativeSpeedLimitsRefreshRequests) {
            checkIfAlternativeSpeedLimitsEnabled()
        }.stateInRpcRequest(GlobalRpcClient, viewModelScope + Dispatchers.Default)

    val alternativeSpeedLimitsEnabled: StateFlow<RpcRequestState<Boolean>> = combine(
        serverAlternativeSpeedLimitsEnabled,
        pendingAlternativeSpeedLimitsEnabled
    ) { serverState, pending ->
        if (pending == null || serverState is RpcRequestState.Error) serverState else RpcRequestState.Loaded(pending)
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(), RpcRequestState.Loading)

    init {
        viewModelScope.launch {
            serverAlternativeSpeedLimitsEnabled.collect { serverState ->
                val pending = pendingAlternativeSpeedLimitsEnabled.value ?: return@collect
                if (serverState is RpcRequestState.Loaded && serverState.response == pending) {
                    pendingAlternativeSpeedLimitsEnabled.value = null
                }
            }
        }
    }

    fun setAlternativeSpeedLimitsEnabled(enabled: Boolean) {
        pendingAlternativeSpeedLimitsEnabled.value = enabled
        viewModelScope.launch {
            var confirmedValue: Boolean? = null
            val success = GlobalRpcClient.awaitBackgroundRpcRequest(R.string.set_server_settings_error) {
                setAlternativeLimitsEnabled(enabled)
                // Re-read the state so that the confirmed value replaces the optimistic one now,
                // not on the next periodic refresh.
                confirmedValue = checkIfAlternativeSpeedLimitsEnabled()
            }
            if (!success) {
                pendingAlternativeSpeedLimitsEnabled.value = null
                return@launch
            }
            alternativeSpeedLimitsRefreshRequests.tryEmit(Unit)
            // If the server refused the change, show what it actually has instead of our value.
            pendingAlternativeSpeedLimitsEnabled.value = confirmedValue ?: enabled
        }
    }

    val labelsEnabled: StateFlow<Boolean> = GlobalRpcClient.serverCapabilitiesFlow
        .map { it?.supportsLabels == true }
        .stateIn(viewModelScope, SharingStarted.Eagerly, false)

    enum class SortMode {
        Name,
        Status,
        Progress,
        Eta,
        Ratio,
        Size,
        AddedDate,
        LastActivity,
        DownloadSpeed,
        UploadSpeed;

        companion object {
            val DEFAULT = Name
        }
    }

    enum class SortOrder {
        Ascending,
        Descending;

        companion object {
            val DEFAULT = Ascending
        }
    }

    enum class StatusFilterMode {
        All,
        Downloading,
        Completed,
        ActiveDownload,
        ActiveUpload,
        Inactive,
        Stopped,
        Errored,
        Waiting;

        companion object {
            val DEFAULT = All
        }
    }

    @OptIn(DelicateCoroutinesApi::class)
    class SortAndFilterSettings(
        val nameFilter: MutableState<String>,
        val sortMode: StateFlow<SortMode>,
        val sortOrder: StateFlow<SortOrder>,
        val statusFilterMode: StateFlow<StatusFilterMode>,
        val labelFilter: StateFlow<String>,
        val trackerFilter: StateFlow<String>,
        val directoryFilter: StateFlow<NormalizedRpcPath>,
        val isAnySettingChanged: StateFlow<Boolean>
    ) {
        fun setSortMode(mode: SortMode) {
            GlobalScope.launch { Settings.torrentsSortMode.set(mode) }
        }

        fun setSortOrder(order: SortOrder) {
            GlobalScope.launch { Settings.torrentsSortOrder.set(order) }
        }

        fun setStatusFilterMode(mode: StatusFilterMode) {
            GlobalScope.launch { Settings.torrentsStatusFilter.set(mode) }
        }

        fun setLabelFilter(label: String) {
            GlobalScope.launch {
                Settings.torrentsLabelFilter.set(label)
                GlobalServers.serversState.value.currentServer?.let { PerServerFilters.setLabel(it, label) }
            }
        }

        fun setTrackerFilter(tracker: String) {
            GlobalScope.launch {
                Settings.torrentsTrackerFilter.set(tracker)
                GlobalServers.serversState.value.currentServer?.let { PerServerFilters.setTracker(it, tracker) }
            }
        }

        fun setDirectoryFilter(directory: NormalizedRpcPath?) {
            GlobalScope.launch {
                val value = directory?.value.orEmpty()
                Settings.torrentsDirectoryFilter.set(value)
                GlobalServers.serversState.value.currentServer?.let { PerServerFilters.setDirectory(it, value) }
            }
        }

        fun reset() {
            nameFilter.value = ""
            setSortMode(SortMode.DEFAULT)
            setSortOrder(SortOrder.DEFAULT)
            setStatusFilterMode(StatusFilterMode.DEFAULT)
            setLabelFilter("")
            setTrackerFilter("")
            setDirectoryFilter(null)
        }
    }

    @OptIn(SavedStateHandleSaveableApi::class)
    private val nameFilter by savedStateHandle.saveable<MutableState<String>> { mutableStateOf("") }
    private val nameFilterFlow: Flow<String> get() = snapshotFlow { nameFilter.value }

    val sortAndFilterSettings: StateFlow<SortAndFilterSettings?> = flow {
        emit(
            SortAndFilterSettings(
                nameFilter = nameFilter,
                sortMode = Settings.torrentsSortMode.flow().stateIn(viewModelScope),
                sortOrder = Settings.torrentsSortOrder.flow().stateIn(viewModelScope),
                statusFilterMode = Settings.torrentsStatusFilter.flow().stateIn(viewModelScope),
                labelFilter = Settings.torrentsLabelFilter.flow().stateIn(viewModelScope),
                trackerFilter = Settings.torrentsTrackerFilter.flow().stateIn(viewModelScope),
                directoryFilter = combine(
                    Settings.torrentsDirectoryFilter.flow(),
                    GlobalRpcClient.serverCapabilitiesFlow,
                    String::normalizePath
                ).stateIn(viewModelScope),
                isAnySettingChanged = combine<Any, Boolean>(
                    nameFilterFlow,
                    Settings.torrentsSortMode.flow(),
                    Settings.torrentsSortOrder.flow(),
                    Settings.torrentsStatusFilter.flow(),
                    Settings.torrentsLabelFilter.flow(),
                    Settings.torrentsTrackerFilter.flow(),
                    Settings.torrentsDirectoryFilter.flow()
                ) { setting ->
                    setting.any {
                        when (it) {
                            is SortMode -> it != SortMode.DEFAULT
                            is SortOrder -> it != SortOrder.DEFAULT
                            is StatusFilterMode -> it != StatusFilterMode.DEFAULT
                            is String -> it.isNotEmpty()
                            // Impossible case
                            else -> false
                        }
                    }
                }.stateIn(viewModelScope)
            )
        )
    }.stateIn(viewModelScope, SharingStarted.Eagerly, null)

    private val refreshRequests = MutableSharedFlow<Unit>()

    val allTorrents: StateFlow<RpcRequestState<List<Torrent>>> =
        GlobalRpcClient.performPeriodicRequest(refreshRequests) { getTorrentsList() }
            .onStart { PeriodicServerStateUpdater.updatingTorrentsOnTorrentsListScreen.value = true }
            .onCompletion { PeriodicServerStateUpdater.updatingTorrentsOnTorrentsListScreen.value = false }
            .onEach {
                if (it is RpcRequestState.Loaded) {
                    PeriodicServerStateUpdater.onTorrentsUpdated(it.response)
                }
                when (it) {
                    is RpcRequestState.Loaded, is RpcRequestState.Error ->
                        // Launch a coroutine to do it in the main thread
                        viewModelScope.launch { refreshingManually.value = false }

                    else -> Unit
                }
            }
            .stateInRpcRequest(GlobalRpcClient, viewModelScope + Dispatchers.Default)

    val torrents: StateFlow<RpcRequestState<List<Torrent>>> =
        allTorrents.filterAndSortTorrents()
            .stateIn(viewModelScope + Dispatchers.Default, SharingStarted.WhileSubscribed(), allTorrents.value)

    val refreshingManually: State<Boolean>
        field = mutableStateOf(false)

    fun refreshManually() {
        refreshingManually.value = true
        viewModelScope.launch {
            refreshRequests.emit(Unit)
            PeriodicServerStateUpdater.sessionStateRefreshRequests.emit(Unit)
        }
    }

    class ListSettings(
        val compactView: StateFlow<Boolean>,
        val multilineName: StateFlow<Boolean>
    )

    val listSettings: StateFlow<ListSettings?> = flow {
        emit(
            ListSettings(
                compactView = Settings.torrentCompactView.flow().stateIn(viewModelScope),
                multilineName = Settings.torrentNameMultiline.flow().stateIn(viewModelScope)
            )
        )
    }.stateIn(viewModelScope, SharingStarted.Eagerly, null)

    val quickReturnEnabled: StateFlow<Boolean> =
        Settings.quickReturn.flow().stateIn(viewModelScope, SharingStarted.Eagerly, false)

    val showTransmissionSettingsButton: StateFlow<Boolean> = GlobalServers.hasServers.stateIn(
        viewModelScope,
        SharingStarted.Eagerly, GlobalServers.serversState.value.servers.isNotEmpty()
    )
    val showFiltersAndSearchButtons: StateFlow<Boolean> =
        torrents.map { it is RpcRequestState.Loaded }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(), false)

    enum class FloatingActionButtonState {
        AddTorrent,
        Connect,
        Disconnect,
        AddServer
    }

    val floatingActionButtonState: StateFlow<FloatingActionButtonState> = torrents.map { torrentsListState ->
        when (torrentsListState) {
            is RpcRequestState.Error -> {
                when (torrentsListState.error) {
                    is RpcRequestError.NoConnectionConfiguration -> FloatingActionButtonState.AddServer
                    is RpcRequestError.ConnectionDisabled -> FloatingActionButtonState.Connect
                    else -> FloatingActionButtonState.Disconnect
                }
            }

            is RpcRequestState.Loading -> FloatingActionButtonState.Disconnect
            is RpcRequestState.Loaded -> FloatingActionButtonState.AddTorrent
        }
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(), FloatingActionButtonState.Disconnect)

    val checkNotificationPermission: StateFlow<Boolean?>
        field = MutableStateFlow<Boolean?>(null)

    val showMergingTrackersMessage: MutableState<MergingTrackersMessage?> = mutableStateOf(null)

    init {
        viewModelScope.launch {
            checkNotificationPermission.value = if (Settings.userDismissedNotificationPermissionRequest.get()) {
                false
            } else {
                val notificationsSettings = listOf(
                    Settings.notifyOnAdded,
                    Settings.notifyOnFinished,
                    Settings.notifyOnAddedSinceLastConnection,
                    Settings.notifyOnFinishedSinceLastConnection,
                    Settings.showPersistentNotification
                )
                notificationsSettings.map { async { it.get() } }.awaitAll().any { it }
            }
        }
    }

    fun onCheckedNotificationPermission() {
        checkNotificationPermission.value = false
    }

    fun onShownNotificationPermissionRequest() {
        viewModelScope.launch {
            Settings.userDismissedNotificationPermissionRequest.set(true)
        }
    }

    val torrentOperations: TorrentsOperations = object : TorrentsOperations {
        override fun start(ids: Set<Int>) =
            performRequestAndRefresh(R.string.torrents_start_error) { startTorrents(ids) }

        override fun startNow(ids: Set<Int>) =
            performRequestAndRefresh(R.string.torrents_start_error) { startTorrentsNow(ids) }

        override fun stop(ids: Set<Int>) =
            performRequestAndRefresh(R.string.torrents_pause_error) { stopTorrents(ids) }

        override fun verify(ids: Set<Int>) =
            performRequestAndRefresh(R.string.torrents_check_error) { verifyTorrents(ids) }

        override fun reannounce(ids: Set<Int>) =
            performRequestAndRefresh(R.string.torrents_reannounce_error) { reannounceTorrents(ids) }

        override fun rename(hashString: String, oldName: String, newName: String) =
            performRequestAndRefresh(R.string.file_rename_error) { renameTorrentFile(hashString, oldName, newName) }

        override fun remove(hashStrings: List<String>, deleteFiles: Boolean) =
            performRequestAndRefresh(R.string.torrents_remove_error) { removeTorrents(hashStrings, deleteFiles) }

        private fun performRequestAndRefresh(
            @StringRes errorContext: Int,
            block: suspend RpcClient.() -> Unit
        ) {
            viewModelScope.launch {
                val ok = GlobalRpcClient.awaitBackgroundRpcRequest(errorContext) { block() }
                if (ok) refreshRequests.emit(Unit)
            }
        }
    }

    private fun Flow<RpcRequestState<List<Torrent>>>.filterAndSortTorrents(): Flow<RpcRequestState<List<Torrent>>> {
        val filterPredicateFlow = sortAndFilterSettings.filterNotNull().transform {
            emitAll(
                combine(
                    nameFilterFlow,
                    it.statusFilterMode,
                    it.labelFilter,
                    it.trackerFilter,
                    it.directoryFilter,
                    ::createFilterPredicate
                )
            )
        }
        val localeFlow = application.localeChangedEvents().onStart { emit(Locale.getDefault()) }
        val comparatorFlow = sortAndFilterSettings.filterNotNull().transform {
            emitAll(combine(it.sortMode, it.sortOrder, localeFlow, ::createComparator))
        }
        return combine(this, filterPredicateFlow, comparatorFlow) { requestState, filterPredicate, comparator ->
            if (requestState is RpcRequestState.Loaded) {
                val torrents = ArrayList<Torrent>(requestState.response.size)
                requestState.response.filterTo(torrents, filterPredicate)
                torrents.sortWith(comparator)
                RpcRequestState.Loaded(torrents)
            } else {
                requestState
            }
        }
    }

    private fun createFilterPredicate(
        nameFilter: String,
        statusFilterMode: StatusFilterMode,
        labelFilter: String?,
        trackerFilter: String,
        directoryFilter: NormalizedRpcPath,
    ): (Torrent) -> Boolean {
        return { torrent: Torrent ->
            (nameFilter.isEmpty() || torrent.name.contains(nameFilter, true)) &&
                    statusFilterAcceptsTorrent(torrent, statusFilterMode) &&
                    (labelFilter.isNullOrEmpty() || torrent.labels.contains(labelFilter)) &&
                    (trackerFilter.isEmpty() || (torrent.trackerSites.contains(trackerFilter))) &&
                    (directoryFilter.isEmpty() || torrent.downloadDirectory == directoryFilter)
        }
    }

    private fun createComparator(sortMode: SortMode, sortOrder: SortOrder, locale: Locale): Comparator<Torrent> {
        return object : Comparator<Torrent> {
            private val nameComparator = AlphanumericComparator(locale)

            override fun compare(o1: Torrent, o2: Torrent): Int {
                var compared = when (sortMode) {
                    SortMode.Name -> nameComparator.compare(o1.name, o2.name)
                    SortMode.Status -> o1.status.compareTo(o2.status)
                    SortMode.Progress -> o1.progress.compareTo(o2.progress)
                    SortMode.Eta -> nullsFirst<Duration>().compare(o1.eta, o2.eta)
                    SortMode.Ratio -> o1.ratio.compareTo(o2.ratio)
                    SortMode.Size -> o1.totalSize.bytes.compareTo(o2.totalSize.bytes)
                    SortMode.AddedDate -> nullsFirst<Instant>().compare(o1.addedDate, o2.addedDate)
                    SortMode.LastActivity -> nullsFirst<Instant>().compare(o1.activityDate, o2.activityDate)
                    SortMode.DownloadSpeed ->
                        o1.downloadSpeed.bytesPerSecond.compareTo(o2.downloadSpeed.bytesPerSecond)
                    SortMode.UploadSpeed ->
                        o1.uploadSpeed.bytesPerSecond.compareTo(o2.uploadSpeed.bytesPerSecond)
                }
                if (sortMode != SortMode.Name && compared == 0) {
                    compared = nameComparator.compare(o1.name, o2.name)
                }
                if (sortOrder == SortOrder.Descending) {
                    compared = -compared
                }
                return compared
            }
        }
    }

    companion object {
        private val ERRORS_ONLY_FOR_RUNNING_TORRENTS_STATUSES = setOf(
            TorrentStatus.QueuedForDownloading,
            TorrentStatus.Downloading,
            TorrentStatus.QueuedForSeeding,
            TorrentStatus.Seeding
        )

        private val WAITING_STATUSES = setOf(
            TorrentStatus.QueuedForChecking,
            TorrentStatus.Checking,
            TorrentStatus.QueuedForDownloading,
            TorrentStatus.QueuedForSeeding,
            TorrentStatus.PausedDueToSpace,
            TorrentStatus.WaitingForSpaceToMove,
            TorrentStatus.RunningScript,
            TorrentStatus.Moving
        )

        fun statusFilterAcceptsTorrent(torrent: Torrent, filterMode: StatusFilterMode): Boolean {
            val active = torrent.downloadSpeed.bytesPerSecond != 0L || torrent.uploadSpeed.bytesPerSecond != 0L
            val stopped = torrent.status == TorrentStatus.Paused
            val finished = torrent.status == TorrentStatus.Seeding ||
                    (stopped && torrent.leftUntilDone.bytes == 0L && torrent.sizeWhenDone.bytes != 0L)
            // Tracker errors are not reported by the server for stopped torrents, but local errors
            // such as missing downloaded files are present even when a torrent is stopped.
            val errorsOnlyForRunningTorrents = torrent.status in ERRORS_ONLY_FOR_RUNNING_TORRENTS_STATUSES
            val hasTrackerError = torrent.error == Torrent.Error.TrackerWarning ||
                    torrent.error == Torrent.Error.TrackerError
            // Tracker errors are not shown for queued torrents, they keep their queue icon
            val hasShownTrackerError = hasTrackerError &&
                    (torrent.status == TorrentStatus.Downloading || torrent.status == TorrentStatus.Seeding)
            return when (filterMode) {
                StatusFilterMode.All -> true
                StatusFilterMode.Downloading -> torrent.status == TorrentStatus.Downloading
                StatusFilterMode.Completed ->
                    finished || (torrent.error == Torrent.Error.LocalError && errorsOnlyForRunningTorrents)
                StatusFilterMode.ActiveDownload ->
                    torrent.status == TorrentStatus.Downloading && torrent.downloadSpeed.bytesPerSecond != 0L
                StatusFilterMode.ActiveUpload -> torrent.status == TorrentStatus.Seeding && active
                StatusFilterMode.Inactive -> !active && !stopped
                StatusFilterMode.Stopped -> stopped
                StatusFilterMode.Errored ->
                    hasShownTrackerError || torrent.error == Torrent.Error.LocalError
                StatusFilterMode.Waiting -> torrent.status in WAITING_STATUSES
            }
        }
    }
}

interface TorrentsOperations {
    fun start(ids: Set<Int>)
    fun startNow(ids: Set<Int>)
    fun stop(ids: Set<Int>)
    fun verify(ids: Set<Int>)
    fun reannounce(ids: Set<Int>)
    fun rename(hashString: String, oldName: String, newName: String)
    fun remove(hashStrings: List<String>, deleteFiles: Boolean)
}

class FakeTorrentsOperations : TorrentsOperations {
    override fun start(ids: Set<Int>) = Unit
    override fun startNow(ids: Set<Int>) = Unit
    override fun stop(ids: Set<Int>) = Unit
    override fun verify(ids: Set<Int>) = Unit
    override fun reannounce(ids: Set<Int>) = Unit
    override fun rename(hashString: String, oldName: String, newName: String) = Unit
    override fun remove(hashStrings: List<String>, deleteFiles: Boolean) = Unit
}
