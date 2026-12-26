package li.lyc.dhcpv6.root

import android.net.LocalSocket
import android.net.LocalSocketAddress
import android.os.SystemClock
import li.lyc.dhcpv6.model.DaemonSnapshot
import li.lyc.dhcpv6.model.PolicyConfig
import li.lyc.dhcpv6.util.JsonCodec
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import java.io.BufferedReader
import java.io.Closeable
import java.io.File
import java.io.InputStreamReader
import java.io.OutputStream
import java.nio.charset.StandardCharsets

/**
 * Event-driven IPC client connecting to `dhcpv6d.sock`.
 *
 * Fast path: Direct unprivileged `LocalSocket` connection (< 0.5ms, zero `su` spawns!).
 * Fallback path: Single persistent `su` stdio proxy (`libdhcpv6d.so --client <sock>`)
 * for custom kernel-root environments with strict SELinux `unix_stream_socket connectto` policies.
 */
class DaemonIpcClient(
    private val scope: CoroutineScope,
    private val socketPathProvider: () -> String,
    private val binaryPathProvider: () -> String,
) {
    private interface Transport : Closeable {
        val reader: BufferedReader
        val output: OutputStream
    }

    private val _snapshot = MutableStateFlow<DaemonSnapshot?>(null)
    val snapshot: StateFlow<DaemonSnapshot?> = _snapshot.asStateFlow()

    private val _connected = MutableStateFlow(false)
    val connected: StateFlow<Boolean> = _connected.asStateFlow()

    private val writeMutex = Mutex()
    private val wakeSignal = Channel<Unit>(Channel.CONFLATED)
    private var activeTransport: Transport? = null
    private var subscribeJob: Job? = null

    fun clearSnapshot() {
        _connected.value = false
        _snapshot.value = null
    }

    fun reconnectNow() {
        if (subscribeJob?.isActive != true) {
            startSubscription()
        } else {
            wakeSignal.trySend(Unit)
            val live = activeTransport
            if (live != null && _connected.value) {
                scope.launch(Dispatchers.IO) {
                    runCatching { sendRawLocked(live, """{"cmd":"get_status"}""") }
                }
            }
        }
    }

    fun startSubscription() {
        if (subscribeJob?.isActive == true) {
            wakeSignal.trySend(Unit)
            return
        }
        subscribeJob = scope.launch(Dispatchers.IO) {
            var failBackoffMs = 500L
            while (isActive) {
                val sockFile = File(socketPathProvider())
                if (!sockFile.exists()) {
                    _connected.value = false
                    _snapshot.value = null
                    val woken = withTimeoutOrNull(failBackoffMs) { wakeSignal.receive() } != null
                    failBackoffMs = if (woken) 300L else (failBackoffMs * 2).coerceAtMost(3000L)
                    continue
                }
                val transport = openTransport(sockFile.absolutePath)
                if (transport == null) {
                    _connected.value = false
                    _snapshot.value = null
                    val woken = withTimeoutOrNull(failBackoffMs) { wakeSignal.receive() } != null
                    failBackoffMs = if (woken) 300L else (failBackoffMs * 2).coerceAtMost(5000L)
                    continue
                }
                activeTransport = transport
                var verifiedLive = false
                try {
                    sendRawLocked(transport, """{"cmd":"subscribe"}""")
                    while (isActive) {
                        val line = transport.reader.readLine() ?: break
                        val parsed = DaemonSnapshot.fromJsonLine(line, SystemClock.elapsedRealtime())
                        if (parsed != null) {
                            if (!verifiedLive) {
                                verifiedLive = true
                                failBackoffMs = 500L
                                _connected.value = true
                            }
                            _snapshot.value = parsed
                        }
                    }
                } catch (_: Exception) {
                } finally {
                    _connected.value = false
                    if (verifiedLive) {
                        _snapshot.value = null
                    }
                    writeMutex.withLock {
                        if (activeTransport === transport) activeTransport = null
                    }
                    runCatching { transport.close() }
                }
                if (verifiedLive) {
                    withTimeoutOrNull(600L) { wakeSignal.receive() }
                } else {
                    val woken = withTimeoutOrNull(failBackoffMs) { wakeSignal.receive() } != null
                    failBackoffMs = if (woken) 300L else (failBackoffMs * 2).coerceAtMost(5000L)
                }
            }
        }
    }

    fun stopSubscription() {
        subscribeJob?.cancel()
        subscribeJob = null
        val t = activeTransport
        activeTransport = null
        _connected.value = false
        _snapshot.value = null
        runCatching { t?.close() }
    }

    suspend fun sendCommand(payload: Map<String, Any?>): Boolean = withContext(Dispatchers.IO) {
        val json = JsonCodec.buildFlatObject(payload.entries.map { it.key to it.value })
        val live = activeTransport
        if (live != null) {
            val sent = runCatching { sendRawLocked(live, json) }.isSuccess
            if (sent) return@withContext true
        }
        // One-shot command socket if subscription stream isn't open yet
        val sockPath = socketPathProvider()
        val oneShot = openTransport(sockPath) ?: return@withContext false
        try {
            sendRawLocked(oneShot, json)
            val reply = oneShot.reader.readLine()
            if (reply != null) {
                DaemonSnapshot.fromJsonLine(reply, SystemClock.elapsedRealtime())?.let {
                    _snapshot.value = it
                }
            }
            true
        } catch (_: Exception) {
            false
        } finally {
            runCatching { oneShot.close() }
        }
    }

    suspend fun pushPolicy(policy: PolicyConfig, regenerateDuid: Boolean = false): Boolean =
        sendCommand(
            linkedMapOf(
                "cmd" to "update_policy",
                "enabled" to policy.enabled,
                "mode" to policy.strategy.wireCode,
                "fallback_slaac" to policy.fallbackWhenMissingSlaac,
                "wifi" to policy.enableWifi,
                "ethernet" to policy.enableEthernet,
                "cellular" to policy.enableCellular,
                "rapid_commit" to policy.rapidCommit,
                "request_pd" to policy.requestPrefixDelegation,
                "firewall_guard" to policy.firewallGuard,
                "enable_logs" to policy.enableLogs,
                "max_solicit" to policy.maxSolicitAttempts,
                "duid_mode" to policy.duidStrategy.wireCode,
                "base_duid" to policy.customDuidHex.ifBlank { null },
                "regenerate_duid" to if (regenerateDuid) true else null,
            )
        )

    private suspend fun sendRawLocked(transport: Transport, jsonLine: String) {
        writeMutex.withLock {
            transport.output.write((jsonLine + "\n").toByteArray(StandardCharsets.UTF_8))
            transport.output.flush()
        }
    }

    private fun openTransport(sockPath: String): Transport? {
        // 1. Primary zero-su LocalSocket fast path
        var localError: Throwable? = null
        runCatching {
            val ls = LocalSocket(LocalSocket.SOCKET_STREAM)
            ls.connect(LocalSocketAddress(sockPath, LocalSocketAddress.Namespace.FILESYSTEM))
            return object : Transport {
                override val reader = BufferedReader(InputStreamReader(ls.inputStream, StandardCharsets.UTF_8))
                override val output: OutputStream = ls.outputStream
                override fun close() {
                    runCatching { ls.shutdownInput() }
                    runCatching { ls.shutdownOutput() }
                    runCatching { ls.close() }
                }
            }
        }.onFailure { localError = it }

        // Only spawn the su stdio proxy fallback when SELinux/permissions deny LocalSocket access.
        // Never spawn su on ECONNREFUSED/ENOENT (stale socket file when daemon is stopped).
        val msg = localError?.message.orEmpty()
        val isPermissionDenied = localError is SecurityException ||
            msg.contains("EACCES", ignoreCase = true) ||
            msg.contains("EPERM", ignoreCase = true) ||
            msg.contains("Permission denied", ignoreCase = true)
        if (!isPermissionDenied) {
            return null
        }

        // 2. SELinux fallback: persistent single su stdio client proxy
        return runCatching {
            val bin = binaryPathProvider()
            val proc = ProcessBuilder("su", "-c", "'$bin' --client '$sockPath'").start()
            object : Transport {
                override val reader = BufferedReader(InputStreamReader(proc.inputStream, StandardCharsets.UTF_8))
                override val output: OutputStream = proc.outputStream
                override fun close() {
                    runCatching { proc.outputStream.close() }
                    runCatching { proc.destroy() }
                }
            }
        }.getOrNull()
    }
}
