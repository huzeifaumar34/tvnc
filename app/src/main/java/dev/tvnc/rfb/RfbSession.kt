package dev.tvnc.rfb

import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import dev.tvnc.data.Profile
import dev.tvnc.input.KeySym

class CursorData(val rgba: ByteArray, val w: Int, val h: Int, val hx: Int, val hy: Int)

enum class ModState { Off, Once, Locked }
enum class Modifier { Ctrl, Alt, Shift, Super }

/**
 * Uma sessão VNC: guarda o handle nativo, o estado observável pela interface
 * e encaminha entrada (ponteiro/teclado) ao núcleo C++.
 */
class RfbSession(val profile: Profile) : RfbListener {
    enum class Status { Connecting, Connected, Disconnected, Error }

    // ---- estado observável (só alterado na thread principal) ----
    var status by mutableStateOf(Status.Connecting)
        private set
    var errorMessage by mutableStateOf("")
        private set
    var authFailed by mutableStateOf(false)
        private set
    var touchpadMode by mutableStateOf(profile.touchpad)
    var ctrl by mutableStateOf(ModState.Off)
        private set
    var alt by mutableStateOf(ModState.Off)
        private set
    var shift by mutableStateOf(ModState.Off)
        private set
    var superKey by mutableStateOf(ModState.Off)
        private set

    // ---- lidos pela thread GL / toque ----
    @Volatile var fbWidth = 0
    @Volatile var fbHeight = 0
    @Volatile var cursor: CursorData? = null
    @Volatile var cursorVersion = 0
    @Volatile var pointerX = 0
    @Volatile var pointerY = 0
    @Volatile var renderRequest: (() -> Unit)? = null

    private val main = Handler(Looper.getMainLooper())
    private val lock = Any()
    @Volatile private var closed = false
    private val handle: Long = RfbNative.create(this)

    fun connect() {
        status = Status.Connecting
        errorMessage = ""
        authFailed = false
        synchronized(lock) {
            if (!closed) RfbNative.connect(handle, profile.host, profile.port, profile.password)
        }
    }

    fun close() {
        synchronized(lock) {
            if (closed) return
            closed = true
        }
        renderRequest = null
        // O encerramento espera a thread de rede terminar; faz isso fora da thread principal.
        Thread {
            RfbNative.disconnect(handle)
            RfbNative.destroy(handle)
        }.start()
    }

    // ---- entrada ----
    fun pointer(x: Int, y: Int, mask: Int) {
        pointerX = x
        pointerY = y
        synchronized(lock) {
            if (!closed) RfbNative.sendPointer(handle, x, y, mask)
        }
        renderRequest?.invoke()
    }

    fun key(keysym: Int, down: Boolean) {
        synchronized(lock) {
            if (!closed) RfbNative.sendKey(handle, keysym, down)
        }
    }

    /** Pressiona e solta uma tecla aplicando os modificadores "grudentes" ativos. */
    fun tapKey(keysym: Int) {
        if (keysym == 0) return
        val mods = ArrayList<Int>(4)
        if (ctrl != ModState.Off) mods.add(KeySym.CONTROL_L)
        if (alt != ModState.Off) mods.add(KeySym.ALT_L)
        if (shift != ModState.Off) mods.add(KeySym.SHIFT_L)
        if (superKey != ModState.Off) mods.add(KeySym.SUPER_L)
        for (m in mods) key(m, true)
        key(keysym, true)
        key(keysym, false)
        for (m in mods.asReversed()) key(m, false)
        if (ctrl == ModState.Once) ctrl = ModState.Off
        if (alt == ModState.Once) alt = ModState.Off
        if (shift == ModState.Once) shift = ModState.Off
        if (superKey == ModState.Once) superKey = ModState.Off
    }

    fun modState(m: Modifier): ModState = when (m) {
        Modifier.Ctrl -> ctrl
        Modifier.Alt -> alt
        Modifier.Shift -> shift
        Modifier.Super -> superKey
    }

    /** Desligado -> próxima tecla -> travado -> desligado. */
    fun cycleModifier(m: Modifier) {
        val next = when (modState(m)) {
            ModState.Off -> ModState.Once
            ModState.Once -> ModState.Locked
            ModState.Locked -> ModState.Off
        }
        when (m) {
            Modifier.Ctrl -> ctrl = next
            Modifier.Alt -> alt = next
            Modifier.Shift -> shift = next
            Modifier.Super -> superKey = next
        }
    }

    // ---- renderização (thread GL) ----
    fun uploadFrame(texture: Int): Int = synchronized(lock) {
        if (closed) -1 else RfbNative.uploadFrame(handle, texture)
    }

    fun invalidateFrame() {
        synchronized(lock) {
            if (!closed) RfbNative.invalidateFrame(handle)
        }
    }

    fun reportGpuLimit() {
        main.post {
            if (status == Status.Connected) {
                status = Status.Error
                errorMessage = "A tela remota é maior que o limite de textura da GPU deste aparelho. " +
                    "Reduza a resolução do servidor VNC (ex.: vncserver -geometry 1280x720)."
            }
        }
    }

    // ---- RfbListener (thread de rede) ----
    override fun onState(state: Int, error: Int, message: String) {
        main.post {
            if (closed) return@post
            when (state) {
                0 -> if (status != Status.Error) status = Status.Disconnected
                1, 2, 3, 4 -> status = Status.Connecting
                5 -> status = Status.Connected
                6 -> {
                    status = Status.Error
                    errorMessage = message
                    authFailed = error == 3
                }
            }
        }
    }

    override fun onFrameUpdated() {
        renderRequest?.invoke()
    }

    override fun onResize(w: Int, h: Int) {
        fbWidth = w
        fbHeight = h
        pointerX = pointerX.coerceIn(0, maxOf(0, w - 1))
        pointerY = pointerY.coerceIn(0, maxOf(0, h - 1))
        renderRequest?.invoke()
    }

    override fun onCursor(rgba: ByteArray, w: Int, h: Int, hx: Int, hy: Int) {
        cursor = if (w > 0 && h > 0) CursorData(rgba, w, h, hx, hy) else null
        cursorVersion++
        renderRequest?.invoke()
    }

    override fun onClipboard(text: String) { /* v2 */ }

    override fun onBell() { /* v2 */ }
}
