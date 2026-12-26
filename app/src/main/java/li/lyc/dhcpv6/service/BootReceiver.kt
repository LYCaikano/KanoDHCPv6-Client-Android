package li.lyc.dhcpv6.service

import android.content.BroadcastReceiver
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import li.lyc.dhcpv6.KanoApp

class BootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent?) {
        val action = intent?.action ?: return
        if (action == Intent.ACTION_BOOT_COMPLETED ||
            action == Intent.ACTION_LOCKED_BOOT_COMPLETED ||
            action == Intent.ACTION_MY_PACKAGE_REPLACED
        ) {
            val app = context.applicationContext as? KanoApp ?: return
            app.coordinator.ensureStartedOnBoot()
        }
    }

    companion object {
        fun setComponentEnabled(context: Context, enabled: Boolean) {
            val cn = ComponentName(context, BootReceiver::class.java)
            val newState = if (enabled) {
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED
            } else {
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED
            }
            runCatching {
                context.packageManager.setComponentEnabledSetting(
                    cn,
                    newState,
                    PackageManager.DONT_KILL_APP
                )
            }
        }
    }
}
