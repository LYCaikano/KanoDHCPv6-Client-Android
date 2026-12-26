package li.lyc.dhcpv6.protocol

import java.nio.ByteBuffer
import java.security.SecureRandom
import java.util.UUID

/**
 * RFC 8415 / RFC 6355 DUID validator, generator, and human-readable inspector.
 */
object DuidCodec {
    private val rng = SecureRandom()

    data class DuidInspection(
        val valid: Boolean,
        val normalizedHex: String,
        val typeCode: Int,
        val typeLabel: String,
        val summary: String,
    )

    fun parseHex(input: String): ByteArray? {
        val cleaned = buildString(input.length) {
            for (c in input) {
                when (c) {
                    ':', '-', ' ' -> Unit
                    in '0'..'9', in 'a'..'f', in 'A'..'F' -> append(c.lowercaseChar())
                    else -> return null
                }
            }
        }
        // RFC 8415 Section 11.1: DUID includes 2-octet type + 1..128 octets identifier (total 3..130 bytes)
        if (cleaned.length < 6 || cleaned.length > 260 || cleaned.length % 2 != 0) return null
        return ByteArray(cleaned.length / 2) { idx ->
            cleaned.substring(idx * 2, idx * 2 + 2).toInt(16).toByte()
        }
    }

    fun toHex(bytes: ByteArray): String =
        bytes.joinToString(":") { "%02x".format(it.toInt() and 0xFF) }

    fun generateUuidDuid(): String {
        val uuid = UUID.randomUUID()
        val buf = ByteBuffer.allocate(18)
        buf.putShort(4) // DUID-UUID
        buf.putLong(uuid.mostSignificantBits)
        buf.putLong(uuid.leastSignificantBits)
        return toHex(buf.array())
    }

    fun generateLltDuid(unixEpochSec: Long = System.currentTimeMillis() / 1000L): String {
        val mac = ByteArray(6).also(rng::nextBytes)
        // Locally administered unicast bit
        mac[0] = ((mac[0].toInt() and 0xFE) or 0x02).toByte()
        val dhcpEpoch = ((unixEpochSec - 946684800L).coerceAtLeast(0L) and 0xFFFFFFFFL).toInt()
        val buf = ByteBuffer.allocate(14)
        buf.putShort(1) // DUID-LLT
        buf.putShort(1) // ARPHRD_ETHER
        buf.putInt(dhcpEpoch)
        buf.put(mac)
        return toHex(buf.array())
    }

    fun inspect(hex: String): DuidInspection {
        val bytes = parseHex(hex) ?: return DuidInspection(
            valid = false,
            normalizedHex = hex.trim(),
            typeCode = -1,
            typeLabel = "无效格式",
            summary = "需为 3~130 字节十六进制（例如 00:04:...）"
        )
        val normalized = toHex(bytes)
        val type = ((bytes[0].toInt() and 0xFF) shl 8) or (bytes[1].toInt() and 0xFF)
        return when (type) {
            1 -> DuidInspection(
                valid = true,
                normalizedHex = normalized,
                typeCode = 1,
                typeLabel = "DUID-LLT (Type 1)",
                summary = "基于时间戳与链路层地址 (${bytes.size} 字节)"
            )
            2 -> DuidInspection(
                valid = true,
                normalizedHex = normalized,
                typeCode = 2,
                typeLabel = "DUID-EN (Type 2)",
                summary = "厂商企业编号标识 (${bytes.size} 字节)"
            )
            3 -> DuidInspection(
                valid = true,
                normalizedHex = normalized,
                typeCode = 3,
                typeLabel = "DUID-LL (Type 3)",
                summary = "固定链路层地址标识 (${bytes.size} 字节)"
            )
            4 -> DuidInspection(
                valid = true,
                normalizedHex = normalized,
                typeCode = 4,
                typeLabel = "DUID-UUID (Type 4)",
                summary = "RFC 6355 隐私随机 UUID (${bytes.size} 字节)"
            )
            else -> DuidInspection(
                valid = true,
                normalizedHex = normalized,
                typeCode = type,
                typeLabel = "DUID-Custom (Type $type)",
                summary = "自定义 DUID (${bytes.size} 字节)"
            )
        }
    }
}
