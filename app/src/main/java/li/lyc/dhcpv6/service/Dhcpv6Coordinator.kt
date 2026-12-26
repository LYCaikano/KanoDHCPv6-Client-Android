package li.lyc.dhcpv6.service

import android.content.ComponentName
import android.content.Context
import android.net.wifi.WifiManager
import android.os.Build
import android.os.PowerManager
import android.service.quicksettings.TileService
import li.lyc.dhcpv6.data.PolicyStore
import li.lyc.dhcpv6.model.DaemonSnapshot
import li.lyc.dhcpv6.model.PolicyConfig
import li.lyc.dhcpv6.model.RootStatus
import li.lyc.dhcpv6.protocol.DuidCodec
import li.lyc.dhcpv6.root.DaemonIpcClient
import li.lyc.dhcpv6.root.DaemonLauncher
import li.lyc.dhcpv6.root.RootDnsBridge
import li.lyc.dhcpv6.root.RootEnvironment
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import java.io.File

class Dhcpv6Coordinator(private val appContext: Context) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

    val policyStore = PolicyStore(appContext)

    private var cachedBinaryPath: String = DaemonLauncher.resolveCandidateBinaryPath(appContext)

    val ipcClient = DaemonIpcClient(
        scope = scope,
        socketPathProvider = { "${policyStore.workDirPath}/dhcpv6d.sock" },
        binaryPathProvider = { cachedBinaryPath }
    )

    private val dnsBridge = RootDnsBridge(appContext, scope)

    private val multicastLock: WifiManager.MulticastLock? by lazy {
        appContext.applicationContext.getSystemService(WifiManager::class.java)
            ?.createMulticastLock("KanoDHCPv6_Negotiation")
            ?.apply { setReferenceCounted(false) }
    }
    private var multicastReleaseJob: Job? = null

    private val _rootStatus = MutableStateFlow(RootStatus())
    val rootStatus: StateFlow<RootStatus> = _rootStatus.asStateFlow()

    private val _isTransitioning = MutableStateFlow(false)
    val isTransitioning: StateFlow<Boolean> = _isTransitioning.asStateFlow()

    private val _snackbarMessages = MutableSharedFlow<String>(extraBufferCapacity = 8)
    val snackbarMessages: SharedFlow<String> = _snackbarMessages.asSharedFlow()

    val policy: StateFlow<PolicyConfig> get() = policyStore.policy
    val snapshot: StateFlow<DaemonSnapshot?> get() = ipcClient.snapshot
    val daemonConnected: StateFlow<Boolean> get() = ipcClient.connected

    fun initialize() {
        dnsBridge.startObserving()
        ipcClient.startSubscription()

        scope.launch {
            ipcClient.snapshot.collect { snap ->
                if (snap != null) {
                    // Hot-upgrade daemon if an older binary version is running
                    if (snap.version.isNotBlank() && snap.version != DaemonLauncher.EXPECTED_DAEMON_VERSION) {
                        ipcClient.sendCommand(mapOf("cmd" to "shutdown"))
                        delay(250)
                        if (policy.value.enabled) {
                            startEngineInternal()
                        }
                    } else {
                        updateTransientMulticastLock(snap)
                        dnsBridge.onDaemonSnapshot(snap, policy.value)
                    }
                } else {
                    releaseTransientMulticastLock()
                }
                refreshQuickSettingsTile()
            }
        }

        scope.launch {
            refreshRootStatus()
            if (policy.value.enabled && !File("${policyStore.workDirPath}/dhcpv6d.sock").exists()) {
                startEngineInternal()
            }
        }
    }

    fun onAppResumed() {
        ipcClient.reconnectNow()
        scope.launch {
            if (!_rootStatus.value.granted) {
                val refreshed = refreshRootStatus()
                if (refreshed.granted && policy.value.enabled && !daemonConnected.value) {
                    startEngineInternal()
                }
            } else if (policy.value.enabled && !daemonConnected.value &&
                !File("${policyStore.workDirPath}/dhcpv6d.sock").exists() && !_isTransitioning.value
            ) {
                startEngineInternal()
            }
        }
    }

    suspend fun refreshRootStatus(): RootStatus {
        val status = RootEnvironment.probeRootStatus()
        _rootStatus.value = status
        return status
    }

    fun setMasterEnabled(enable: Boolean) {
        scope.launch {
            if (_isTransitioning.value) return@launch
            _isTransitioning.value = true
            try {
                if (enable) {
                    val root = if (_rootStatus.value.checked && _rootStatus.value.granted) {
                        _rootStatus.value
                    } else {
                        refreshRootStatus()
                    }
                    if (!root.granted) {
                        _snackbarMessages.tryEmit("未获取到 Root 权限，请在 Magisk / KernelSU / APatch 中授权")
                        policyStore.update { it.copy(enabled = false) }
                        return@launch
                    }
                    policyStore.update { it.copy(enabled = true) }
                    BootReceiver.setComponentEnabled(appContext, policy.value.startOnBoot)
                    startEngineInternal()
                } else {
                    releaseTransientMulticastLock()
                    policyStore.update { it.copy(enabled = false) }
                    ipcClient.sendCommand(mapOf("cmd" to "shutdown"))
                    ipcClient.clearSnapshot()
                    dnsBridge.rollbackAllDnsAdjustments()
                    _snackbarMessages.tryEmit("已释放 DHCPv6 租约并退出后台守护进程（零残留）")
                }
            } finally {
                _isTransitioning.value = false
                refreshQuickSettingsTile()
            }
        }
    }

    fun updatePolicy(regenerateDuid: Boolean = false, transform: (PolicyConfig) -> PolicyConfig) {
        scope.launch {
            val updated = policyStore.update(transform)
            BootReceiver.setComponentEnabled(appContext, updated.enabled && updated.startOnBoot)
            if (updated.enabled) {
                if (!daemonConnected.value) {
                    startEngineInternal()
                } else {
                    ipcClient.pushPolicy(updated, regenerateDuid = regenerateDuid)
                }
            }
        }
    }

    fun updateCustomDuid(newHex: String): Boolean {
        val inspection = DuidCodec.inspect(newHex)
        if (!inspection.valid) {
            _snackbarMessages.tryEmit(inspection.summary)
            return false
        }
        updatePolicy { it.copy(customDuidHex = inspection.normalizedHex) }
        _snackbarMessages.tryEmit("已更新 DUID (${inspection.typeLabel})")
        return true
    }

    fun regenerateNewDuid() {
        val fresh = DuidCodec.generateUuidDuid()
        updatePolicy(regenerateDuid = true) { it.copy(customDuidHex = fresh) }
        _snackbarMessages.tryEmit("已重新生成随机隐私 DUID")
    }

    fun renewInterface(ifname: String = "all") {
        scope.launch {
            val snap = ipcClient.snapshot.value
            val targets = snap?.interfaces?.filter { ifname == "all" || it.ifname == ifname }.orEmpty()
            if (snap != null && targets.isNotEmpty() && targets.all { it.linkLocal.isBlank() }) {
                _snackbarMessages.tryEmit("网卡正在等待有效的 fe80:: 链路地址（若遇 DAD 冲突可重连 Wi-Fi）")
                return@launch
            }
            if (!ipcClient.sendCommand(mapOf("cmd" to "renew", "ifname" to ifname))) {
                _snackbarMessages.tryEmit("守护进程未运行，请先开启引擎")
            } else {
                acquireTransientMulticastLock(12_000L)
                _snackbarMessages.tryEmit(if (ifname == "all") "已触发全接口续租" else "已触发 $ifname 立即续租")
            }
        }
    }

    fun probeRa(ifname: String = "all") {
        scope.launch {
            val snap = ipcClient.snapshot.value
            val targets = snap?.interfaces?.filter { ifname == "all" || it.ifname == ifname }.orEmpty()
            if (snap != null && targets.isNotEmpty() && targets.all { it.linkLocal.isBlank() }) {
                _snackbarMessages.tryEmit("网卡尚无有效 fe80:: 链路地址，暂无法发送 RS（可尝试重连 Wi-Fi）")
                return@launch
            }
            acquireTransientMulticastLock(10_000L)
            if (ipcClient.sendCommand(mapOf("cmd" to "probe_ra", "ifname" to ifname))) {
                _snackbarMessages.tryEmit("已发送 ICMPv6 路由通告探测 (RS)")
            }
        }
    }

    fun releaseInterface(ifname: String) {
        scope.launch {
            if (ipcClient.sendCommand(mapOf("cmd" to "release", "ifname" to ifname))) {
                _snackbarMessages.tryEmit("已优雅释放 $ifname 的 DHCPv6 地址")
            }
        }
    }

    fun clearLogs() {
        scope.launch {
            ipcClient.sendCommand(mapOf("cmd" to "clear_logs"))
        }
    }

    fun emergencyZeroResidueReset() {
        scope.launch {
            _isTransitioning.value = true
            try {
                policyStore.update { it.copy(enabled = false) }
                ipcClient.sendCommand(mapOf("cmd" to "emergency_clean"))
                ipcClient.sendCommand(mapOf("cmd" to "shutdown"))
                dnsBridge.rollbackAllDnsAdjustments()
                val bin = cachedBinaryPath
                val workDir = policyStore.workDirPath
                RootEnvironment.runSuScript("'$bin' --cleanup --work-dir '$workDir' 2>/dev/null || true", 5L)
                _snackbarMessages.tryEmit("已完成无损清理：所有托管 IPv6 地址、DNS 与防火墙规则均已回滚")
            } finally {
                _isTransitioning.value = false
                refreshQuickSettingsTile()
            }
        }
    }

    fun ensureStartedOnBoot() {
        scope.launch {
            val current = policy.value
            if (!current.enabled || !current.startOnBoot) return@launch
            val root = refreshRootStatus()
            if (root.granted) {
                startEngineInternal()
            }
        }
    }

    fun isIgnoringBatteryOptimizations(): Boolean {
        val pm = appContext.getSystemService(PowerManager::class.java) ?: return true
        return pm.isIgnoringBatteryOptimizations(appContext.packageName)
    }

    private suspend fun startEngineInternal() {
        // Hold temporary Wi-Fi multicast lock strictly during initial RA/DHCPv6 negotiation window
        // so already-connected Wi-Fi interfaces with hardware APF multicast filters receive RA/Reply packets.
        acquireTransientMulticastLock(15_000L)
        val launchRes = DaemonLauncher.ensureDaemonRunning(appContext, policyStore)
        launchRes.onSuccess { binPath ->
            cachedBinaryPath = binPath
            repeat(12) {
                if (File("${policyStore.workDirPath}/dhcpv6d.sock").exists()) return@repeat
                delay(30)
            }
            ipcClient.reconnectNow()
            ipcClient.pushPolicy(policy.value)
        }.onFailure { err ->
            releaseTransientMulticastLock()
            policyStore.update { it.copy(enabled = false) }
            _snackbarMessages.tryEmit(err.message ?: "启动守护进程失败")
        }
    }

    private fun updateTransientMulticastLock(snap: DaemonSnapshot) {
        val negotiating = snap.interfaces.any { iface ->
            iface.phase == "PROBING_RA" ||
                iface.phase == "SOLICITING" ||
                iface.phase == "REQUESTING" ||
                iface.phase == "STATELESS_INFO" ||
                iface.phase == "RENEWING" ||
                iface.phase == "REBINDING"
        }
        if (negotiating) {
            acquireTransientMulticastLock(15_000L)
        } else {
            releaseTransientMulticastLock()
        }
    }

    private fun acquireTransientMulticastLock(maxHoldMs: Long) {
        runCatching {
            if (multicastLock?.isHeld == false) {
                multicastLock?.acquire()
            }
        }
        multicastReleaseJob?.cancel()
        multicastReleaseJob = scope.launch {
            delay(maxHoldMs)
            releaseTransientMulticastLock()
        }
    }

    private fun releaseTransientMulticastLock() {
        multicastReleaseJob?.cancel()
        multicastReleaseJob = null
        runCatching {
            if (multicastLock?.isHeld == true) {
                multicastLock?.release()
            }
        }
    }

    private fun refreshQuickSettingsTile() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            runCatching {
                TileService.requestListeningState(
                    appContext,
                    ComponentName(appContext, KanoTileService::class.java)
                )
            }
        }
    }
}
