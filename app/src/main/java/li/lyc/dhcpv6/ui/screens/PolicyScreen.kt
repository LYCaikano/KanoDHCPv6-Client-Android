package li.lyc.dhcpv6.ui.screens

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import li.lyc.dhcpv6.model.AcquisitionStrategy
import li.lyc.dhcpv6.model.DnsIntegrationStrategy
import li.lyc.dhcpv6.model.DuidStrategy
import li.lyc.dhcpv6.model.PolicyConfig
import li.lyc.dhcpv6.ui.components.DuidEditorDialog
import li.lyc.dhcpv6.ui.theme.MonospaceFamily
import kotlin.math.roundToInt

@OptIn(ExperimentalLayoutApi::class, ExperimentalMaterial3Api::class)
@Composable
fun PolicyScreen(
    contentPadding: PaddingValues,
    policy: PolicyConfig,
    ignoringBatteryOpt: Boolean,
    onUpdatePolicy: ((PolicyConfig) -> PolicyConfig) -> Unit,
    onSaveCustomDuid: (String) -> Boolean,
    onRegenerateDuid: () -> Unit,
    onRequestBatteryExemption: () -> Unit,
    onEmergencyReset: () -> Unit,
) {
    var showDuidEditor by remember { mutableStateOf(false) }
    var showResetConfirm by remember { mutableStateOf(false) }

    if (showDuidEditor) {
        DuidEditorDialog(
            initialHex = policy.customDuidHex,
            onDismiss = { showDuidEditor = false },
            onSave = onSaveCustomDuid
        )
    }

    if (showResetConfirm) {
        AlertDialog(
            onDismissRequest = { showResetConfirm = false },
            title = { Text("确认执行无损回滚与清理？") },
            text = {
                Text("将立即向服务器发送 DHCPv6 RELEASE，移除所有由本应用分配的 IPv6 地址，清理带标签的防火墙/DNS 辅助规则并停止后台守护进程。系统原有 SLAAC 与 Wi-Fi 连接不受任何影响。")
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        showResetConfirm = false
                        onEmergencyReset()
                    }
                ) {
                    Text("立即无损清理", color = MaterialTheme.colorScheme.error)
                }
            },
            dismissButton = {
                TextButton(onClick = { showResetConfirm = false }) {
                    Text("取消")
                }
            }
        )
    }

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
        // 1. Acquisition Strategy
        item(key = "strategy") {
            SectionCard(title = "DHCPv6 协商策略") {
                StrategyRadioRow(
                    title = "智能无感模式（推荐）",
                    subtitle = "先解析路由通告 RA：M=1 获取有状态地址；M=0,O=1 获取无状态 DNS；普通 SLAAC 网络直接进入零功耗待机。",
                    selected = policy.strategy == AcquisitionStrategy.SMART_RA,
                    onClick = { onUpdatePolicy { it.copy(strategy = AcquisitionStrategy.SMART_RA) } }
                )
                StrategyRadioRow(
                    title = "强制有状态模式 (IA_NA)",
                    subtitle = "忽略 RA M 标志，始终在选定网络上尝试请求 DHCPv6 地址（适用于未正确设置 M=1 的路由器）。",
                    selected = policy.strategy == AcquisitionStrategy.ALWAYS_STATEFUL,
                    onClick = { onUpdatePolicy { it.copy(strategy = AcquisitionStrategy.ALWAYS_STATEFUL) } }
                )
                StrategyRadioRow(
                    title = "仅无状态配置模式 (Information-Request)",
                    subtitle = "不申请 IPv6 地址，仅通过 DHCPv6 请求 DNS 服务器与搜索域。",
                    selected = policy.strategy == AcquisitionStrategy.STATELESS_ONLY,
                    onClick = { onUpdatePolicy { it.copy(strategy = AcquisitionStrategy.STATELESS_ONLY) } }
                )

                if (policy.strategy == AcquisitionStrategy.SMART_RA) {
                    HorizontalDivider(modifier = Modifier.padding(vertical = 8.dp))
                    SettingSwitchRow(
                        title = "无 SLAAC 前缀时自动回退探测",
                        subtitle = "应对部分校园网交换机误配 M=0 且 A=0 的情况，自动执行有限次 DHCPv6 探测。",
                        checked = policy.fallbackWhenMissingSlaac,
                        onCheckedChange = { v -> onUpdatePolicy { it.copy(fallbackWhenMissingSlaac = v) } }
                    )
                }
            }
        }

        // 2. Target Transports
        item(key = "transports") {
            SectionCard(title = "生效网络范围与隔离保护") {
                SettingSwitchRow(
                    title = "Wi-Fi 无线局域网 (wlan*)",
                    subtitle = "校园网、企业网与家用路由器最常用场景。",
                    checked = policy.enableWifi,
                    onCheckedChange = { v -> onUpdatePolicy { it.copy(enableWifi = v) } }
                )
                SettingSwitchRow(
                    title = "以太网与 USB 共享网络 (eth* / rndis*)",
                    subtitle = "Type-C 扩展坞有线网卡或 USB 网络共享接口。",
                    checked = policy.enableEthernet,
                    onCheckedChange = { v -> onUpdatePolicy { it.copy(enableEthernet = v) } }
                )
                SettingSwitchRow(
                    title = "蜂窝移动数据 (rmnet* / ccmni*)",
                    subtitle = "默认关闭。运营商基带已原生通过 3GPP SLAAC 分配 IPv6，一般无需开启。",
                    checked = policy.enableCellular,
                    onCheckedChange = { v -> onUpdatePolicy { it.copy(enableCellular = v) } }
                )
            }
        }

        // 3. DUID & Privacy
        item(key = "duid") {
            SectionCard(title = "客户端标识 (DUID) 与抗追踪隐私") {
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    val modes = listOf(
                        DuidStrategy.UUID_V4 to "隐私 UUID (推荐)",
                        DuidStrategy.PRIVACY_PER_NETWORK to "按网络隔离隐私 DUID",
                        DuidStrategy.LLT to "标准 DUID-LLT",
                        DuidStrategy.LL to "链路层 DUID-LL",
                        DuidStrategy.CUSTOM_HEX to "自定义 Hex"
                    )
                    modes.forEach { (mode, label) ->
                        FilterChip(
                            selected = policy.duidStrategy == mode,
                            onClick = { onUpdatePolicy { it.copy(duidStrategy = mode) } },
                            label = { Text(label) }
                        )
                    }
                }
                Spacer(modifier = Modifier.height(8.dp))
                Text(
                    text = "当前基础 DUID: ${policy.customDuidHex}",
                    style = MaterialTheme.typography.labelMedium,
                    fontFamily = MonospaceFamily,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Spacer(modifier = Modifier.height(10.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(onClick = { showDuidEditor = true }) {
                        Text("编辑 / 查看详情")
                    }
                    OutlinedButton(onClick = onRegenerateDuid) {
                        Text("一键换新 DUID")
                    }
                }
            }
        }

        // 4. DNS, Power & Safety
        item(key = "advanced") {
            SectionCard(title = "DNS 协同、低功耗与系统安全") {
                Text(
                    text = "DHCPv6 DNS 协同策略",
                    style = MaterialTheme.typography.bodyMedium,
                    fontWeight = FontWeight.Medium
                )
                Spacer(modifier = Modifier.height(6.dp))
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    FilterChip(
                        selected = policy.dnsStrategy == DnsIntegrationStrategy.SMART_MERGE,
                        onClick = { onUpdatePolicy { it.copy(dnsStrategy = DnsIntegrationStrategy.SMART_MERGE) } },
                        label = { Text("智能补充 (推荐)") }
                    )
                    FilterChip(
                        selected = policy.dnsStrategy == DnsIntegrationStrategy.ALWAYS_MERGE,
                        onClick = { onUpdatePolicy { it.copy(dnsStrategy = DnsIntegrationStrategy.ALWAYS_MERGE) } },
                        label = { Text("始终合并") }
                    )
                    FilterChip(
                        selected = policy.dnsStrategy == DnsIntegrationStrategy.ADDRESS_ONLY,
                        onClick = { onUpdatePolicy { it.copy(dnsStrategy = DnsIntegrationStrategy.ADDRESS_ONLY) } },
                        label = { Text("仅获取地址 (不改 DNS)") }
                    )
                }

                HorizontalDivider(modifier = Modifier.padding(vertical = 10.dp))

                SettingSwitchRow(
                    title = "Rapid Commit 快速两步握手 (Option 14)",
                    subtitle = "在服务端支持时将 4 步交互缩短为 Solicit -> Reply 两步完成。",
                    checked = policy.rapidCommit,
                    onCheckedChange = { v -> onUpdatePolicy { it.copy(rapidCommit = v) } }
                )
                SettingSwitchRow(
                    title = "请求前缀委派 IA_PD (Option 25)",
                    subtitle = "向上游路由申请可向下游分配的 IPv6 子网前缀。",
                    checked = policy.requestPrefixDelegation,
                    onCheckedChange = { v -> onUpdatePolicy { it.copy(requestPrefixDelegation = v) } }
                )
                SettingSwitchRow(
                    title = "UDP 546 防火墙无损放行守护",
                    subtitle = "仅在运行期添加带 KanoDHCPv6_Guard 注释的链路本地入站规则，停止时精准移除。",
                    checked = policy.firewallGuard,
                    onCheckedChange = { v -> onUpdatePolicy { it.copy(firewallGuard = v) } }
                )
                SettingSwitchRow(
                    title = "开机自动启动 (支持锁屏前 Direct Boot)",
                    subtitle = "手机重启后自动在后台恢复无感 DHCPv6 守护。",
                    checked = policy.startOnBoot,
                    onCheckedChange = { v -> onUpdatePolicy { it.copy(startOnBoot = v) } }
                )

                Spacer(modifier = Modifier.height(10.dp))
                Text(
                    text = "无服务端进入省电休眠前的最大探测次数: ${policy.maxSolicitAttempts} 次",
                    style = MaterialTheme.typography.bodyMedium,
                    fontWeight = FontWeight.Medium
                )
                Text(
                    text = "达到上限后停止多播探测并进入省电休眠。",
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Slider(
                    value = policy.maxSolicitAttempts.toFloat(),
                    onValueChange = { v ->
                        onUpdatePolicy { it.copy(maxSolicitAttempts = v.roundToInt().coerceIn(3, 8)) }
                    },
                    valueRange = 3f..8f,
                    steps = 4
                )

                if (!ignoringBatteryOpt) {
                    Spacer(modifier = Modifier.height(6.dp))
                    OutlinedButton(
                        onClick = onRequestBatteryExemption,
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Text("授予电池优化豁免（提升开机与网络验证及时性）")
                    }
                }

                Spacer(modifier = Modifier.height(10.dp))
                OutlinedButton(
                    onClick = { showResetConfirm = true },
                    colors = ButtonDefaults.outlinedButtonColors(
                        contentColor = MaterialTheme.colorScheme.error
                    ),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Text("一键无损清理并回滚全部运行状态")
                }
            }
        }
    }
}

