package dev.tvnc.ui

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp

@Composable
private fun Step(title: String, body: String? = null, code: String? = null) {
    Text(title, style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 16.dp))
    if (body != null) Text(body, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(top = 4.dp))
    if (code != null) {
        SelectionContainer {
            Surface(
                tonalElevation = 4.dp,
                shape = MaterialTheme.shapes.small,
                modifier = Modifier.fillMaxWidth().padding(top = 6.dp),
            ) {
                Text(code, fontFamily = FontFamily.Monospace, modifier = Modifier.padding(10.dp), style = MaterialTheme.typography.bodySmall)
            }
        }
    }
}

@Composable
fun HelpScreen(onBack: () -> Unit) {
    SubScreen(title = "Servidor VNC no Termux", onBack = onBack) {
        Text(
            "O TVNC é só o visualizador. O servidor VNC roda dentro do Termux. " +
                "Os comandos abaixo podem variar um pouco conforme a versão do Termux.",
            style = MaterialTheme.typography.bodyMedium,
        )
        Step("1. Instale o Termux", "Use a versão da F-Droid ou do GitHub (a da Play Store está desatualizada).")
        Step(
            "2. Instale o servidor e um ambiente gráfico",
            code = "pkg update\npkg install x11-repo\npkg install tigervnc xfce4",
        )
        Step(
            "3. Defina a senha do VNC",
            "A senha tem de 6 a 8 caracteres.",
            code = "vncpasswd",
        )
        Step(
            "4. Configure o que o servidor inicia",
            "Crie o arquivo ~/.vnc/xstartup com este conteúdo e torne-o executável.",
            code = "mkdir -p ~/.vnc\n" +
                "cat > ~/.vnc/xstartup <<'EOF'\n" +
                "#!/data/data/com.termux/files/usr/bin/sh\n" +
                "xfce4-session &\n" +
                "EOF\n" +
                "chmod +x ~/.vnc/xstartup",
        )
        Step(
            "5. Inicie o servidor",
            "A opção -localhost aceita só conexões do próprio aparelho (mais seguro). O display :1 usa a porta 5901.",
            code = "vncserver -localhost -geometry 1280x720 -depth 24",
        )
        Step("6. Conecte pelo TVNC", "Toque em \"Termux (localhost:5901)\", edite a conexão e informe a senha.")
        Step("Para parar o servidor", code = "vncserver -kill :1")
        Step(
            "Dicas",
            "• Resolução menor deixa tudo mais fluido.\n" +
                "• Se o Android encerrar o Termux em segundo plano, rode termux-wake-lock e desative a otimização de bateria para ele.\n" +
                "• Telas muito grandes podem exceder o limite de textura da GPU.",
        )
    }
}

@Composable
fun AboutScreen(onBack: () -> Unit) {
    SubScreen(title = "Sobre", onBack = onBack) {
        Text("TVNC 0.1.0", style = MaterialTheme.typography.titleLarge)
        Text(
            "Cliente VNC para Android pensado para uso com o Termux. " +
                "Núcleo do protocolo RFB escrito do zero em C++, interface em Kotlin.",
            modifier = Modifier.padding(top = 8.dp),
        )
        Text("Licença: Apache-2.0", modifier = Modifier.padding(top = 16.dp))
        Text("Usa a biblioteca zlib (licença zlib).", modifier = Modifier.padding(top = 4.dp))
        Text("Sem anúncios e sem coleta de dados.", modifier = Modifier.padding(top = 4.dp))
    }
}
