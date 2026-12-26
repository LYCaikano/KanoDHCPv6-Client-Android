package li.lyc.dhcpv6.service

import android.os.Build
import android.service.quicksettings.Tile
import android.service.quicksettings.TileService
import li.lyc.dhcpv6.KanoApp
import li.lyc.dhcpv6.R
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.launch

class KanoTileService : TileService() {
    private var scope: CoroutineScope? = null
    private var collectJob: Job? = null

    private val coordinator: Dhcpv6Coordinator
        get() = (application as KanoApp).coordinator

    override fun onStartListening() {
        super.onStartListening()
        val tileScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
        scope = tileScope
        collectJob = tileScope.launch {
            combine(
                coordinator.policy,
                coordinator.snapshot,
                coordinator.daemonConnected
            ) { policy, snap, connected ->
                Triple(policy, snap, connected)
            }.collect { (policy, snap, connected) ->
                val tile = qsTile ?: return@collect
                val active = policy.enabled
                tile.state = if (active) Tile.STATE_ACTIVE else Tile.STATE_INACTIVE
                tile.label = getString(R.string.app_name)

                val subtitleText = when {
                    !active -> getString(R.string.tile_stopped)
                    !connected || snap == null -> getString(R.string.tile_starting)
                    snap.allBoundAddresses.isNotEmpty() -> {
                        val firstIp = snap.allBoundAddresses.first().second
                        "IPv6 · ${abbreviateIpv6(firstIp)}"
                    }
                    snap.interfaces.any { it.phase == "STANDBY_SLAAC" } -> getString(R.string.tile_slaac_standby)
                    snap.interfaces.any { it.phase.startsWith("DORMANT") } -> getString(R.string.tile_dormant)
                    else -> getString(R.string.tile_probing)
                }

                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    tile.subtitle = subtitleText
                } else {
                    tile.label = if (active) subtitleText else getString(R.string.app_name)
                }
                tile.updateTile()
            }
        }
    }

    override fun onStopListening() {
        collectJob?.cancel()
        scope?.cancel()
        scope = null
        super.onStopListening()
    }

    override fun onClick() {
        super.onClick()
        val currentlyEnabled = coordinator.policy.value.enabled
        coordinator.setMasterEnabled(!currentlyEnabled)
    }

    private fun abbreviateIpv6(ip: String): String {
        if (ip.length <= 18) return ip
        return "${ip.take(9)}…${ip.takeLast(6)}"
    }
}
