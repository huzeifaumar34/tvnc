package dev.tvnc.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import dev.tvnc.data.Profile

@Composable
fun EditScreen(profile: Profile?, onSave: (Profile) -> Unit, onCancel: () -> Unit) {
    var name by remember { mutableStateOf(profile?.name ?: "") }
    var host by remember { mutableStateOf(profile?.host ?: "localhost") }
    var port by remember { mutableStateOf((profile?.port ?: 5901).toString()) }
    var password by remember { mutableStateOf(profile?.password ?: "") }
    var touchpad by remember { mutableStateOf(profile?.touchpad ?: false) }
    var error by remember { mutableStateOf("") }

    SubScreen(title = if (profile == null) "Nova conexão" else "Editar conexão", onBack = onCancel) {
        OutlinedTextField(
            value = name, onValueChange = { name = it }, label = { Text("Nome") },
            singleLine = true, modifier = Modifier.fillMaxWidth(),
        )
        Spacer(Modifier.height(12.dp))
        OutlinedTextField(
            value = host, onValueChange = { host = it.trim() }, label = { Text("Endereço (host)") },
            singleLine = true, modifier = Modifier.fillMaxWidth(),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
        )
        Spacer(Modifier.height(12.dp))
        OutlinedTextField(
            value = port, onValueChange = { port = it.filter(Char::isDigit).take(5) }, label = { Text("Porta (5901 = display :1)") },
            singleLine = true, modifier = Modifier.fillMaxWidth(),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
        )
        Spacer(Modifier.height(12.dp))
        OutlinedTextField(
            value = password, onValueChange = { password = it }, label = { Text("Senha (VNC usa até 8 caracteres)") },
            singleLine = true, modifier = Modifier.fillMaxWidth(),
            visualTransformation = PasswordVisualTransformation(),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
        )
        Spacer(Modifier.height(12.dp))
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            Text("Começar em modo touchpad", modifier = Modifier.weight(1f))
            Switch(checked = touchpad, onCheckedChange = { touchpad = it })
        }
        if (error.isNotEmpty()) {
            Spacer(Modifier.height(8.dp))
            Text(error, color = MaterialTheme.colorScheme.error)
        }
        Spacer(Modifier.height(16.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Button(onClick = {
                val portNum = port.toIntOrNull()
                when {
                    host.isBlank() -> error = "Informe o endereço."
                    portNum == null || portNum !in 1..65535 -> error = "Porta inválida (1 a 65535)."
                    else -> onSave(
                        Profile(
                            id = profile?.id ?: java.util.UUID.randomUUID().toString(),
                            name = name.ifBlank { "$host:$portNum" },
                            host = host,
                            port = portNum,
                            password = password,
                            touchpad = touchpad,
                        )
                    )
                }
            }) { Text("Salvar") }
            OutlinedButton(onClick = onCancel) { Text("Cancelar") }
        }
    }
}
