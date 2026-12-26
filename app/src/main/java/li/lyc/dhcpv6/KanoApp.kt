package li.lyc.dhcpv6

import android.app.Application
import li.lyc.dhcpv6.service.Dhcpv6Coordinator

class KanoApp : Application() {
    lateinit var coordinator: Dhcpv6Coordinator
        private set

    override fun onCreate() {
        super.onCreate()
        coordinator = Dhcpv6Coordinator(this)
        coordinator.initialize()
    }
}
