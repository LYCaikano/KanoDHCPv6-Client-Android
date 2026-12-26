package li.lyc.dhcpv6.model

enum class AcquisitionStrategy(val wireCode: Int) {
    SMART_RA(0),
    ALWAYS_STATEFUL(1),
    STATELESS_ONLY(2);

    companion object {
        fun fromCode(code: Int): AcquisitionStrategy =
            entries.firstOrNull { it.wireCode == code } ?: SMART_RA
    }
}

enum class DuidStrategy(val wireCode: Int) {
    UUID_V4(0),
    LLT(1),
    LL(2),
    PRIVACY_PER_NETWORK(3),
    CUSTOM_HEX(4);

    companion object {
        fun fromCode(code: Int): DuidStrategy =
            entries.firstOrNull { it.wireCode == code } ?: UUID_V4
    }
}

enum class DnsIntegrationStrategy(val code: Int) {
    SMART_MERGE(0),
    ALWAYS_MERGE(1),
    ADDRESS_ONLY(2);

    companion object {
        fun fromCode(code: Int): DnsIntegrationStrategy =
            entries.firstOrNull { it.code == code } ?: SMART_MERGE
    }
}

data class PolicyConfig(
    val enabled: Boolean = false,
    val strategy: AcquisitionStrategy = AcquisitionStrategy.SMART_RA,
    val fallbackWhenMissingSlaac: Boolean = true,
    val enableWifi: Boolean = true,
    val enableEthernet: Boolean = true,
    val enableCellular: Boolean = false,
    val rapidCommit: Boolean = true,
    val requestPrefixDelegation: Boolean = false,
    val firewallGuard: Boolean = true,
    val dnsStrategy: DnsIntegrationStrategy = DnsIntegrationStrategy.SMART_MERGE,
    val maxSolicitAttempts: Int = 5,
    val duidStrategy: DuidStrategy = DuidStrategy.UUID_V4,
    val customDuidHex: String = "",
    val startOnBoot: Boolean = true,
    val enableLogs: Boolean = false,
)
