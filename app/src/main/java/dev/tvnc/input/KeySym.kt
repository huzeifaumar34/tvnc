package dev.tvnc.input

import android.view.KeyEvent

/** Constantes keysym do X11 e conversões a partir de caracteres e de teclas do Android. */
object KeySym {
    const val BACKSPACE = 0xFF08
    const val TAB = 0xFF09
    const val RETURN = 0xFF0D
    const val ESCAPE = 0xFF1B
    const val DELETE = 0xFFFF
    const val HOME = 0xFF50
    const val LEFT = 0xFF51
    const val UP = 0xFF52
    const val RIGHT = 0xFF53
    const val DOWN = 0xFF54
    const val PAGE_UP = 0xFF55
    const val PAGE_DOWN = 0xFF56
    const val END = 0xFF57
    const val INSERT = 0xFF63
    const val F1 = 0xFFBE
    const val SHIFT_L = 0xFFE1
    const val CONTROL_L = 0xFFE3
    const val ALT_L = 0xFFE9
    const val SUPER_L = 0xFFEB

    /** Caractere Unicode -> keysym. Retorna 0 se não houver tecla correspondente. */
    fun fromUnicode(cp: Int): Int = when {
        cp == 10 || cp == 13 -> RETURN
        cp == 9 -> TAB
        cp == 8 -> BACKSPACE
        cp < 0x20 || cp == 0x7F -> 0
        cp in 0x20..0x7E -> cp
        cp in 0xA0..0xFF -> cp
        else -> 0x01000000 + cp
    }

    /** Tecla do Android -> keysym (0 se não mapeada). A tecla Voltar fica de fora de propósito. */
    fun fromKeyEvent(e: KeyEvent): Int {
        val k = e.keyCode
        return when (k) {
            KeyEvent.KEYCODE_DEL -> BACKSPACE
            KeyEvent.KEYCODE_FORWARD_DEL -> DELETE
            KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> RETURN
            KeyEvent.KEYCODE_TAB -> TAB
            KeyEvent.KEYCODE_ESCAPE -> ESCAPE
            KeyEvent.KEYCODE_DPAD_LEFT -> LEFT
            KeyEvent.KEYCODE_DPAD_UP -> UP
            KeyEvent.KEYCODE_DPAD_RIGHT -> RIGHT
            KeyEvent.KEYCODE_DPAD_DOWN -> DOWN
            KeyEvent.KEYCODE_MOVE_HOME -> HOME
            KeyEvent.KEYCODE_MOVE_END -> END
            KeyEvent.KEYCODE_PAGE_UP -> PAGE_UP
            KeyEvent.KEYCODE_PAGE_DOWN -> PAGE_DOWN
            KeyEvent.KEYCODE_INSERT -> INSERT
            KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> SHIFT_L
            KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> CONTROL_L
            KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> ALT_L
            KeyEvent.KEYCODE_META_LEFT, KeyEvent.KEYCODE_META_RIGHT -> SUPER_L
            KeyEvent.KEYCODE_SPACE -> 0x20
            in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F12 -> F1 + (k - KeyEvent.KEYCODE_F1)
            else -> {
                val strip = (KeyEvent.META_CTRL_MASK or KeyEvent.META_ALT_MASK or KeyEvent.META_META_MASK).inv()
                val cp = e.getUnicodeChar(e.metaState and strip)
                if (cp > 0 && (cp and Int.MIN_VALUE) == 0) fromUnicode(cp) else 0
            }
        }
    }
}
