package li.lyc.dhcpv6.ui.screens

import android.os.SystemClock
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import li.lyc.dhcpv6.model.DaemonSnapshot
import li.lyc.dhcpv6.model.PolicyConfig
import li.lyc.dhcpv6.model.RootStatus
import li.lyc.dhcpv6.ui.components.HeroStatusCard
import li.lyc.dhcpv6.ui.components.LeaseInterfaceCard
import li.lyc.dhcpv6.ui.icons.KanoIcons
import kotlinx.coroutines.delay

@Composable
fun OverviewScreen(
    contentPadding: PaddingValues,
    policy: PolicyConfig,
    snapshot: DaemonSnapshot?,
    daemonConnected: Boolean,
    rootStatus: RootStatus,
    isTransitioning: Boolean,
    onToggleEnabled: (Boolean) -> Unit,
    onCopyText: (String, String) -> Unit,
    onRenew: (String) -> Unit,
    onProbeRa: (String) -> Unit,
    onRelease: (String) -> Unit,
) {
    // Only tick 1Hz UI countdown while screen is actively composed AND a bound lease exists
    var nowElapsedMs by remember { mutableLongStateOf(SystemClock.elapsedRealtime()) }
    val hasActiveCountdown = policy.enabled && snapshot?.interfaces?.any { it.isBound && it.t1Sec > 0 } == true

    LaunchedEffect(hasActiveCountdown, snapshot?.capturedAtElapsedMs) {
        nowElapsedMs = SystemClock.elapsedRealtime()
        while (hasActiveCountdown) {
            delay(1000L)
            nowElapsedMs = SystemClock.elapsedRealtime()
        }
    }

    val elapsedSinceSnapSec = if (snapshot != null && snapshot.capturedAtElapsedMs > 0L) {
        ((nowElapsedMs - snapshot.capturedAtElapsedMs) / 1000L).coerceAtLeast(0L)
    } else 0L

    LazyColumn(
        modifier = Modifier.fillMaxSize(),
        contentPadding = PaddingValues(
            start = 16.dp,
            end = 16.dp,
            top = contentPadding.calculateTopPadding() + 8.dp,
            bottom = contentPadding.calculateBottomPadding() + 24.dp
        ),
        verticalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        item(key = "hero") {
            HeroStatusCard(
                policy = policy,
                snapshot = snapshot,
                daemonConnected = daemonConnected,
                rootStatus = rootStatus,
                isTransitioning = isTransitioning,
                onToggleEnabled = onToggleEnabled
            )
        }

        if (policy.enabled && daemonConnected && snapshot != null && snapshot.interfaces.isNotEmpty()) {
            item(key = "quick_actions") {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    FilledTonalButton(
                        onClick = { onRenew("all") },
                        modifier = Modifier.weight(1f)
                    ) {
                        Icon(
                            KanoIcons.Refresh,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp)
                        )
                        Text(" 全接口续租", modifier = Modifier.padding(start = 4.dp))
                    }
                    OutlinedButton(
                        onClick = { onProbeRa("all") },
                        modifier = Modifier.weight(1f)
                    ) {
                        Text("重探路由通告")
                    }
                }
            }

            items(
                items = snapshot.interfaces,
                key = { "${it.ifindex}_${it.ifname}" }
            ) { iface ->
                LeaseInterfaceCard(
                    item = iface,
                    elapsedSinceSnapshotSec = elapsedSinceSnapSec,
                    onCopyText = onCopyText,
                    onRenew = onRenew,
                    onProbeRa = onProbeRa,
                    onRelease = onRelease
                )
            }
        } else if (policy.enabled) {
            item(key = "waiting_iface") {
                Text(
                    text = "等待活动网络接口…",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(horizontal = 6.dp, vertical = 4.dp)
                )
            }
        }
    }
}
