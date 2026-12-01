package dev.tvnc.render

import android.opengl.GLES20
import android.opengl.GLSurfaceView
import dev.tvnc.rfb.RfbSession
import java.nio.ByteBuffer
import java.nio.ByteOrder
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.max

/** Desenha a tela remota (textura) e o cursor. Zoom e deslocamento são feitos na GPU. */
class RemoteRenderer(private val transform: ViewTransform) : GLSurfaceView.Renderer {
    @Volatile var session: RfbSession? = null

    private var program = 0
    private var aPos = 0
    private var aUv = 0
    private var uInv = 0
    private var uTex = 0
    private var uOpaque = 0
    private val tex = IntArray(2) // 0 = tela remota, 1 = cursor
    private val verts = FloatArray(16)
    private val quad = ByteBuffer.allocateDirect(16 * 4).order(ByteOrder.nativeOrder()).asFloatBuffer()
    private val params = FloatArray(7)
    private var lastFilter = -1
    private var cursorVer = -1
    private var viewW = 1
    private var viewH = 1

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        program = buildProgram()
        aPos = GLES20.glGetAttribLocation(program, "aPos")
        aUv = GLES20.glGetAttribLocation(program, "aUv")
        uInv = GLES20.glGetUniformLocation(program, "uInv")
        uTex = GLES20.glGetUniformLocation(program, "uTex")
        uOpaque = GLES20.glGetUniformLocation(program, "uOpaque")

        GLES20.glGenTextures(2, tex, 0)
        for (i in 0..1) {
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, tex[i])
            val f = if (i == 1) GLES20.GL_NEAREST else GLES20.GL_LINEAR
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, f)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, f)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
        }
        lastFilter = -1
        cursorVer = -1
        GLES20.glClearColor(0f, 0f, 0f, 1f)
        session?.invalidateFrame() // contexto novo: a textura precisa ser reenviada
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        GLES20.glViewport(0, 0, width, height)
        viewW = max(1, width)
        viewH = max(1, height)
        transform.setViewSize(width.toFloat(), height.toFloat())
    }

    override fun onDrawFrame(gl: GL10?) {
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
        val s = session ?: return
        val r = s.uploadFrame(tex[0])
        if (r == 3) {
            s.reportGpuLimit()
            return
        }
        val fw = s.fbWidth
        val fh = s.fbHeight
        if (r < 0 || fw <= 0 || fh <= 0) return

        transform.setFbSize(fw, fh)
        transform.read(params)
        val scale = params[4]
        val tx = params[5]
        val ty = params[6]

        GLES20.glUseProgram(program)
        GLES20.glUniform2f(uInv, 2f / viewW, 2f / viewH)

        val filter = if (scale >= 1.5f) GLES20.GL_NEAREST else GLES20.GL_LINEAR
        if (filter != lastFilter) {
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, tex[0])
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, filter)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, filter)
            lastFilter = filter
        }
        drawQuad(tex[0], tx, ty, fw * scale, fh * scale, true)

        val c = s.cursor
        if (c != null) {
            if (cursorVer != s.cursorVersion) {
                cursorVer = s.cursorVersion
                GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, tex[1])
                GLES20.glPixelStorei(GLES20.GL_UNPACK_ALIGNMENT, 1)
                val buf = ByteBuffer.allocateDirect(c.rgba.size)
                buf.put(c.rgba)
                buf.position(0)
                GLES20.glTexImage2D(
                    GLES20.GL_TEXTURE_2D, 0, GLES20.GL_RGBA, c.w, c.h, 0,
                    GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, buf
                )
            }
            val cs = max(scale, 1f)
            val px = tx + (s.pointerX + 0.5f) * scale
            val py = ty + (s.pointerY + 0.5f) * scale
            GLES20.glEnable(GLES20.GL_BLEND)
            GLES20.glBlendFunc(GLES20.GL_SRC_ALPHA, GLES20.GL_ONE_MINUS_SRC_ALPHA)
            drawQuad(tex[1], px - c.hx * cs, py - c.hy * cs, c.w * cs, c.h * cs, false)
            GLES20.glDisable(GLES20.GL_BLEND)
        }
    }

    private fun drawQuad(texId: Int, x: Float, y: Float, w: Float, h: Float, opaque: Boolean) {
        val v = verts
        // x, y, u, v por vértice (triangle strip); v=0 é o topo da imagem
        v[0] = x;     v[1] = y;     v[2] = 0f; v[3] = 0f
        v[4] = x + w; v[5] = y;     v[6] = 1f; v[7] = 0f
        v[8] = x;     v[9] = y + h; v[10] = 0f; v[11] = 1f
        v[12] = x + w; v[13] = y + h; v[14] = 1f; v[15] = 1f
        quad.position(0)
        quad.put(v)

        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, texId)
        GLES20.glUniform1i(uTex, 0)
        GLES20.glUniform1f(uOpaque, if (opaque) 1f else 0f)
        quad.position(0)
        GLES20.glVertexAttribPointer(aPos, 2, GLES20.GL_FLOAT, false, 16, quad)
        GLES20.glEnableVertexAttribArray(aPos)
        quad.position(2)
        GLES20.glVertexAttribPointer(aUv, 2, GLES20.GL_FLOAT, false, 16, quad)
        GLES20.glEnableVertexAttribArray(aUv)
        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
    }

    private fun compile(type: Int, src: String): Int {
        val s = GLES20.glCreateShader(type)
        GLES20.glShaderSource(s, src)
        GLES20.glCompileShader(s)
        return s
    }

    private fun buildProgram(): Int {
        val p = GLES20.glCreateProgram()
        GLES20.glAttachShader(p, compile(GLES20.GL_VERTEX_SHADER, VERTEX))
        GLES20.glAttachShader(p, compile(GLES20.GL_FRAGMENT_SHADER, FRAGMENT))
        GLES20.glLinkProgram(p)
        return p
    }

    private companion object {
        const val VERTEX = """
            attribute vec2 aPos;
            attribute vec2 aUv;
            uniform vec2 uInv;
            varying vec2 vUv;
            void main() {
                vUv = aUv;
                gl_Position = vec4(aPos.x * uInv.x - 1.0, 1.0 - aPos.y * uInv.y, 0.0, 1.0);
            }
        """
        const val FRAGMENT = """
            precision mediump float;
            varying vec2 vUv;
            uniform sampler2D uTex;
            uniform float uOpaque;
            void main() {
                vec4 c = texture2D(uTex, vUv);
                gl_FragColor = uOpaque > 0.5 ? vec4(c.rgb, 1.0) : c;
            }
        """
    }
}
