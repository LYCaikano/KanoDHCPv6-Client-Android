package li.lyc.dhcpv6

import li.lyc.dhcpv6.model.DaemonSnapshot
import li.lyc.dhcpv6.util.JsonCodec
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DaemonJsonParserTest {
    @Test
    fun `parses full daemon status snapshot accurately`() {
        val jsonLine = """
            {"type":"status","version":"2.0.0","pid":4321,"uptime_sec":3605,"rss_kb":1320,"timer_wakeups":2,"next_wakeup_sec":1780,"firewall_guard_active":true,"policy":{"enabled":true,"mode":0,"fallback_slaac":true,"wifi":true,"ethernet":true,"cellular":false,"rapid_commit":true,"request_pd":true,"firewall_guard":true,"max_solicit":5,"duid_mode":0,"base_duid":"00:04:11:22:33:44:55:66:77:88:99:aa:bb:cc:dd:ee:ff:00"},"interfaces":[{"ifindex":12,"ifname":"wlan0","transport":"WIFI","phase":"BOUND","link_local":"fe80::1234:56ff:fe78:9abc","active_duid":"00:04:11:22:33:44:55:66:77:88:99:aa:bb:cc:dd:ee:ff:00","server_duid":"00:01:00:01:2c:33:44:55:00:16:3e:aa:bb:cc","server_pref":255,"t1_sec":1800,"t2_sec":2880,"t1_remaining_sec":1780,"t2_remaining_sec":2860,"valid_remaining_sec":7180,"tx_packets":2,"rx_packets":2,"ra":{"present":true,"router":"fe80::1","managed":true,"other":true,"slaac":false,"rdnss_count":0},"addresses":[{"ip":"2001:da8:8000:1::8888","preferred_sec":3600,"valid_sec":7200}],"prefixes":[{"prefix":"2001:da8:8000:f00::/60","preferred_sec":3600,"valid_sec":7200}],"dns_servers":["2001:da8:8000::53","2400:3200::1"],"domains":["campus.edu.cn"]}],"logs":["22:50:01 [INFO] [wlan0] Lease BOUND: 2001:da8:8000:1::8888"]}
        """.trimIndent()

        val snap = DaemonSnapshot.fromJsonLine(jsonLine, capturedElapsedMs = 5000L)
        assertNotNull(snap)
        snap!!
        assertEquals("2.0.0", snap.version)
        assertEquals(4321, snap.pid)
        assertEquals(1320L, snap.rssKb)
        assertTrue(snap.firewallGuardActive)
        assertEquals(1, snap.interfaces.size)

        val wlan0 = snap.interfaces.first()
        assertEquals("wlan0", wlan0.ifname)
        assertEquals("BOUND", wlan0.phase)
        assertTrue(wlan0.isBound)
        assertTrue(wlan0.ra.managedFlag)
        assertEquals("2001:da8:8000:1::8888", wlan0.addresses.first().ip)
        assertEquals("2001:da8:8000:f00::/60", wlan0.prefixes.first().prefix)
        assertEquals(listOf("2001:da8:8000::53", "2400:3200::1"), wlan0.dnsServers)
        assertEquals(listOf("campus.edu.cn"), wlan0.domains)
        assertEquals(1, snap.logs.size)
    }

    @Test
    fun `flat object builder escapes special characters safely`() {
        val cmd = JsonCodec.buildFlatObject(
            listOf(
                "cmd" to "renew",
                "ifname" to "wlan\"0",
                "enabled" to true,
                "count" to 5
            )
        )
        val parsed = JsonCodec.parseObject(cmd)
        assertNotNull(parsed)
        assertEquals("renew", parsed!!.string("cmd"))
        assertEquals("wlan\"0", parsed.string("ifname"))
        assertEquals(true, parsed.bool("enabled"))
        assertEquals(5, parsed.int("count"))
    }
}
