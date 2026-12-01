package dev.tvnc

import android.app.Application
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import dev.tvnc.data.AppPrefs
import dev.tvnc.data.Profile
import dev.tvnc.data.ProfileStore
import dev.tvnc.rfb.RfbSession

sealed interface Screen {
    data object Home : Screen
    data class Edit(val profile: Profile?) : Screen
    data object Session : Screen
    data object Settings : Screen
    data object Help : Screen
    data object About : Screen
}

class MainViewModel(app: Application) : AndroidViewModel(app) {
    private val store = ProfileStore(app)
    val prefs = AppPrefs(app)

    var profiles by mutableStateOf(store.load())
        private set
    var screen by mutableStateOf<Screen>(Screen.Home)
    var session by mutableStateOf<RfbSession?>(null)
        private set

    fun save(p: Profile) {
        store.upsert(p)
        profiles = store.load()
    }

    fun delete(p: Profile) {
        store.remove(p.id)
        profiles = store.load()
    }

    fun connect(p: Profile) {
        session?.close()
        val s = RfbSession(p)
        session = s
        screen = Screen.Session
        s.connect()
    }

    fun disconnect() {
        session?.close()
        session = null
        screen = Screen.Home
    }

    override fun onCleared() {
        session?.close()
        super.onCleared()
    }
}
