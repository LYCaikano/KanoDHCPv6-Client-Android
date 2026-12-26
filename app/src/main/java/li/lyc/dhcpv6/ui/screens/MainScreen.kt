package li.lyc.dhcpv6.ui.screens

import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import li.lyc.dhcpv6.service.Dhcpv6Coordinator
import li.lyc.dhcpv6.ui.icons.KanoIcons

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun MainScreen(
    coordinator: Dhcpv6Coordinator,
    onCopyText: (String, String) -> Unit,
    onRequestBatteryExemption: () -> Unit,
    onOpenGithub: () -> Unit,
) {
    val policy by coordinator.policy.collectAsState()
    val snapshot by coordinator.snapshot.collectAsState()
    val daemonConnected by coordinator.daemonConnected.collectAsState()
    val rootStatus by coordinator.rootStatus.collectAsState()
    val isTransitioning by coordinator.isTransitioning.collectAsState()

    val snackbarHostState = remember { SnackbarHostState() }
    var currentTab by rememberSaveable { mutableIntStateOf(0) }

    LaunchedEffect(coordinator) {
        coordinator.snackbarMessages.collect { msg ->
            snackbarHostState.showSnackbar(msg)
        }
    }

    Scaffold(
        topBar = {
            TopAppBar(
                title = {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text(
                            text = "KanoDHCPv6",
                            fontWeight = FontWeight.Bold
                        )
                        Spacer(modifier = Modifier.width(10.dp))
                        Surface(
                            shape = RoundedCornerShape(50),
                            color = if (rootStatus.granted) {
                                MaterialTheme.colorScheme.secondaryContainer
                            } else {
                                MaterialTheme.colorScheme.errorContainer
                            }
                        ) {
                            Text(
                                text = rootStatus.providerName,
                                style = MaterialTheme.typography.labelMedium,
                                color = if (rootStatus.granted) {
                                    MaterialTheme.colorScheme.onSecondaryContainer
                                } else {
                                    MaterialTheme.colorScheme.onErrorContainer
                                },
                                modifier = Modifier.padding(horizontal = 10.dp, vertical = 3.dp)
                            )
                        }
                    }
                },
                actions = {
                    IconButton(onClick = onOpenGithub) {
                        Icon(
                            imageVector = KanoIcons.Github,
                            contentDescription = "GitHub",
                            modifier = Modifier.size(22.dp)
                        )
                    }
                }
            )
        },
        snackbarHost = { SnackbarHost(hostState = snackbarHostState) },
        bottomBar = {
            NavigationBar {
                NavigationBarItem(
                    selected = currentTab == 0,
                    onClick = { currentTab = 0 },
                    icon = { Icon(KanoIcons.Bolt, contentDescription = "概览") },
                    label = { Text("概览") }
                )
                NavigationBarItem(
                    selected = currentTab == 1,
                    onClick = { currentTab = 1 },
                    icon = { Icon(KanoIcons.Tune, contentDescription = "策略与无损") },
                    label = { Text("策略与无损") }
                )
                NavigationBarItem(
                    selected = currentTab == 2,
                    onClick = { currentTab = 2 },
                    icon = { Icon(KanoIcons.Terminal, contentDescription = "诊断") },
                    label = { Text("诊断") }
                )
            }
        }
    ) { innerPadding ->
        when (currentTab) {
            0 -> OverviewScreen(
                contentPadding = innerPadding,
                policy = policy,
                snapshot = snapshot,
                daemonConnected = daemonConnected,
                rootStatus = rootStatus,
                isTransitioning = isTransitioning,
                onToggleEnabled = coordinator::setMasterEnabled,
                onCopyText = onCopyText,
                onRenew = coordinator::renewInterface,
                onProbeRa = coordinator::probeRa,
                onRelease = coordinator::releaseInterface
            )
            1 -> PolicyScreen(
                contentPadding = innerPadding,
                policy = policy,
                ignoringBatteryOpt = coordinator.isIgnoringBatteryOptimizations(),
                onUpdatePolicy = { transform -> coordinator.updatePolicy(transform = transform) },
                onSaveCustomDuid = coordinator::updateCustomDuid,
                onRegenerateDuid = coordinator::regenerateNewDuid,
                onRequestBatteryExemption = onRequestBatteryExemption,
                onEmergencyReset = coordinator::emergencyZeroResidueReset
            )
            else -> DiagnosticsScreen(
                contentPadding = innerPadding,
                policy = policy,
                snapshot = snapshot,
                rootStatus = rootStatus,
                onToggleLogs = { enabled -> coordinator.updatePolicy { it.copy(enableLogs = enabled) } },
                onCopyReport = { report -> onCopyText("诊断报告", report) },
                onClearLogs = coordinator::clearLogs
            )
        }
    }
}
