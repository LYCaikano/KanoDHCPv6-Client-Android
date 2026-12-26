package li.lyc.dhcpv6.root

import li.lyc.dhcpv6.model.RootStatus
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.util.concurrent.TimeUnit

/**
 * Lightweight Root detector & single-shot root command helper compatible with
 * Magisk, KernelSU, KernelSU-Next, APatch, and generic su binaries.
 */
object RootEnvironment {
    data class ShellResult(
        val exitCode: Int,
        val stdout: String,
    ) {
        val isSuccess: Boolean get() = exitCode == 0
    }

    suspend fun probeRootStatus(): RootStatus = withContext(Dispatchers.IO) {
        val probe = runSuScript(
            """
            id_out=$(id 2>/dev/null)
            case "${'$'}id_out" in
              *uid=0*) ;;
              *) exit 1 ;;
            esac
            if [ -f /data/adb/ksu/bin/ksud ] || [ -n "${'$'}KSU" ]; then
              ver=$(/data/adb/ksu/bin/ksud -V 2>/dev/null | head -n 1)
              echo "KernelSU|${'$'}{ver:-KernelSU Root}"
            elif [ -f /data/adb/ap/bin/apd ] || [ -n "${'$'}APATCH" ]; then
              ver=$(/data/adb/ap/bin/apd -V 2>/dev/null | head -n 1)
              echo "APatch|${'$'}{ver:-APatch Root}"
            elif command -v magisk >/dev/null 2>&1; then
              ver=$(magisk -v 2>/dev/null | head -n 1)
              code=$(magisk -V 2>/dev/null | head -n 1)
              echo "Magisk|Magisk ${'$'}ver (${'$'}code)"
            else
              ver=$(su -v 2>/dev/null | head -n 1)
              echo "Superuser|${'$'}{ver:-uid=0}"
            fi
            """.trimIndent(),
            timeoutSec = 6L
        )
        if (!probe.isSuccess) {
            RootStatus(
                checked = true,
                granted = false,
                providerName = "未授权 Root",
                detail = "请在 Magisk / KernelSU / APatch 中授予超级用户权限"
            )
        } else {
            val line = probe.stdout.lineSequence().firstOrNull { it.contains("|") }.orEmpty()
            val parts = line.split("|", limit = 2)
            RootStatus(
                checked = true,
                granted = true,
                providerName = parts.getOrElse(0) { "Root" }.ifBlank { "Root" },
                detail = parts.getOrElse(1) { "uid=0" }.trim()
            )
        }
    }

    suspend fun runSuScript(script: String, timeoutSec: Long = 10L): ShellResult =
        withContext(Dispatchers.IO) {
            try {
                val proc = ProcessBuilder("su", "-c", script)
                    .redirectErrorStream(true)
                    .start()
                val outputReader = StringBuilder()
                val readerThread = Thread {
                    runCatching {
                        proc.inputStream.bufferedReader().forEachLine { line ->
                            if (outputReader.length < 32768) {
                                outputReader.appendLine(line)
                            }
                        }
                    }
                }.apply { isDaemon = true; start() }

                val finished = proc.waitFor(timeoutSec, TimeUnit.SECONDS)
                if (!finished) {
                    proc.destroyForcibly()
                    return@withContext ShellResult(-1, "Command timed out")
                }
                readerThread.join(500)
                ShellResult(proc.exitValue(), outputReader.toString().trim())
            } catch (e: Exception) {
                ShellResult(-1, e.message ?: "su unavailable")
            }
        }
}
