package br.multidisplay.android.ui

import android.annotation.SuppressLint
import android.content.Context
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.ViewGroup
import br.multidisplay.android.core.DeviceController
import br.multidisplay.android.core.PixelSize
import kotlin.math.roundToInt

/**
 * Área da tela que pertence ao computador: mostra a imagem centralizada, sem distorcer, e entrega
 * os toques ao motor em pixels desta área. O motor descarta os que caem nas margens.
 */
@SuppressLint("ViewConstructor") // criada só pelo código, nunca por um layout em XML
internal class ScreenArea(context: Context, private val controller: DeviceController) :
    ViewGroup(context), SurfaceHolder.Callback {

    private val surface = SurfaceView(context).also {
        it.holder.addCallback(this)
        addView(it)
    }
    private var picture = PixelSize(0, 0)
    private val ids = IntArray(MAX_POINTERS)
    private val positions = FloatArray(MAX_POINTERS * 2)

    /** Proporção da tela estendida no computador. */
    fun show(display: PixelSize) {
        if (picture == display) return
        picture = display
        requestLayout()
    }

    // As contas criam objetos pequenos, mas só ao abrir, girar ou trocar a imagem, nunca a cada quadro.
    @SuppressLint("DrawAllocation")
    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        val fitted = fit(picture, PixelSize(right - left, bottom - top))
        val x = (right - left - fitted.width) / 2
        val y = (bottom - top - fitted.height) / 2
        surface.layout(x, y, x + fitted.width, y + fitted.height)
    }

    @SuppressLint("DrawAllocation")
    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        super.onMeasure(widthMeasureSpec, heightMeasureSpec)
        val fitted = fit(picture, PixelSize(measuredWidth, measuredHeight))
        surface.measure(
            MeasureSpec.makeMeasureSpec(fitted.width, MeasureSpec.EXACTLY),
            MeasureSpec.makeMeasureSpec(fitted.height, MeasureSpec.EXACTLY),
        )
    }

    // Não há clique local a anunciar: cada contato é reproduzido no computador.
    @SuppressLint("ClickableViewAccessibility", "InlinedApi")
    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                // Sem esperar o próximo quadro da tela, o arrasto chega alguns milissegundos antes.
                if (event.actionMasked == MotionEvent.ACTION_DOWN) requestUnbufferedDispatch(event)
                send(event, DOWN, event.actionIndex)
            }
            MotionEvent.ACTION_MOVE -> sendAll(event, MOVE)
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                // O Android marca assim, a partir da versão 13, um contato que reconheceu como a palma.
                val palm = event.flags and MotionEvent.FLAG_CANCELED != 0
                send(event, if (palm) CANCEL else UP, event.actionIndex)
            }
            MotionEvent.ACTION_CANCEL -> sendAll(event, CANCEL)
        }
        return true
    }

    private fun send(event: MotionEvent, phase: Int, index: Int) {
        put(0, event, index)
        controller.touch(phase, ids, positions, 1)
    }

    private fun sendAll(event: MotionEvent, phase: Int) {
        val count = event.pointerCount.coerceAtMost(MAX_POINTERS)
        for (index in 0 until count) put(index, event, index)
        controller.touch(phase, ids, positions, count)
    }

    private fun put(slot: Int, event: MotionEvent, index: Int) {
        ids[slot] = event.getPointerId(index)
        positions[slot * 2] = event.getX(index)
        positions[slot * 2 + 1] = event.getY(index)
    }

    override fun surfaceCreated(holder: SurfaceHolder) = controller.setSurface(holder.surface)
    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) = Unit
    override fun surfaceDestroyed(holder: SurfaceHolder) = controller.setSurface(null)

    override fun onDetachedFromWindow() {
        controller.cancelTouch()
        super.onDetachedFromWindow()
    }

    private companion object {
        const val MAX_POINTERS = 10

        // Mesma ordem de TouchPhase em core/include/md/core/touch.hpp.
        const val DOWN = 0
        const val MOVE = 1
        const val UP = 2
        const val CANCEL = 3
    }
}

/** Maior tamanho com a proporção de `content` que cabe em `area`. Sem conteúdo, ocupa tudo. */
internal fun fit(content: PixelSize, area: PixelSize): PixelSize {
    if (!content.valid || !area.valid) return area
    val scale = minOf(area.width.toDouble() / content.width, area.height.toDouble() / content.height)
    return PixelSize((content.width * scale).roundToInt(), (content.height * scale).roundToInt())
}
