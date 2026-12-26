package li.lyc.dhcpv6.ui.components

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import li.lyc.dhcpv6.model.InterfaceStatusItem
import li.lyc.dhcpv6.ui.icons.KanoIcons
import li.lyc.dhcpv6.ui.theme.MonospaceFamily

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun LeaseInterfaceCard(
    item: InterfaceStatusItem,
    elapsedSinceSnapshotSec: Long,
    onCopyText: (String, String) -> Unit,
    onRenew: (String) -> Unit,
    onProbeRa: (String) -> Unit,
    onRelease: (String) -> Unit,
) {
    val liveT1Rem = (item.t1RemainingSec - elapsedSinceSnapshotSec).coerceAtLeast(0L)
    val liveValidRem = (item.validRemainingSec - elapsedSinceSnapshotSec).coerceAtLeast(0L)

    Card(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(22.dp),
        colors = CardDefaults.cardColors(
            containerColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.42f)
        )
    ) {
        Column(modifier = Modifier.padding(18.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    Icon(
                        imageVector = if (item.transport == "WIFI") KanoIcons.Wifi else KanoIcons.Lan,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(22.dp)
                    )
                    Column {
                        Text(
                            text = "${item.ifname} · ${transportDisplayName(item.transport)}",
                            style = MaterialTheme.typography.titleMedium,
                            fontWeight = FontWeight.SemiBold
                        )
                        if (item.linkLocal.isNotBlank()) {
                            Text(
                                text = item.linkLocal,
                                style = MaterialTheme.typography.labelMedium,
                                fontFamily = MonospaceFamily,
                                color = MaterialTheme.colorScheme.onSurfaceVariant
                            )
                        }
                    }
                }

                PhaseBadge(phase = item.phase)
            }

            Spacer(modifier = Modifier.height(12.dp))

            // Router Advertisement Flags Row
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                if (item.ra.present) {
                    FlagChip("RA M=${if (item.ra.managedFlag) "1 (有状态)" else "0"}", item.ra.managedFlag)
                    FlagChip("O=${if (item.ra.otherFlag) "1 (其他/DNS)" else "0"}", item.ra.otherFlag)
                    FlagChip("A=${if (item.ra.slaacFlag) "1 (SLAAC)" else "0"}", item.ra.slaacFlag)
                    if (item.ra.rdnssCount > 0) {
                        FlagChip("RDNSS×${item.ra.rdnssCount}", true)
                    }
                } else {
                    FlagChip("暂未收到路由通告 (RA)", false)
                }
                FlagChip("TX ${item.txPackets} / RX ${item.rxPackets}", false)
            }

            if (item.addresses.isNotEmpty()) {
                Spacer(modifier = Modifier.height(14.dp))
                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f))
                Spacer(modifier = Modifier.height(12.dp))

                Text(
                    text = "DHCPv6 公网/全局地址 (IA_NA)",
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.primary
                )
                Spacer(modifier = Modifier.height(6.dp))

                item.addresses.forEach { addr ->
                    Surface(
                        shape = RoundedCornerShape(14.dp),
                        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.85f),
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(vertical = 3.dp)
                    ) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 12.dp, vertical = 8.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Column(modifier = Modifier.weight(1f)) {
                                Text(
                                    text = addr.ip,
                                    style = MaterialTheme.typography.bodyMedium,
                                    fontFamily = MonospaceFamily,
                                    fontWeight = FontWeight.Medium
                                )
                                Text(
                                    text = "首选 ${addr.preferredSec}s · 内核有效 ${addr.validSec}s (自动过期保护)",
                                    style = MaterialTheme.typography.labelMedium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant
                                )
                            }
                            IconButton(
                                onClick = { onCopyText("IPv6 地址", addr.ip) },
                                modifier = Modifier.size(36.dp)
                            ) {
                                Icon(
                                    imageVector = KanoIcons.Copy,
                                    contentDescription = "复制 IPv6",
                                    modifier = Modifier.size(18.dp),
                                    tint = MaterialTheme.colorScheme.primary
                                )
                            }
                        }
                    }
                }
            }

            if (item.prefixes.isNotEmpty()) {
                Spacer(modifier = Modifier.height(10.dp))
                Text(
                    text = "委派前缀 (IA_PD)",
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.secondary
                )
                item.prefixes.forEach { pfx ->
                    Text(
                        text = "${pfx.prefix} (有效 ${pfx.validSec}s)",
                        style = MaterialTheme.typography.bodyMedium,
                        fontFamily = MonospaceFamily,
                        modifier = Modifier.padding(top = 4.dp)
                    )
                }
            }

            if (item.dnsServers.isNotEmpty()) {
                Spacer(modifier = Modifier.height(10.dp))
                Text(
                    text = "DHCPv6 DNS: ${item.dnsServers.joinToString(" , ")}",
                    style = MaterialTheme.typography.labelMedium,
                    fontFamily = MonospaceFamily,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }

            if (item.domains.isNotEmpty()) {
                Text(
                    text = "搜索域: ${item.domains.joinToString(", ")}",
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(top = 2.dp)
                )
            }

            if (item.isBound && item.t1Sec > 0) {
                Spacer(modifier = Modifier.height(12.dp))
                val progress = if (item.t1Sec > 0) {
                    (liveT1Rem.toFloat() / item.t1Sec.toFloat()).coerceIn(0f, 1f)
                } else 0f

                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Text(
                        text = "T1 静默续租倒计时: ${formatDurationShort(liveT1Rem)}",
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                    if (liveValidRem > 0) {
                        Text(
                            text = "租约有效: ${formatDurationShort(liveValidRem)}",
                            style = MaterialTheme.typography.labelMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
                Spacer(modifier = Modifier.height(6.dp))
                LinearProgressIndicator(
                    progress = { progress },
                    modifier = Modifier
                        .fillMaxWidth()
                        .height(6.dp)
                        .clip(RoundedCornerShape(50))
                )
            }

            Spacer(modifier = Modifier.height(14.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                FilledTonalButton(
                    onClick = { onRenew(item.ifname) },
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 6.dp),
                    modifier = Modifier.weight(1f)
                ) {
                    Text(
                        text = "立即续租",
                        fontSize = 12.sp,
                        maxLines = 1,
                        softWrap = false
                    )
                }
                OutlinedButton(
                    onClick = { onProbeRa(item.ifname) },
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 6.dp),
                    modifier = Modifier.weight(1f)
                ) {
                    Text(
                        text = "重探 RA",
                        fontSize = 12.sp,
                        maxLines = 1,
                        softWrap = false
                    )
                }
                if (item.addresses.isNotEmpty() || item.isBound) {
                    OutlinedButton(
                        onClick = { onRelease(item.ifname) },
                        contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)
                    ) {
                        Text(
                            text = "释放",
                            fontSize = 12.sp,
                            maxLines = 1,
                            softWrap = false
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun PhaseBadge(phase: String) {
    val (label, bg, fg) = when (phase) {
        "BOUND" -> Triple(
            "已绑定租约",
            MaterialTheme.colorScheme.primaryContainer,
            MaterialTheme.colorScheme.onPrimaryContainer
        )
        "STATELESS_BOUND" -> Triple(
            "无状态 DNS 就绪",
            MaterialTheme.colorScheme.secondaryContainer,
            MaterialTheme.colorScheme.onSecondaryContainer
        )
        "STANDBY_SLAAC" -> Triple(
            "SLAAC 零功耗待机",
            MaterialTheme.colorScheme.secondaryContainer,
            MaterialTheme.colorScheme.onSecondaryContainer
        )
        "DORMANT_NO_IPV6" -> Triple(
            "纯 IPv4 · 休眠",
            MaterialTheme.colorScheme.surfaceVariant,
            MaterialTheme.colorScheme.onSurfaceVariant
        )
        "DORMANT_NO_SERVER" -> Triple(
            "无服务端 · 休眠",
            MaterialTheme.colorScheme.surfaceVariant,
            MaterialTheme.colorScheme.onSurfaceVariant
        )
        "SOLICITING", "REQUESTING", "PROBING_RA", "STATELESS_INFO" -> Triple(
            "正在协商",
            MaterialTheme.colorScheme.tertiaryContainer,
            MaterialTheme.colorScheme.onTertiaryContainer
        )
        "RENEWING", "REBINDING" -> Triple(
            "正在续租",
            MaterialTheme.colorScheme.primaryContainer,
            MaterialTheme.colorScheme.onPrimaryContainer
        )
        "WAIT_LINK_LOCAL" -> Triple(
            "等待链路地址",
            MaterialTheme.colorScheme.surfaceVariant,
            MaterialTheme.colorScheme.onSurfaceVariant
        )
        else -> Triple(
            phase,
            MaterialTheme.colorScheme.surfaceVariant,
            MaterialTheme.colorScheme.onSurfaceVariant
        )
    }

    Surface(shape = RoundedCornerShape(50), color = bg) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelMedium,
            color = fg,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp)
        )
    }
}

@Composable
private fun FlagChip(text: String, highlighted: Boolean) {
    val bg = if (highlighted) {
        MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
    } else {
        MaterialTheme.colorScheme.surface.copy(alpha = 0.65f)
    }
    val fg = if (highlighted) {
        MaterialTheme.colorScheme.primary
    } else {
        MaterialTheme.colorScheme.onSurfaceVariant
    }
    Surface(shape = RoundedCornerShape(8.dp), color = bg) {
        Text(
            text = text,
            style = MaterialTheme.typography.labelMedium,
            color = fg,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp)
        )
    }
}

private fun transportDisplayName(transport: String): String = when (transport) {
    "WIFI" -> "Wi-Fi"
    "ETHERNET" -> "以太网 / USB"
    "CELLULAR" -> "蜂窝网络"
    else -> transport
}
