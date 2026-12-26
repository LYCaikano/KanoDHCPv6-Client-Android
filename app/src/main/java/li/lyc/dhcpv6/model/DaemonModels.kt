package li.lyc.dhcpv6.model

import li.lyc.dhcpv6.util.JsonCodec

data class RootStatus(
    val checked: Boolean = false,
    val granted: Boolean = false,
    val providerName: String = "检测中...",
    val detail: String = "",
)

data class RaSnapshot(
    val present: Boolean = false,
    val router: String = "",
    val managedFlag: Boolean = false,
    val otherFlag: Boolean = false,
    val slaacFlag: Boolean = false,
    val rdnssCount: Int = 0,
)

data class LeaseAddressItem(
    val ip: String,
    val preferredSec: Long,
    val validSec: Long,
)

data class LeasePrefixItem(
    val prefix: String,
    val preferredSec: Long,
    val validSec: Long,
)

data class InterfaceStatusItem(
    val ifindex: Int,
    val ifname: String,
    val transport: String,
    val phase: String,
    val linkLocal: String,
    val activeDuid: String,
    val serverDuid: String,
    val serverPreference: Int,
    val t1Sec: Long,
    val t2Sec: Long,
    val t1RemainingSec: Long,
    val t2RemainingSec: Long,
    val validRemainingSec: Long,
    val txPackets: Long,
    val rxPackets: Long,
    val ra: RaSnapshot,
    val addresses: List<LeaseAddressItem>,
    val prefixes: List<LeasePrefixItem>,
    val dnsServers: List<String>,
    val domains: List<String>,
) {
    val isBound: Boolean
        get() = phase == "BOUND" || phase == "RENEWING" || phase == "REBINDING" || phase == "STATELESS_BOUND"

    val isZeroPowerSleep: Boolean
        get() = phase == "STANDBY_SLAAC" || phase == "DORMANT_NO_IPV6" ||
            phase == "DORMANT_NO_SERVER" || phase == "BOUND" || phase == "STATELESS_BOUND" || phase == "IDLE"
}

data class DaemonSnapshot(
    val version: String = "",
    val pid: Int = 0,
    val uptimeSec: Long = 0,
    val rssKb: Long = 0,
    val timerWakeups: Long = 0,
    val nextWakeupSec: Long = 0,
    val firewallGuardActive: Boolean = false,
    val daemonEnabled: Boolean = false,
    val baseDuid: String = "",
    val interfaces: List<InterfaceStatusItem> = emptyList(),
    val logs: List<String> = emptyList(),
    val capturedAtElapsedMs: Long = 0L,
) {
    val allBoundAddresses: List<Pair<String, String>>
        get() = interfaces.flatMap { iface ->
            iface.addresses.map { iface.ifname to it.ip }
        }

    companion object {
        fun fromJsonLine(line: String, capturedElapsedMs: Long = 0L): DaemonSnapshot? {
            val root = JsonCodec.parseObject(line) ?: return null
            if (root.string("type") != "status") return null
            val policyObj = root.obj("policy")

            val ifaces = root.arr("interfaces")?.items?.mapNotNull { item ->
                val obj = item as? li.lyc.dhcpv6.util.JsonVal.Obj ?: return@mapNotNull null
                val raObj = obj.obj("ra")
                val ra = RaSnapshot(
                    present = raObj?.bool("present") ?: false,
                    router = raObj?.string("router") ?: "",
                    managedFlag = raObj?.bool("managed") ?: false,
                    otherFlag = raObj?.bool("other") ?: false,
                    slaacFlag = raObj?.bool("slaac") ?: false,
                    rdnssCount = raObj?.int("rdnss_count") ?: 0,
                )
                val addrs = obj.arr("addresses")?.items?.mapNotNull { a ->
                    val ao = a as? li.lyc.dhcpv6.util.JsonVal.Obj ?: return@mapNotNull null
                    LeaseAddressItem(
                        ip = ao.string("ip"),
                        preferredSec = ao.long("preferred_sec"),
                        validSec = ao.long("valid_sec"),
                    )
                }.orEmpty()
                val prefixes = obj.arr("prefixes")?.items?.mapNotNull { p ->
                    val po = p as? li.lyc.dhcpv6.util.JsonVal.Obj ?: return@mapNotNull null
                    LeasePrefixItem(
                        prefix = po.string("prefix"),
                        preferredSec = po.long("preferred_sec"),
                        validSec = po.long("valid_sec"),
                    )
                }.orEmpty()
                val dnsList = obj.arr("dns_servers")?.items?.mapNotNull {
                    (it as? li.lyc.dhcpv6.util.JsonVal.Str)?.value
                }.orEmpty()
                val domainList = obj.arr("domains")?.items?.mapNotNull {
                    (it as? li.lyc.dhcpv6.util.JsonVal.Str)?.value
                }.orEmpty()

                InterfaceStatusItem(
                    ifindex = obj.int("ifindex"),
                    ifname = obj.string("ifname"),
                    transport = obj.string("transport"),
                    phase = obj.string("phase"),
                    linkLocal = obj.string("link_local"),
                    activeDuid = obj.string("active_duid"),
                    serverDuid = obj.string("server_duid"),
                    serverPreference = obj.int("server_pref"),
                    t1Sec = obj.long("t1_sec"),
                    t2Sec = obj.long("t2_sec"),
                    t1RemainingSec = obj.long("t1_remaining_sec"),
                    t2RemainingSec = obj.long("t2_remaining_sec"),
                    validRemainingSec = obj.long("valid_remaining_sec"),
                    txPackets = obj.long("tx_packets"),
                    rxPackets = obj.long("rx_packets"),
                    ra = ra,
                    addresses = addrs,
                    prefixes = prefixes,
                    dnsServers = dnsList,
                    domains = domainList,
                )
            }.orEmpty()

            val logs = root.arr("logs")?.items?.mapNotNull {
                (it as? li.lyc.dhcpv6.util.JsonVal.Str)?.value
            }.orEmpty()

            return DaemonSnapshot(
                version = root.string("version"),
                pid = root.int("pid"),
                uptimeSec = root.long("uptime_sec"),
                rssKb = root.long("rss_kb"),
                timerWakeups = root.long("timer_wakeups"),
                nextWakeupSec = root.long("next_wakeup_sec"),
                firewallGuardActive = root.bool("firewall_guard_active"),
                daemonEnabled = policyObj?.bool("enabled") ?: false,
                baseDuid = policyObj?.string("base_duid") ?: "",
                interfaces = ifaces,
                logs = logs,
                capturedAtElapsedMs = capturedElapsedMs,
            )
        }
    }
}
