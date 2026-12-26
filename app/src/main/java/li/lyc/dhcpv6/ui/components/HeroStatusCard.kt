package li.lyc.dhcpv6.ui.components

import androidx.compose.animation.animateColorAsState
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import li.lyc.dhcpv6.model.DaemonSnapshot
import li.lyc.dhcpv6.model.PolicyConfig
import li.lyc.dhcpv6.model.RootStatus
import li.lyc.dhcpv6.ui.icons.KanoIcons

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun HeroStatusCard(
    policy: PolicyConfig,
    snapshot: DaemonSnapshot?,
    daemonConnected: Boolean,
    rootStatus: RootStatus,
    isTransitioning: Boolean,
    onToggleEnabled: (Boolean) -> Unit,
) {
    val boundCount = snapshot?.allBoundAddresses?.size ?: 0
    val slaacStandby = snapshot?.interfaces?.any { it.phase == "STANDBY_SLAAC" } == true
    val dormant = snapshot?.interfaces?.any { it.phase.startsWith("DORMANT") } == true
    val waitingLinkLocal = snapshot?.interfaces?.isNotEmpty() == true &&
        snapshot.interfaces.all { it.phase == "WAIT_LINK_LOCAL" || it.phase == "IDLE" }

    val containerColor by animateColorAsState(
        targetValue = when {
            !policy.enabled -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.65f)
            boundCount > 0 -> MaterialTheme.colorScheme.primaryContainer
            slaacStandby || dormant -> MaterialTheme.colorScheme.secondaryContainer
            else -> MaterialTheme.colorScheme.tertiaryContainer
        },
        label = "hero_bg"
    )

    val contentColor = when {
        !policy.enabled -> MaterialTheme.colorScheme.onSurface
        boundCount > 0 -> MaterialTheme.colorScheme.onPrimaryContainer
        slaacStandby || dormant -> MaterialTheme.colorScheme.onSecondaryContainer
        else -> MaterialTheme.colorScheme.onTertiaryContainer
    }

    val headline = when {
        isTransitioning -> "正在切换状态…"
        !policy.enabled -> "引擎已关闭"
        !daemonConnected || snapshot == null -> "正在连接引擎…"
        boundCount > 0 -> "已获 $boundCount 个 IPv6 地址"
        slaacStandby -> "智能待机 · SLAAC 就绪"
        dormant -> "省电休眠 · 无服务"
        snapshot.interfaces.isEmpty() -> "引擎已就绪 · 等待网络"
        waitingLinkLocal -> "等待链路地址就绪"
        else -> "正在协商 IPv6…"
    }

    val subline = when {
        !policy.enabled -> "零后台残留，网络保持系统原状"
        boundCount > 0 -> {
            val nextWake = snapshot?.nextWakeupSec ?: 0L
            "epoll 零轮询休眠中 · 下次续租: ${formatDurationShort(nextWake)}"
        }
        slaacStandby -> "RA M=0, O=0, A=1 · 0% CPU / 0 定时器"
        dormant -> "已停止多播探测，切网时由内核秒级唤醒"
        waitingLinkLocal -> "等待有效的 fe80:: 地址（若遇 DAD 冲突可重连 Wi-Fi）"
        else -> "基于内核事件驱动，不干扰 VPN 与双栈流量"
    }

    Card(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(26.dp),
        colors = CardDefaults.cardColors(
            containerColor = containerColor,
            contentColor = contentColor
        ),
        elevation = CardDefaults.cardElevation(defaultElevation = 0.dp)
    ) {
        Column(modifier = Modifier.padding(22.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(14.dp),
                    modifier = Modifier
                        .weight(1f)
                        .padding(end = 12.dp)
                ) {
                    Box(
                        modifier = Modifier
                            .size(48.dp)
                            .clip(CircleShape)
                            .background(contentColor.copy(alpha = 0.14f)),
                        contentAlignment = Alignment.Center
                    ) {
                        Icon(
                            imageVector = if (policy.enabled) KanoIcons.Bolt else KanoIcons.Shield,
                            contentDescription = null,
                            tint = contentColor,
                            modifier = Modifier.size(26.dp)
                        )
                    }
                    Column {
                        Text(
                            text = headline,
                            style = MaterialTheme.typography.titleMedium,
                            fontWeight = FontWeight.Bold
                        )
                        Spacer(modifier = Modifier.height(3.dp))
                        Text(
                            text = subline,
                            style = MaterialTheme.typography.bodyMedium,
                            color = contentColor.copy(alpha = 0.82f)
                        )
                    }
                }

                Switch(
                    checked = policy.enabled,
                    enabled = !isTransitioning,
                    onCheckedChange = onToggleEnabled
                )
            }

            Spacer(modifier = Modifier.height(16.dp))

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                MetricPill(
                    text = if (rootStatus.granted) "Root · ${rootStatus.providerName}" else rootStatus.providerName,
                    tint = contentColor
                )
                if (policy.enabled && daemonConnected && snapshot != null) {
                    MetricPill(
                        text = "PID ${snapshot.pid} · ${snapshot.rssKb} KB RAM",
                        tint = contentColor
                    )
                    MetricPill(
                        text = "累计唤醒 ${snapshot.timerWakeups} 次",
                        tint = contentColor
                    )
                    if (snapshot.firewallGuardActive) {
                        MetricPill(
                            text = "UDP 546 防火墙守护已生效",
                            tint = contentColor
                        )
                    }
                } else {
                    MetricPill(
                        text = "纯 Systemless 无损模式",
                        tint = contentColor
                    )
                }
            }
        }
    }
}

@Composable
private fun MetricPill(text: String, tint: androidx.compose.ui.graphics.Color) {
    Surface(
        shape = RoundedCornerShape(50),
        color = tint.copy(alpha = 0.12f)
    ) {
        Text(
            text = text,
            style = MaterialTheme.typography.labelMedium,
            color = tint,
            modifier = Modifier.padding(horizontal = 11.dp, vertical = 5.dp)
        )
    }
}

fun formatDurationShort(totalSeconds: Long): String {
    if (totalSeconds <= 0L) return "无定时 (零唤醒)"
    val h = totalSeconds / 3600
    val m = (totalSeconds % 3600) / 60
    val s = totalSeconds % 60
    return when {
        h > 0 -> "${h}h ${m}m"
        m > 0 -> "${m}m ${s}s"
        else -> "${s}s"
    }
}
