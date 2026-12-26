package li.lyc.dhcpv6.ui.screens

import android.os.Build
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import li.lyc.dhcpv6.model.DaemonSnapshot
import li.lyc.dhcpv6.model.PolicyConfig
import li.lyc.dhcpv6.model.RootStatus
import li.lyc.dhcpv6.ui.icons.KanoIcons
import li.lyc.dhcpv6.ui.theme.MonospaceFamily

@OptIn(ExperimentalLayoutApi::class, ExperimentalMaterial3Api::class)
@Composable
fun DiagnosticsScreen(
    contentPadding: PaddingValues,
    policy: PolicyConfig,
    snapshot: DaemonSnapshot?,
    rootStatus: RootStatus,
    onToggleLogs: (Boolean) -> Unit,
    onCopyReport: (String) -> Unit,
    onClearLogs: () -> Unit,
) {
    var filterIndex by remember { mutableIntStateOf(0) }
    val allLogs = if (policy.enableLogs) snapshot?.logs.orEmpty().asReversed() else emptyList()

    val filteredLogs = remember(allLogs, filterIndex) {
        when (filterIndex) {
            1 -> allLogs.filter { it.contains("TX ") || it.contains("RX ") || it.contains("RA ") }
            2 -> allLogs.filter { it.contains("BOUND") || it.contains("STANDBY") || it.contains("DORMANT") || it.contains("RELEASE") }
            3 -> allLogs.filter { it.contains("[WARN]") || it.contains("[ERR]") || it.contains("failed", ignoreCase = true) }
            else -> allLogs
        }
    }

    LazyColumn(
        modifier = Modifier.fillMaxSize(),
        contentPadding = PaddingValues(
            start = 16.dp,
            end = 16.dp,
            top = contentPadding.calculateTopPadding() + 8.dp,
            bottom = contentPadding.calculateBottomPadding() + 24.dp
        ),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        item(key = "log_toggle") {
            Card(
                modifier = Modifier.fillMaxWidth(),
                shape = RoundedCornerShape(22.dp),
                colors = CardDefaults.cardColors(
                    containerColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.35f)
                )
            ) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clickable { onToggleLogs(!policy.enableLogs) }
                        .padding(horizontal = 18.dp, vertical = 14.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Column(modifier = Modifier.weight(1f).padding(end = 12.dp)) {
                        Text(
                            text = "记录运行日志",
                            style = MaterialTheme.typography.titleMedium,
                            fontWeight = FontWeight.SemiBold
                        )
                        Text(
                            text = "默认关闭，仅在排查问题时按需开启",
                            style = MaterialTheme.typography.labelMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(top = 2.dp)
                        )
                    }
                    Switch(
                        checked = policy.enableLogs,
                        onCheckedChange = onToggleLogs
                    )
                }
            }
        }

        item(key = "controls") {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    FilledTonalButton(
                        onClick = {
                            onCopyReport(buildDiagnosticReport(policy, snapshot, rootStatus))
                        },
                        modifier = Modifier.weight(1f)
                    ) {
                        Icon(
                            KanoIcons.Copy,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp)
                        )
                        Text(" 复制诊断报告", modifier = Modifier.padding(start = 4.dp))
                    }
                    if (policy.enableLogs) {
                        OutlinedButton(onClick = onClearLogs) {
                            Icon(
                                KanoIcons.DeleteSweep,
                                contentDescription = null,
                                modifier = Modifier.size(18.dp)
                            )
                            Text(" 清空", modifier = Modifier.padding(start = 4.dp))
                        }
                    }
                }

                if (policy.enableLogs) {
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalArrangement = Arrangement.spacedBy(6.dp)
                    ) {
                        val labels = listOf("全部", "协议收发", "租约/休眠", "告警")
                        labels.forEachIndexed { idx, label ->
                            FilterChip(
                                selected = filterIndex == idx,
                                onClick = { filterIndex = idx },
                                label = { Text(label) }
                            )
                        }
                    }
                }
            }
        }

        if (policy.enableLogs) {
            if (filteredLogs.isEmpty()) {
                item(key = "no_logs") {
                    Surface(
                        shape = RoundedCornerShape(16.dp),
                        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.25f),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Text(
                            text = if (policy.enabled) "暂无匹配的事件日志" else "开启引擎后将记录 RA 探测与 DHCPv6 交互事件",
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(18.dp)
                        )
                    }
                }
            } else {
                itemsIndexed(
                    items = filteredLogs,
                    key = { index, line -> "${index}_$line" }
                ) { _, line ->
                    Surface(
                        shape = RoundedCornerShape(12.dp),
                        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.28f),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Text(
                            text = line,
                            style = MaterialTheme.typography.labelMedium,
                            fontFamily = MonospaceFamily,
                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp)
                        )
                    }
                }
            }
        }
    }
}

private fun buildDiagnosticReport(
    policy: PolicyConfig,
    snapshot: DaemonSnapshot?,
    rootStatus: RootStatus,
): String = buildString {
    appendLine("=== KanoDHCPv6 Diagnostic Report ===")
    appendLine("Android: ${Build.VERSION.RELEASE} (SDK ${Build.VERSION.SDK_INT}) · ${Build.SUPPORTED_ABIS.joinToString()}")
    appendLine("Device: ${Build.MANUFACTURER} ${Build.MODEL}")
    appendLine("Root: ${rootStatus.providerName} (${rootStatus.detail}) granted=${rootStatus.granted}")
    appendLine("Policy: enabled=${policy.enabled}, mode=${policy.strategy}, fallbackSlaac=${policy.fallbackWhenMissingSlaac}, dns=${policy.dnsStrategy}, duid=${policy.duidStrategy}, logs=${policy.enableLogs}")
    if (snapshot != null) {
        appendLine("Daemon: v${snapshot.version}, pid=${snapshot.pid}, rss=${snapshot.rssKb}KB, uptime=${snapshot.uptimeSec}s, wakeups=${snapshot.timerWakeups}")
        for (iface in snapshot.interfaces) {
            appendLine("Interface ${iface.ifname} (${iface.transport}): phase=${iface.phase}, ll=${iface.linkLocal}, RA=[M=${iface.ra.managedFlag},O=${iface.ra.otherFlag},A=${iface.ra.slaacFlag}], addrs=${iface.addresses.map { it.ip }}, dns=${iface.dnsServers}")
        }
        if (policy.enableLogs && snapshot.logs.isNotEmpty()) {
            appendLine("--- Recent Logs ---")
            snapshot.logs.takeLast(50).forEach { appendLine(it) }
        }
    } else {
        appendLine("Daemon: not connected")
    }
}
