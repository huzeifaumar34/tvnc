package dev.tvnc.rfb

/** Ponte JNI para a biblioteca nativa libtvnc.so (núcleo RFB em C++). */
object RfbNative {
    init {
        System.loadLibrary("tvnc")
    }

    external fun create(listener: RfbListener): Long
    external fun connect(handle: Long, host: String, port: Int, password: String)
    external fun disconnect(handle: Long)
    external fun destroy(handle: Long)
    external fun sendPointer(handle: Long, x: Int, y: Int, mask: Int)
    external fun sendKey(handle: Long, keysym: Int, down: Boolean)

    /** Thread GL. 0 = nada novo, 1 = atualizado, 2 = textura recriada, 3 = tela maior que o limite da GPU. */
    external fun uploadFrame(handle: Long, texture: Int): Int
    external fun invalidateFrame(handle: Long)
}
