package dev.tvnc.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import dev.tvnc.data.AppPrefs
import java.util.Locale

@Composable
fun SettingsScreen(prefs: AppPrefs, onBack: () -> Unit) {
    SubScreen(title = "Configurações", onBack = onBack) {
        SwitchRow(
            "Tela cheia na sessão",
            "Esconde as barras do sistema durante a conexão (deslize da borda para mostrá-las).",
            prefs.fullscreen, prefs::updateFullscreen,
        )
        SwitchRow(
            "Manter a tela ligada",
            "Impede que o celular apague a tela enquanto você usa a sessão.",
            prefs.keepScreenOn, prefs::updateKeepScreenOn,
        )
        SwitchRow(
            "Rolagem natural",
            "Dois dedos para cima rolam o conteúdo para baixo, como em um celular.",
            prefs.naturalScroll, prefs::updateNaturalScroll,
        )
        Spacer(Modifier.height(8.dp))
        Text("Velocidade do touchpad", style = MaterialTheme.typography.titleMedium)
        Text(
            String.format(Locale.US, "%.1fx", prefs.sensitivity),
            style = MaterialTheme.typography.bodyMedium,
        )
        Slider(
            value = prefs.sensitivity,
            onValueChange = { prefs.updateSensitivity((Math.round(it * 10f) / 10f)) },
            valueRange = 0.5f..3f,
        )
    }
}

@Composable
private fun SwitchRow(title: String, description: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleMedium)
            Text(description, style = MaterialTheme.typography.bodySmall)
        }
        Switch(checked = checked, onCheckedChange = onChange)
    }
}
