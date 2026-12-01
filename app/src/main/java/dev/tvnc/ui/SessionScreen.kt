package dev.tvnc.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Menu
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.FilledTonalIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import dev.tvnc.data.AppPrefs
import dev.tvnc.input.KeySym
import dev.tvnc.render.RemoteSurface
import dev.tvnc.rfb.ModState
import dev.tvnc.rfb.Modifier as Mod
import dev.tvnc.rfb.RfbSession

@Composable
fun SessionScreen(session: RfbSession, prefs: AppPrefs, onExit: () -> Unit, onEditProfile: () -> Unit) {
    val surfaceRef = remember { arrayOfNulls<RemoteSurface>(1) }
    var menuOpen by remember { mutableStateOf(false) }
    var keysBar by remember { mutableStateOf(false) }
    var kbVisible by remember { mutableStateOf(false) }

    Box(modifier = Modifier.fillMaxSize().background(Color.Black)) {
        AndroidView(
            modifier = Modifier.fillMaxSize(),
            factory = { ctx -> RemoteSurface(ctx).also { surfaceRef[0] = it } },
            update = { v ->
                v.session = session
                v.naturalScroll = prefs.naturalScroll
                v.sensitivity = prefs.sensitivity
                v.keepScreenOn = prefs.keepScreenOn
            },
            onRelease = { v ->
                session.renderRequest = null
                v.session = null
                surfaceRef[0] = null
            },
        )

        when (session.status) {
            RfbSession.Status.Connecting -> CenterCard {
                CircularProgressIndicator()
                Text(
                    "Conectando a ${session.profile.host}:${session.profile.port}…",
                    modifier = Modifier.padding(top = 16.dp),
                    textAlign = TextAlign.Center,
                )
                OutlinedButton(onClick = onExit, modifier = Modifier.padding(top = 16.dp)) { Text("Cancelar") }
            }

            RfbSession.Status.Error, RfbSession.Status.Disconnected -> CenterCard {
                val msg = when {
                    session.status == RfbSession.Status.Disconnected -> "Conexão encerrada."
                    session.authFailed -> "Senha incorreta ou ausente. Confira a senha da conexão."
                    else -> session.errorMessage.ifBlank { "Falha na conexão." }
                }
                Text(msg, textAlign = TextAlign.Center)
                Row(
                    modifier = Modifier.padding(top = 16.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Button(onClick = { session.connect() }) { Text("Tentar de novo") }
                    OutlinedButton(onClick = onExit) { Text("Voltar") }
                }
                if (session.authFailed) {
                    TextButton(onClick = onEditProfile) { Text("Editar conexão") }
                }
            }

            RfbSession.Status.Connected -> {
                Column(
                    modifier = Modifier.align(Alignment.TopEnd).padding(8.dp),
                    horizontalAlignment = Alignment.End,
                ) {
                    FilledTonalIconButton(onClick = { menuOpen = !menuOpen }) {
                        Icon(Icons.Default.Menu, contentDescription = "Menu da sessão")
                    }
                    if (menuOpen) {
                        Surface(shape = RoundedCornerShape(12.dp), tonalElevation = 6.dp, modifier = Modifier.padding(top = 4.dp)) {
                            Column(modifier = Modifier.padding(4.dp)) {
                                TextButton(onClick = {
                                    menuOpen = false
                                    if (kbVisible) surfaceRef[0]?.hideKeyboard() else surfaceRef[0]?.showKeyboard()
                                    kbVisible = !kbVisible
                                }) { Text(if (kbVisible) "Ocultar teclado" else "Teclado") }
                                TextButton(onClick = { menuOpen = false; keysBar = !keysBar }) {
                                    Text(if (keysBar) "Ocultar teclas especiais" else "Teclas especiais")
                                }
                                TextButton(onClick = { menuOpen = false; session.touchpadMode = !session.touchpadMode }) {
                                    Text(if (session.touchpadMode) "Modo: touchpad (trocar p/ toque direto)" else "Modo: toque direto (trocar p/ touchpad)")
                                }
                                TextButton(onClick = { menuOpen = false; surfaceRef[0]?.fitToScreen() }) { Text("Ajustar à tela") }
                                TextButton(onClick = { menuOpen = false; onExit() }) { Text("Desconectar") }
                            }
                        }
                    }
                }

                if (keysBar) {
                    Surface(
                        modifier = Modifier.align(Alignment.BottomCenter).fillMaxWidth(),
                        tonalElevation = 6.dp,
                    ) {
                        SpecialKeys(session)
                    }
                }
            }
        }
    }
}

@Composable
private fun CenterCard(content: @Composable () -> Unit) {
    Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        Surface(
            shape = RoundedCornerShape(16.dp),
            tonalElevation = 6.dp,
            modifier = Modifier.padding(24.dp),
        ) {
            Column(
                modifier = Modifier.padding(24.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) { content() }
        }
    }
}

@Composable
private fun SpecialKeys(session: RfbSession) {
    Row(
        modifier = Modifier.horizontalScroll(rememberScrollState()).padding(horizontal = 6.dp, vertical = 4.dp),
        horizontalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        KeyButton("Esc") { session.tapKey(KeySym.ESCAPE) }
        KeyButton("Tab") { session.tapKey(KeySym.TAB) }
        ModButton("Ctrl", session.ctrl) { session.cycleModifier(Mod.Ctrl) }
        ModButton("Alt", session.alt) { session.cycleModifier(Mod.Alt) }
        ModButton("Shift", session.shift) { session.cycleModifier(Mod.Shift) }
        ModButton("Super", session.superKey) { session.cycleModifier(Mod.Super) }
        KeyButton("←") { session.tapKey(KeySym.LEFT) }
        KeyButton("↑") { session.tapKey(KeySym.UP) }
        KeyButton("↓") { session.tapKey(KeySym.DOWN) }
        KeyButton("→") { session.tapKey(KeySym.RIGHT) }
        KeyButton("Home") { session.tapKey(KeySym.HOME) }
        KeyButton("End") { session.tapKey(KeySym.END) }
        KeyButton("PgUp") { session.tapKey(KeySym.PAGE_UP) }
        KeyButton("PgDn") { session.tapKey(KeySym.PAGE_DOWN) }
        KeyButton("Ins") { session.tapKey(KeySym.INSERT) }
        KeyButton("Del") { session.tapKey(KeySym.DELETE) }
        for (n in 1..12) {
            KeyButton("F$n") { session.tapKey(KeySym.F1 + n - 1) }
        }
    }
}

private val keyPadding = PaddingValues(horizontal = 10.dp)

@Composable
private fun KeyButton(label: String, onClick: () -> Unit) {
    OutlinedButton(onClick = onClick, contentPadding = keyPadding, modifier = Modifier.height(36.dp)) {
        Text(label, fontSize = 13.sp)
    }
}

@Composable
private fun ModButton(label: String, state: ModState, onClick: () -> Unit) {
    val text = if (state == ModState.Locked) "$label ■" else label
    when (state) {
        ModState.Off -> OutlinedButton(onClick = onClick, contentPadding = keyPadding, modifier = Modifier.height(36.dp)) {
            Text(text, fontSize = 13.sp)
        }
        ModState.Once -> FilledTonalButton(onClick = onClick, contentPadding = keyPadding, modifier = Modifier.height(36.dp)) {
            Text(text, fontSize = 13.sp)
        }
        ModState.Locked -> Button(onClick = onClick, contentPadding = keyPadding, modifier = Modifier.height(36.dp)) {
            Text(text, fontSize = 13.sp)
        }
    }
}
