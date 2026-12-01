package dev.tvnc.render

import android.content.Context
import android.opengl.GLSurfaceView
import android.text.InputType
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputMethodManager
import dev.tvnc.input.KeySym
import dev.tvnc.input.TouchController
import dev.tvnc.rfb.RfbSession

/** Superfície OpenGL com a tela remota; trata toque, teclado virtual e teclado físico. */
class RemoteSurface(context: Context) : GLSurfaceView(context) {
    val transform = ViewTransform()
    private val renderer = RemoteRenderer(transform)
    private val touch = TouchController(this, transform) { requestRender() }

    var session: RfbSession? = null
        set(value) {
            field = value
            renderer.session = value
            touch.session = value
            value?.renderRequest = { requestRender() }
            requestRender()
        }

    var naturalScroll: Boolean
        get() = touch.naturalScroll
        set(v) { touch.naturalScroll = v }

    var sensitivity: Float
        get() = touch.sensitivity
        set(v) { touch.sensitivity = v }

    init {
        setEGLContextClientVersion(2)
        setRenderer(renderer)
        renderMode = RENDERMODE_WHEN_DIRTY
        preserveEGLContextOnPause = true
        isFocusable = true
        isFocusableInTouchMode = true
    }

    fun fitToScreen() {
        transform.fit()
        requestRender()
    }

    fun showKeyboard() {
        requestFocus()
        context.getSystemService(InputMethodManager::class.java)?.showSoftInput(this, 0)
    }

    fun hideKeyboard() {
        context.getSystemService(InputMethodManager::class.java)?.hideSoftInputFromWindow(windowToken, 0)
    }

    override fun onWindowVisibilityChanged(visibility: Int) {
        super.onWindowVisibilityChanged(visibility)
        if (visibility == VISIBLE) onResume() else onPause()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean = touch.onTouch(event)

    // ---- teclado físico ----
    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        val s = session
        if (s != null && keyCode != KeyEvent.KEYCODE_BACK) {
            val ks = KeySym.fromKeyEvent(event)
            if (ks != 0) {
                s.key(ks, true)
                return true
            }
        }
        return super.onKeyDown(keyCode, event)
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        val s = session
        if (s != null && keyCode != KeyEvent.KEYCODE_BACK) {
            val ks = KeySym.fromKeyEvent(event)
            if (ks != 0) {
                s.key(ks, false)
                return true
            }
        }
        return super.onKeyUp(keyCode, event)
    }

    // ---- teclado virtual (IME) ----
    override fun onCheckIsTextEditor(): Boolean = true

    override fun onCreateInputConnection(outAttrs: EditorInfo): InputConnection {
        outAttrs.inputType = InputType.TYPE_CLASS_TEXT or
            InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD or
            InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN or EditorInfo.IME_FLAG_NO_EXTRACT_UI or
            EditorInfo.IME_ACTION_NONE
        return RemoteInputConnection(this)
    }

    private inner class RemoteInputConnection(target: View) : BaseInputConnection(target, false) {
        private var composing = ""

        private fun typeText(text: CharSequence) {
            val s = session ?: return
            var i = 0
            while (i < text.length) {
                val cp = Character.codePointAt(text, i)
                i += Character.charCount(cp)
                s.tapKey(KeySym.fromUnicode(cp))
            }
        }

        override fun commitText(text: CharSequence?, newCursorPosition: Int): Boolean {
            composing = ""
            if (text != null) typeText(text)
            return true
        }

        override fun setComposingText(text: CharSequence?, newCursorPosition: Int): Boolean {
            composing = text?.toString() ?: ""
            return true
        }

        override fun finishComposingText(): Boolean {
            if (composing.isNotEmpty()) typeText(composing)
            composing = ""
            return true
        }

        override fun deleteSurroundingText(beforeLength: Int, afterLength: Int): Boolean {
            val s = session ?: return true
            if (composing.isNotEmpty()) {
                composing = ""
                return true
            }
            repeat(beforeLength) { s.tapKey(KeySym.BACKSPACE) }
            repeat(afterLength) { s.tapKey(KeySym.DELETE) }
            return true
        }

        override fun sendKeyEvent(event: KeyEvent): Boolean {
            val s = session ?: return false
            if (event.action == KeyEvent.ACTION_DOWN) {
                val ks = KeySym.fromKeyEvent(event)
                if (ks != 0) s.tapKey(ks)
            }
            return true
        }
    }
}