@Composable
private fun SectionCard(
    title: String,
    content: @Composable () -> Unit,
) {
    Card(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(22.dp),
        colors = CardDefaults.cardColors(
            containerColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.35f)
        )
    ) {
        Column(modifier = Modifier.padding(18.dp)) {
            Text(
                text = title,
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                color = MaterialTheme.colorScheme.primary
            )
            Spacer(modifier = Modifier.height(10.dp))
            content()
        }
    }
}

@Composable
private fun StrategyRadioRow(
    title: String,
    subtitle: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick)
            .padding(vertical = 8.dp),
        verticalAlignment = Alignment.Top
    ) {
        RadioButton(selected = selected, onClick = onClick)
        Column(modifier = Modifier.padding(start = 6.dp)) {
            Text(
                text = title,
                style = MaterialTheme.typography.bodyMedium,
                fontWeight = FontWeight.Medium
            )
            Text(
                text = subtitle,
                style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(top = 2.dp)
            )
        }
    }
}

@Composable
private fun SettingSwitchRow(
    title: String,
    subtitle: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable { onCheckedChange(!checked) }
            .padding(vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Column(modifier = Modifier.weight(1f).padding(end = 12.dp)) {
            Text(
                text = title,
                style = MaterialTheme.typography.bodyMedium,
                fontWeight = FontWeight.Medium
            )
            Text(
                text = subtitle,
                style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(top = 2.dp)
            )
        }
        Switch(checked = checked, onCheckedChange = onCheckedChange)
    }
}
