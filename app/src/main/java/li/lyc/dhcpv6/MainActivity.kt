package li.lyc.dhcpv6

import android.annotation.SuppressLint
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.provider.Settings
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import li.lyc.dhcpv6.ui.screens.MainScreen
import li.lyc.dhcpv6.ui.theme.KanoDhcpv6Theme

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)

        val coordinator = (application as KanoApp).coordinator

        setContent {
            KanoDhcpv6Theme {
                MainScreen(
                    coordinator = coordinator,
                    onCopyText = { label, text ->
                        copyToClipboard(label, text)
                    },
                    onRequestBatteryExemption = {
                        requestIgnoreBatteryOptimizations()
                    },
                    onOpenGithub = {
                        openGithubRepo()
                    }
                )
            }
        }
    }

    override fun onResume() {
        super.onResume()
        (application as KanoApp).coordinator.onAppResumed()
    }

    private fun openGithubRepo() {
        runCatching {
            val intent = Intent(
                Intent.ACTION_VIEW,
                Uri.parse("https://github.com/LYCaikano/KanoDHCPv6-Client-Android")
            )
            startActivity(intent)
        }.onFailure {
            Toast.makeText(this, "无法打开浏览器", Toast.LENGTH_SHORT).show()
        }
    }

    private fun copyToClipboard(label: String, text: String) {
        val cm = getSystemService(ClipboardManager::class.java) ?: return
        cm.setPrimaryClip(ClipData.newPlainText(label, text))
        Toast.makeText(this, "已复制 $label", Toast.LENGTH_SHORT).show()
    }

    @SuppressLint("BatteryLife")
    private fun requestIgnoreBatteryOptimizations() {
        runCatching {
            val intent = Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS).apply {
                data = Uri.parse("package:$packageName")
            }
            startActivity(intent)
        }.onFailure {
            runCatching {
                startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
            }
        }
    }
}
