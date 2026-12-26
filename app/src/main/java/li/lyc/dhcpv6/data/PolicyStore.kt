package li.lyc.dhcpv6.data

import android.content.Context
import android.os.Build
import li.lyc.dhcpv6.model.AcquisitionStrategy
import li.lyc.dhcpv6.model.DnsIntegrationStrategy
import li.lyc.dhcpv6.model.DuidStrategy
import li.lyc.dhcpv6.model.PolicyConfig
import li.lyc.dhcpv6.protocol.DuidCodec
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Direct-Boot-aware preference repository backed by DeviceProtectedStorageContext
 * so early boot startup (LOCKED_BOOT_COMPLETED) works seamlessly before screen unlock.
 */
class PolicyStore(context: Context) {
    private val storageContext: Context =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            context.createDeviceProtectedStorageContext()
        } else {
            context
        }

    private val prefs = storageContext.getSharedPreferences("kano_dhcpv6_policy", Context.MODE_PRIVATE)

    private val _policy = MutableStateFlow(loadFromPrefs())
    val policy: StateFlow<PolicyConfig> = _policy.asStateFlow()

    val workDirPath: String
        get() = storageContext.noBackupFilesDir.absolutePath

    val deDataDirPath: String
        get() = storageContext.dataDir.absolutePath

    private fun loadFromPrefs(): PolicyConfig {
        var storedDuid = prefs.getString(KEY_CUSTOM_DUID, null).orEmpty()
        if (storedDuid.isBlank() || DuidCodec.parseHex(storedDuid) == null) {
            storedDuid = DuidCodec.generateUuidDuid()
            prefs.edit().putString(KEY_CUSTOM_DUID, storedDuid).apply()
        }
        return PolicyConfig(
            enabled = prefs.getBoolean(KEY_ENABLED, false),
            strategy = AcquisitionStrategy.fromCode(prefs.getInt(KEY_STRATEGY, 0)),
            fallbackWhenMissingSlaac = prefs.getBoolean(KEY_FALLBACK_SLAAC, true),
            enableWifi = prefs.getBoolean(KEY_WIFI, true),
            enableEthernet = prefs.getBoolean(KEY_ETHERNET, true),
            enableCellular = prefs.getBoolean(KEY_CELLULAR, false),
            rapidCommit = prefs.getBoolean(KEY_RAPID_COMMIT, true),
            requestPrefixDelegation = prefs.getBoolean(KEY_REQUEST_PD, false),
            firewallGuard = prefs.getBoolean(KEY_FIREWALL_GUARD, true),
            dnsStrategy = DnsIntegrationStrategy.fromCode(prefs.getInt(KEY_DNS_STRATEGY, 0)),
            maxSolicitAttempts = prefs.getInt(KEY_MAX_SOLICIT, 5).coerceIn(2, 10),
            duidStrategy = DuidStrategy.fromCode(prefs.getInt(KEY_DUID_STRATEGY, 0)),
            customDuidHex = storedDuid,
            startOnBoot = prefs.getBoolean(KEY_START_ON_BOOT, true),
            enableLogs = prefs.getBoolean(KEY_ENABLE_LOGS, false),
        )
    }

    fun update(transform: (PolicyConfig) -> PolicyConfig): PolicyConfig {
        val next = transform(_policy.value)
        prefs.edit()
            .putBoolean(KEY_ENABLED, next.enabled)
            .putInt(KEY_STRATEGY, next.strategy.wireCode)
            .putBoolean(KEY_FALLBACK_SLAAC, next.fallbackWhenMissingSlaac)
            .putBoolean(KEY_WIFI, next.enableWifi)
            .putBoolean(KEY_ETHERNET, next.enableEthernet)
            .putBoolean(KEY_CELLULAR, next.enableCellular)
            .putBoolean(KEY_RAPID_COMMIT, next.rapidCommit)
            .putBoolean(KEY_REQUEST_PD, next.requestPrefixDelegation)
            .putBoolean(KEY_FIREWALL_GUARD, next.firewallGuard)
            .putInt(KEY_DNS_STRATEGY, next.dnsStrategy.code)
            .putInt(KEY_MAX_SOLICIT, next.maxSolicitAttempts.coerceIn(2, 10))
            .putInt(KEY_DUID_STRATEGY, next.duidStrategy.wireCode)
            .putString(KEY_CUSTOM_DUID, next.customDuidHex)
            .putBoolean(KEY_START_ON_BOOT, next.startOnBoot)
            .putBoolean(KEY_ENABLE_LOGS, next.enableLogs)
            .apply()
        _policy.value = next
        return next
    }

    companion object {
        private const val KEY_ENABLED = "enabled"
        private const val KEY_STRATEGY = "strategy"
        private const val KEY_FALLBACK_SLAAC = "fallback_slaac"
        private const val KEY_WIFI = "enable_wifi"
        private const val KEY_ETHERNET = "enable_ethernet"
        private const val KEY_CELLULAR = "enable_cellular"
        private const val KEY_RAPID_COMMIT = "rapid_commit"
        private const val KEY_REQUEST_PD = "request_pd"
        private const val KEY_FIREWALL_GUARD = "firewall_guard"
        private const val KEY_DNS_STRATEGY = "dns_strategy"
        private const val KEY_MAX_SOLICIT = "max_solicit"
        private const val KEY_DUID_STRATEGY = "duid_strategy"
        private const val KEY_CUSTOM_DUID = "custom_duid"
        private const val KEY_START_ON_BOOT = "start_on_boot"
        private const val KEY_ENABLE_LOGS = "enable_logs"
    }
}
