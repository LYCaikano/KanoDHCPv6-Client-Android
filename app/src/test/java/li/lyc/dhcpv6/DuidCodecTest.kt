package li.lyc.dhcpv6

import li.lyc.dhcpv6.protocol.DuidCodec
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DuidCodecTest {
    @Test
    fun `generated UUID DUID conforms to RFC 6355 Type 4`() {
        val hex = DuidCodec.generateUuidDuid()
        val parsed = DuidCodec.parseHex(hex)
        assertNotNull(parsed)
        assertEquals(18, parsed!!.size)
        val info = DuidCodec.inspect(hex)
        assertTrue(info.valid)
        assertEquals(4, info.typeCode)
        assertTrue(info.typeLabel.contains("DUID-UUID"))
    }

    @Test
    fun `generated LLT DUID conforms to RFC 8415 Type 1`() {
        val hex = DuidCodec.generateLltDuid(1735142400L)
        val parsed = DuidCodec.parseHex(hex)
        assertNotNull(parsed)
        assertEquals(14, parsed!!.size)
        val info = DuidCodec.inspect(hex)
        assertTrue(info.valid)
        assertEquals(1, info.typeCode)
    }

    @Test
    fun `parseHex normalizes separators and rejects malformed inputs`() {
        val raw = "00-03-00-01-AA-BB-CC-DD-EE-FF"
        val info = DuidCodec.inspect(raw)
        assertTrue(info.valid)
        assertEquals(3, info.typeCode)
        assertEquals("00:03:00:01:aa:bb:cc:dd:ee:ff", info.normalizedHex)

        assertNull(DuidCodec.parseHex("00:04")) // Too short (< 3 bytes)
        assertNull(DuidCodec.parseHex("00:04:zz:11")) // Non-hex
        assertFalse(DuidCodec.inspect("123").valid)
    }
}
