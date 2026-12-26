package li.lyc.dhcpv6.ui.components

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import li.lyc.dhcpv6.protocol.DuidCodec
import li.lyc.dhcpv6.ui.theme.MonospaceFamily

@Composable
fun DuidEditorDialog(
    initialHex: String,
    onDismiss: () -> Unit,
    onSave: (String) -> Boolean,
) {
    var text by remember(initialHex) { mutableStateOf(initialHex) }
    val inspection = remember(text) { DuidCodec.inspect(text) }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("客户端 DUID 编辑器") },
        text = {
            Column {
                Text(
                    text = "支持 RFC 6355 DUID-UUID (Type 4) 与 RFC 8415 DUID-LLT / DUID-LL 格式。修改后将自动优雅释放旧租约并重新绑定。",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Spacer(modifier = Modifier.height(12.dp))
                OutlinedTextField(
                    value = text,
                    onValueChange = { text = it },
                    label = { Text("十六进制 DUID") },
                    isError = !inspection.valid,
                    textStyle = MaterialTheme.typography.bodyMedium.copy(fontFamily = MonospaceFamily),
                    modifier = Modifier.fillMaxWidth(),
                    minLines = 2
                )
                Spacer(modifier = Modifier.height(8.dp))
                Text(
                    text = "${inspection.typeLabel} · ${inspection.summary}",
                    style = MaterialTheme.typography.labelMedium,
                    color = if (inspection.valid) {
                        MaterialTheme.colorScheme.primary
                    } else {
                        MaterialTheme.colorScheme.error
                    }
                )
                Spacer(modifier = Modifier.height(12.dp))
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    FilledTonalButton(
                        onClick = { text = DuidCodec.generateUuidDuid() },
                        modifier = Modifier.weight(1f)
                    ) {
                        Text("随机 UUID")
                    }
                    OutlinedButton(
                        onClick = { text = DuidCodec.generateLltDuid() },
                        modifier = Modifier.weight(1f)
                    ) {
                        Text("生成 LLT")
                    }
                }
            }
        },
        confirmButton = {
            TextButton(
                enabled = inspection.valid,
                onClick = {
                    if (onSave(inspection.normalizedHex)) {
                        onDismiss()
                    }
                }
            ) {
                Text("保存并应用")
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text("取消")
            }
        }
    )
}
