package dev.tvnc.render

import kotlin.math.max
import kotlin.math.min

/**
 * Relação entre a tela remota e a tela do celular (zoom + deslocamento).
 * Compartilhada entre a thread de toque e a thread GL, por isso tudo é sincronizado.
 */
class ViewTransform {
    private var viewW = 0f
    private var viewH = 0f
    private var fbW = 0
    private var fbH = 0
    private var scale = 1f
    private var tx = 0f
    private var ty = 0f
    private var fitMode = true

    @Synchronized fun setViewSize(w: Float, h: Float) {
        viewW = w
        viewH = h
        relayout()
    }

    @Synchronized fun setFbSize(w: Int, h: Int) {
        if (w == fbW && h == fbH) return
        fbW = w
        fbH = h
        fitMode = true
        relayout()
    }

    /** Ajusta a tela remota inteira à tela do celular. */
    @Synchronized fun fit() {
        fitMode = true
        relayout()
    }

    @Synchronized fun isZoomed(): Boolean = !fitMode

    @Synchronized fun currentScale(): Float = scale

    /** Preenche [viewW, viewH, fbW, fbH, scale, tx, ty]. */
    @Synchronized fun read(out: FloatArray) {
        out[0] = viewW
        out[1] = viewH
        out[2] = fbW.toFloat()
        out[3] = fbH.toFloat()
        out[4] = scale
        out[5] = tx
        out[6] = ty
    }

    @Synchronized fun zoomBy(factor: Float, focusX: Float, focusY: Float) {
        val fs = fitScale()
        val ns = (scale * factor).coerceIn(fs, maxScale(fs))
        val k = ns / scale
        tx = focusX - (focusX - tx) * k
        ty = focusY - (focusY - ty) * k
        scale = ns
        fitMode = ns <= fs * 1.001f
        clamp()
    }

    @Synchronized fun panBy(dx: Float, dy: Float) {
        tx += dx
        ty += dy
        clamp()
    }

    @Synchronized fun toRemoteX(vx: Float): Int =
        if (fbW <= 0) 0 else ((vx - tx) / scale).toInt().coerceIn(0, fbW - 1)

    @Synchronized fun toRemoteY(vy: Float): Int =
        if (fbH <= 0) 0 else ((vy - ty) / scale).toInt().coerceIn(0, fbH - 1)

    /** Move a visão, se preciso, para o ponto remoto (rx, ry) continuar visível. */
    @Synchronized fun ensureVisible(rx: Float, ry: Float) {
        val margin = 24f
        val vx = tx + rx * scale
        val vy = ty + ry * scale
        if (vx < margin) tx += margin - vx
        if (vx > viewW - margin) tx -= vx - (viewW - margin)
        if (vy < margin) ty += margin - vy
        if (vy > viewH - margin) ty -= vy - (viewH - margin)
        clamp()
    }

    private fun fitScale(): Float =
        if (fbW > 0 && fbH > 0 && viewW > 0f && viewH > 0f) min(viewW / fbW, viewH / fbH) else 1f

    private fun maxScale(fs: Float): Float = max(fs * 8f, 3f)

    private fun relayout() {
        val fs = fitScale()
        scale = if (fitMode) fs else scale.coerceIn(fs, maxScale(fs))
        clamp()
    }

    private fun clamp() {
        val cw = fbW * scale
        val ch = fbH * scale
        tx = if (cw <= viewW) (viewW - cw) / 2f else tx.coerceIn(viewW - cw, 0f)
        ty = if (ch <= viewH) (viewH - ch) / 2f else ty.coerceIn(viewH - ch, 0f)
    }
}
