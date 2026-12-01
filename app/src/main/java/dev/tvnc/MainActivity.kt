package dev.tvnc

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.viewModels
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.platform.LocalContext
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import dev.tvnc.ui.AboutScreen
import dev.tvnc.ui.EditScreen
import dev.tvnc.ui.HelpScreen
import dev.tvnc.ui.HomeScreen
import dev.tvnc.ui.SessionScreen
import dev.tvnc.ui.SettingsScreen
import dev.tvnc.ui.TvncTheme

class MainActivity : ComponentActivity() {
    private val vm: MainViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            TvncTheme {
                TvncApp(vm)
            }
        }
    }
}

@Composable
private fun TvncApp(vm: MainViewModel) {
    val activity = LocalContext.current as ComponentActivity
    val screen = vm.screen

    // Tela cheia (imersivo) só durante a sessão
    val immersive = screen is Screen.Session && vm.prefs.fullscreen
    LaunchedEffect(immersive) {
        val c = WindowCompat.getInsetsController(activity.window, activity.window.decorView)
        if (immersive) {
            c.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            c.hide(WindowInsetsCompat.Type.systemBars())
        } else {
            c.show(WindowInsetsCompat.Type.systemBars())
        }
    }

    when (screen) {
        Screen.Home -> HomeScreen(
            profiles = vm.profiles,
            onConnect = { vm.connect(it) },
            onAdd = { vm.screen = Screen.Edit(null) },
            onEdit = { vm.screen = Screen.Edit(it) },
            onDelete = { vm.delete(it) },
            onSettings = { vm.screen = Screen.Settings },
            onHelp = { vm.screen = Screen.Help },
            onAbout = { vm.screen = Screen.About },
        )

        is Screen.Edit -> {
            BackHandler { vm.screen = Screen.Home }
            EditScreen(
                profile = screen.profile,
                onSave = {
                    vm.save(it)
                    vm.screen = Screen.Home
                },
                onCancel = { vm.screen = Screen.Home },
            )
        }

        Screen.Session -> {
            val s = vm.session
            if (s == null) {
                LaunchedEffect(Unit) { vm.screen = Screen.Home }
            } else {
                BackHandler { vm.disconnect() }
                SessionScreen(
                    session = s,
                    prefs = vm.prefs,
                    onExit = { vm.disconnect() },
                    onEditProfile = {
                        val p = s.profile
                        vm.disconnect()
                        vm.screen = Screen.Edit(p)
                    },
                )
            }
        }

        Screen.Settings -> {
            BackHandler { vm.screen = Screen.Home }
            SettingsScreen(prefs = vm.prefs, onBack = { vm.screen = Screen.Home })
        }

        Screen.Help -> {
            BackHandler { vm.screen = Screen.Home }
            HelpScreen(onBack = { vm.screen = Screen.Home })
        }

        Screen.About -> {
            BackHandler { vm.screen = Screen.Home }
            AboutScreen(onBack = { vm.screen = Screen.Home })
        }
    }
}
