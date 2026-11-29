// SPDX-FileCopyrightText: 2026 Alexey Rochev
//
// SPDX-License-Identifier: GPL-3.0-or-later

package org.equeim.tremotesf.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import kotlinx.coroutines.launch
import org.equeim.tremotesf.BuildConfig
import org.equeim.tremotesf.R

@Composable
fun CheckForUpdatesButton(modifier: Modifier = Modifier) {
    UpdateButton(devBuild = false, modifier = modifier)
}

/**
 * Shown instead of [CheckForUpdatesButton] on a development build: the question there is not
 * "is something newer" but "put me back on the published release", which must also work when the
 * versions are equal.
 */
@Composable
fun ReturnToReleaseButton(modifier: Modifier = Modifier) {
    UpdateButton(devBuild = true, modifier = modifier)
}

@Composable
private fun UpdateButton(devBuild: Boolean, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var checking by remember { mutableStateOf(false) }
    var downloading by remember { mutableStateOf(false) }
    var update by remember { mutableStateOf<UpdateChecker.UpdateInfo?>(null) }
    var releaseOlder by remember { mutableStateOf<String?>(null) }
    var upToDate by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf<String?>(null) }

    val title = stringResource(if (devBuild) R.string.return_to_release else R.string.check_for_updates)

    OutlinedButton(
        onClick = {
            checking = true
            scope.launch {
                try {
                    when (val result = UpdateChecker.checkForUpdate(devBuild)) {
                        UpdateChecker.CheckResult.UpToDate -> upToDate = true
                        is UpdateChecker.CheckResult.UpdateAvailable -> update = result.info
                        is UpdateChecker.CheckResult.ReleaseOlder -> releaseOlder = result.version
                    }
                } catch (e: Exception) {
                    error = context.getString(R.string.update_check_failed, e.message.orEmpty())
                } finally {
                    checking = false
                }
            }
        },
        enabled = !checking && !downloading,
        modifier = modifier.fillMaxWidth()
    ) {
        Text(title)
    }

    if (checking) {
        AlertDialog(
            onDismissRequest = {},
            title = { Text(title) },
            text = {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(Dimens.SpacingSmall),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    CircularProgressIndicator()
                    Text(stringResource(R.string.checking_for_updates))
                }
            },
            confirmButton = {}
        )
    }

    if (downloading) {
        AlertDialog(
            onDismissRequest = {},
            title = { Text(stringResource(R.string.update_downloading)) },
            text = {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.Center,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    CircularProgressIndicator()
                }
            },
            confirmButton = {}
        )
    }

    if (upToDate) {
        AlertDialog(
            onDismissRequest = { upToDate = false },
            title = { Text(title) },
            text = { Text(stringResource(R.string.update_up_to_date)) },
            confirmButton = {
                TextButton(onClick = { upToDate = false }) {
                    Text(stringResource(android.R.string.ok))
                }
            }
        )
    }

    releaseOlder?.let { version ->
        AlertDialog(
            onDismissRequest = { releaseOlder = null },
            title = { Text(title) },
            text = {
                Text(
                    stringResource(
                        R.string.release_older_than_build,
                        version,
                        BuildConfig.VERSION_NAME
                    )
                )
            },
            confirmButton = {
                TextButton(onClick = { releaseOlder = null }) {
                    Text(stringResource(android.R.string.ok))
                }
            }
        )
    }

    error?.let { message ->
        AlertDialog(
            onDismissRequest = { error = null },
            title = { Text(title) },
            text = { Text(message) },
            confirmButton = {
                TextButton(onClick = { error = null }) {
                    Text(stringResource(android.R.string.ok))
                }
            }
        )
    }

    update?.let { info ->
        AlertDialog(
            onDismissRequest = { update = null },
            title = { Text(title) },
            text = {
                Text(
                    if (devBuild) {
                        stringResource(R.string.return_to_release_message, info.version)
                    } else {
                        stringResource(R.string.update_available_message, info.version)
                    }
                )
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        update = null
                        downloading = true
                        scope.launch {
                            val file = try {
                                UpdateChecker.downloadApk(context, info)
                            } catch (e: Exception) {
                                error = context.getString(R.string.update_download_failed, e.message.orEmpty())
                                downloading = false
                                return@launch
                            }
                            try {
                                UpdateChecker.install(context, file)
                            } catch (e: Exception) {
                                error = context.getString(R.string.update_install_failed, e.message.orEmpty())
                            } finally {
                                downloading = false
                            }
                        }
                    }
                ) {
                    Text(stringResource(R.string.install))
                }
            },
            dismissButton = {
                TextButton(onClick = { update = null }) {
                    Text(stringResource(android.R.string.cancel))
                }
            }
        )
    }
}
