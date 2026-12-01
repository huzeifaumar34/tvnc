package dev.tvnc.rfb

/** Callbacks chamados pelo núcleo C++ (a partir da thread de rede). */
interface RfbListener {
    fun onState(state: Int, error: Int, message: String)
    fun onFrameUpdated()
    fun onResize(w: Int, h: Int)
    fun onCursor(rgba: ByteArray, w: Int, h: Int, hx: Int, hy: Int)
    fun onClipboard(text: String)
    fun onBell()
}
