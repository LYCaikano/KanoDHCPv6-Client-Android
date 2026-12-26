package li.lyc.dhcpv6.root

import android.content.Context
import android.net.ConnectivityManager
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import li.lyc.dhcpv6.model.DaemonSnapshot
import li.lyc.dhcpv6.model.DnsIntegrationStrategy
import li.lyc.dhcpv6.model.PolicyConfig
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import java.net.Inet6Address
import java.util.concurrent.ConcurrentHashMap

/**
 * Coordinates non-destructive Android framework integration when a DHCPv6 lease binds:
 * 1. Calls `ConnectivityManager.reportNetworkConnectivity(network, true)` once per new lease
 *    so Android's `NetworkMonitor` immediately validates IPv6 connectivity.
 * 2. Optionally supplements DHCPv6 DNS servers into Android's `DnsResolver` (preserving existing
 *    IPv4/SLAAC DNS servers and never modifying `/system` files).
 */
class RootDnsBridge(
    context: Context,
    private val scope: CoroutineScope,
) {
    private val cm = context.getSystemService(ConnectivityManager::class.java)
    private val activeNetworks = ConcurrentHashMap<Network, LinkProperties>()
    private val lastValidatedLeaseKey = ConcurrentHashMap<String, String>()
    private val injectedDnsByIface = ConcurrentHashMap<String, List<String>>()

    private var callbackRegistered = false

    private val networkCallback = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) {
            cm?.getLinkProperties(network)?.let { activeNetworks[network] = it }
        }

        override fun onLinkPropertiesChanged(network: Network, linkProperties: LinkProperties) {
            activeNetworks[network] = linkProperties
        }

        override fun onLost(network: Network) {
            val removed = activeNetworks.remove(network)
            removed?.interfaceName?.let { ifname ->
                lastValidatedLeaseKey.remove(ifname)
                if (injectedDnsByIface.remove(ifname) != null) {
                    scope.launch(Dispatchers.IO) { clearTaggedDnsRedirect(ifname) }
                }
            }
        }
    }

    fun startObserving() {
        if (callbackRegistered || cm == null) return
        val req = NetworkRequest.Builder()
            .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
            .build()
        runCatching {
            cm.registerNetworkCallback(req, networkCallback)
            callbackRegistered = true
        }
    }

    fun stopObserving() {
        if (callbackRegistered && cm != null) {
            runCatching { cm.unregisterNetworkCallback(networkCallback) }
            callbackRegistered = false
        }
        activeNetworks.clear()
        lastValidatedLeaseKey.clear()
    }

    fun onDaemonSnapshot(snapshot: DaemonSnapshot, policy: PolicyConfig) {
        if (cm == null) return
        for (iface in snapshot.interfaces) {
            if (!iface.isBound) {
                if (injectedDnsByIface.remove(iface.ifname) != null) {
                    scope.launch(Dispatchers.IO) { clearTaggedDnsRedirect(iface.ifname) }
                }
                continue
            }

            val entry = activeNetworks.entries.firstOrNull { it.value.interfaceName == iface.ifname } ?: continue
            val network = entry.key
            val lp = entry.value

            val leaseKey = "${iface.addresses.joinToString { it.ip }}|${iface.dnsServers.joinToString()}"
            if (lastValidatedLeaseKey.put(iface.ifname, leaseKey) != leaseKey) {
                // Trigger a single clean Android NetworkMonitor validation probe
                runCatching { cm.reportNetworkConnectivity(network, true) }
            }

            // Scoped non-destructive DNS handling
            if (policy.dnsStrategy == DnsIntegrationStrategy.ADDRESS_ONLY || iface.dnsServers.isEmpty()) {
                if (injectedDnsByIface.remove(iface.ifname) != null) {
                    scope.launch(Dispatchers.IO) { clearTaggedDnsRedirect(iface.ifname) }
                }
                continue
            }

            val existingDns = lp.dnsServers
            val hasGlobalIpv6Dns = existingDns.any { it is Inet6Address && !it.isLinkLocalAddress }
            val shouldSupplement = when (policy.dnsStrategy) {
                DnsIntegrationStrategy.ALWAYS_MERGE -> true
                DnsIntegrationStrategy.SMART_MERGE -> existingDns.isEmpty() || !hasGlobalIpv6Dns
                DnsIntegrationStrategy.ADDRESS_ONLY -> false
            }

            if (shouldSupplement && injectedDnsByIface[iface.ifname] != iface.dnsServers) {
                injectedDnsByIface[iface.ifname] = iface.dnsServers
                val netId = resolveNetId(network)
                val mergedServers = (iface.dnsServers + existingDns.mapNotNull { it.hostAddress?.substringBefore('%') })
                    .distinct()
                val domains = (iface.domains + listOfNotNull(lp.domains?.takeIf { it.isNotBlank() }))
                    .distinct()
                scope.launch(Dispatchers.IO) {
                    supplementNetworkDns(netId, iface.ifname, mergedServers, domains, existingDns.isEmpty(), iface.dnsServers.first())
                }
            }
        }
    }

    suspend fun rollbackAllDnsAdjustments() {
        val ifaces = injectedDnsByIface.keys.toList()
        injectedDnsByIface.clear()
        for (ifname in ifaces) {
            clearTaggedDnsRedirect(ifname)
        }
    }

    private fun resolveNetId(network: Network): Int {
        // On Android 8-16+, Network.toString() is the decimal netId or getNetId() hidden method exists
        return runCatching {
            val m = Network::class.java.getMethod("getNetId")
            (m.invoke(network) as? Int) ?: network.toString().toIntOrNull() ?: 0
        }.getOrElse {
            network.toString().toIntOrNull() ?: 0
        }
    }

    private suspend fun supplementNetworkDns(
        netId: Int,
        ifname: String,
        mergedServers: List<String>,
        domains: List<String>,
        hadZeroSystemDns: Boolean,
        primaryIpv6Dns: String,
    ) {
        // Strategy 1: ndc resolver setnetdns when supported by older ROMs (safely ignored on Android 10+ Mainline)
        if (netId > 0 && mergedServers.isNotEmpty()) {
            val serverArgs = mergedServers.joinToString(" ") { "'$it'" }
            val domainArg = domains.joinToString(" ")
            val script = buildString {
                append("ndc resolver setnetdns $netId '$domainArg' $serverArgs >/dev/null 2>&1 || true\n")
                // Strategy 2: Only if network had ZERO DNS servers AND kernel supports ip6table_nat,
                // install a tagged non-destructive OUTPUT redirect for fallback IPv6 DNS queries.
                if (hadZeroSystemDns) {
                    append(
                        "if ip6tables -t nat -w 2 -S OUTPUT >/dev/null 2>&1; then " +
                            "ip6tables -t nat -w 2 -C OUTPUT -o '$ifname' -p udp --dport 53 " +
                            "-m comment --comment 'KanoDHCPv6_DNS_$ifname' -j DNAT --to-destination '[$primaryIpv6Dns]:53' 2>/dev/null || " +
                            "ip6tables -t nat -w 2 -A OUTPUT -o '$ifname' -p udp --dport 53 " +
                            "-m comment --comment 'KanoDHCPv6_DNS_$ifname' -j DNAT --to-destination '[$primaryIpv6Dns]:53' 2>/dev/null || true; " +
                            "fi"
                    )
                }
            }
            RootEnvironment.runSuScript(script, timeoutSec = 5L)
        }
    }

    private suspend fun clearTaggedDnsRedirect(ifname: String) {
        val script = """
            ip6tables -t nat -w 2 -S OUTPUT >/dev/null 2>&1 || exit 0
            for i in 1 2 3; do
              S=${'$'}(ip6tables -t nat -w 2 -S OUTPUT 2>/dev/null | grep "KanoDHCPv6_DNS_$ifname" | head -n 1)
              [ -z "${'$'}S" ] && break
              RULE=${'$'}(echo "${'$'}S" | sed 's/^-A /-D /')
              ip6tables -t nat -w 2 ${'$'}RULE 2>/dev/null || break
            done
        """.trimIndent()
        RootEnvironment.runSuScript(script, timeoutSec = 5L)
    }
}
