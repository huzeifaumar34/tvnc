package dev.tvnc.data

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/** Preferências gerais do app (observáveis pelo Compose). */
class AppPrefs(context: Context) {
    private val sp = context.getSharedPreferences("settings", Context.MODE_PRIVATE)

    var fullscreen by mutableStateOf(sp.getBoolean("fullscreen", true))
        private set
    var keepScreenOn by mutableStateOf(sp.getBoolean("keepScreenOn", true))
        private set
    var naturalScroll by mutableStateOf(sp.getBoolean("naturalScroll", true))
        private set
    var sensitivity by mutableFloatStateOf(sp.getFloat("sensitivity", 1.5f))
        private set

    fun updateFullscreen(v: Boolean) { fullscreen = v; sp.edit().putBoolean("fullscreen", v).apply() }
    fun updateKeepScreenOn(v: Boolean) { keepScreenOn = v; sp.edit().putBoolean("keepScreenOn", v).apply() }
    fun updateNaturalScroll(v: Boolean) { naturalScroll = v; sp.edit().putBoolean("naturalScroll", v).apply() }
    fun updateSensitivity(v: Float) { sensitivity = v; sp.edit().putFloat("sensitivity", v).apply() }
}
