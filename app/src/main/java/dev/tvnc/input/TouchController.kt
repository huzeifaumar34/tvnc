package dev.tvnc.input

import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import dev.tvnc.render.ViewTransform
import dev.tvnc.rfb.RfbSession
import kotlin.math.abs
import kotlin.math.hypot

/**
 * Converte toques em eventos de mouse.
 *
 * Modo toque direto: toque = clique, toque longo = botão direito, arrastar = selecionar/mover.
 * Modo touchpad: o dedo move o cursor de forma relativa; toque = clique; dois dedos = botão direito.
 * Dois dedos: pinça = zoom; arrastar = rolagem (ou deslocar a visão se houver zoom).
 */
class TouchController(
    private val view: View,
    private val t: ViewTransform,
    private val redraw: () -> Unit,
) {
    var session: RfbSession? = null
    var naturalScroll = true
    var sensitivity = 1.5f

    private enum class Mode { Idle, Pending, Dragging, LongDone, Two, Ignore }

    private var mode = Mode.Idle
    private val density = view.resources.displayMetrics.density
    private val slop = ViewConfiguration.get(view.context).scaledTouchSlop.toFloat()

    private var downX = 0f
    private var downY = 0f
    private var downTime = 0L
    private var lastX = 0f
    private var lastY = 0f
    private var lastTapTime = 0L
    private var lastTapX = 0f
    private var lastTapY = 0f
    private var cx = 0f // cursor virtual (modo touchpad), em coordenadas remotas
    private var cy = 0f
    private var buttons = 0

    private var twoStart = 0L
    private var twoMoved = false
    private var pinching = false
    private var startDist = 0f
    private var prevDist = 0f
    private var startCx = 0f
    private var startCy = 0f
    private var prevCx = 0f
    private var prevCy = 0f
    private var scrollAccum = 0f

    private val longPress = Runnable {
        val s = session ?: return@Runnable
        if (mode == Mode.Pending && !s.touchpadMode) {
            val x = t.toRemoteX(downX)
            val y = t.toRemoteY(downY)
            s.pointer(x, y, BTN_RIGHT)
            s.pointer(x, y, 0)
            mode = Mode.LongDone
            view.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
        }
    }

    fun onTouch(e: MotionEvent): Boolean {
        val s = session ?: return true
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                downX = e.x; downY = e.y; lastX = e.x; lastY = e.y
                downTime = e.eventTime
                cx = s.pointerX.toFloat()
                cy = s.pointerY.toFloat()
                mode = Mode.Pending
                if (s.touchpadMode) {
                    // toque seguido de novo toque (e segurar) = arrastar com o botão pressionado
                    if (e.eventTime - lastTapTime < 300 && hypot(e.x - lastTapX, e.y - lastTapY) < slop * 4) {
                        buttons = BTN_LEFT
                        s.pointer(cx.toInt(), cy.toInt(), buttons)
                        mode = Mode.Dragging
                    }
                } else {
                    view.postDelayed(longPress, 500)
                }
            }

            MotionEvent.ACTION_POINTER_DOWN -> {
                view.removeCallbacks(longPress)
                if (e.pointerCount == 2 && mode != Mode.Ignore) {
                    release(s)
                    enterTwo(e)
                } else {
                    release(s)
                    mode = Mode.Ignore
                }
            }

            MotionEvent.ACTION_MOVE -> when (mode) {
                Mode.Pending -> if (hypot(e.x - downX, e.y - downY) > slop) {
                    view.removeCallbacks(longPress)
                    mode = Mode.Dragging
                    if (!s.touchpadMode) {
                        buttons = BTN_LEFT
                        s.pointer(t.toRemoteX(downX), t.toRemoteY(downY), buttons)
                    }
                    dragMove(s, e)
                }
                Mode.Dragging -> dragMove(s, e)
                Mode.Two -> if (e.pointerCount >= 2) twoMove(s, e)
                else -> {}
            }

            MotionEvent.ACTION_POINTER_UP -> {
                if (mode == Mode.Two) {
                    if (!twoMoved && e.eventTime - twoStart < 350 && s.touchpadMode) {
                        s.pointer(cx.toInt(), cy.toInt(), BTN_RIGHT)
                        s.pointer(cx.toInt(), cy.toInt(), 0)
                    }
                    mode = Mode.Ignore
                }
            }

            MotionEvent.ACTION_UP -> {
                view.removeCallbacks(longPress)
                when (mode) {
                    Mode.Pending -> {
                        val x = if (s.touchpadMode) cx.toInt() else t.toRemoteX(downX)
                        val y = if (s.touchpadMode) cy.toInt() else t.toRemoteY(downY)
                        s.pointer(x, y, BTN_LEFT)
                        s.pointer(x, y, 0)
                        lastTapTime = e.eventTime
                        lastTapX = e.x
                        lastTapY = e.y
                    }
                    Mode.Dragging -> release(s)
                    else -> {}
                }
                mode = Mode.Idle
            }

            MotionEvent.ACTION_CANCEL -> {
                view.removeCallbacks(longPress)
                release(s)
                mode = Mode.Idle
            }
        }
        return true
    }

    private fun release(s: RfbSession) {
        if (buttons != 0) {
            buttons = 0
            s.pointer(s.pointerX, s.pointerY, 0)
        }
    }

    private fun dragMove(s: RfbSession, e: MotionEvent) {
        if (s.touchpadMode) {
            val k = sensitivity / t.currentScale()
            val maxX = (s.fbWidth - 1).coerceAtLeast(0).toFloat()
            val maxY = (s.fbHeight - 1).coerceAtLeast(0).toFloat()
            cx = (cx + (e.x - lastX) * k).coerceIn(0f, maxX)
            cy = (cy + (e.y - lastY) * k).coerceIn(0f, maxY)
            lastX = e.x
            lastY = e.y
            s.pointer(cx.toInt(), cy.toInt(), buttons)
            t.ensureVisible(cx, cy)
            redraw()
        } else {
            s.pointer(t.toRemoteX(e.x), t.toRemoteY(e.y), buttons)
        }
    }

    private fun enterTwo(e: MotionEvent) {
        mode = Mode.Two
        twoStart = e.eventTime
        twoMoved = false
        pinching = false
        startDist = dist(e)
        prevDist = startDist
        startCx = (e.getX(0) + e.getX(1)) / 2f
        startCy = (e.getY(0) + e.getY(1)) / 2f
        prevCx = startCx
        prevCy = startCy
        scrollAccum = 0f
    }

    private fun twoMove(s: RfbSession, e: MotionEvent) {
        val d = dist(e)
        val mx = (e.getX(0) + e.getX(1)) / 2f
        val my = (e.getY(0) + e.getY(1)) / 2f

        if (!pinching && abs(d - startDist) > slop * 2) pinching = true
        if (!twoMoved && hypot(mx - startCx, my - startCy) > slop) twoMoved = true

        if (pinching) {
            twoMoved = true
            if (prevDist > 0f) t.zoomBy(d / prevDist, mx, my)
            t.panBy(mx - prevCx, my - prevCy)
            redraw()
        } else if (twoMoved) {
            val dx = mx - prevCx
            val dy = my - prevCy
            if (t.isZoomed()) {
                t.panBy(dx, dy)
                redraw()
            } else {
                scrollAccum += dy
                val step = 24f * density
                while (abs(scrollAccum) >= step) {
                    val wheelUp = (scrollAccum > 0f) == naturalScroll
                    val x = if (s.touchpadMode) cx.toInt() else t.toRemoteX(mx)
                    val y = if (s.touchpadMode) cy.toInt() else t.toRemoteY(my)
                    s.pointer(x, y, if (wheelUp) BTN_WHEEL_UP else BTN_WHEEL_DOWN)
                    s.pointer(x, y, 0)
                    scrollAccum -= if (scrollAccum > 0f) step else -step
                }
            }
        }
        prevDist = d
        prevCx = mx
        prevCy = my
    }

    private fun dist(e: MotionEvent): Float = hypot(e.getX(0) - e.getX(1), e.getY(0) - e.getY(1))

    private companion object {
        const val BTN_LEFT = 1
        const val BTN_RIGHT = 4
        const val BTN_WHEEL_UP = 8
        const val BTN_WHEEL_DOWN = 16
    }
}
