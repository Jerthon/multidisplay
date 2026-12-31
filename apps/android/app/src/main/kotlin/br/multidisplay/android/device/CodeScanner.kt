package br.multidisplay.android.device

import android.graphics.ImageFormat
import android.hardware.camera2.CameraCharacteristics
import android.media.Image
import android.media.ImageReader
import android.os.Handler
import android.os.HandlerThread
import android.view.Surface
import br.multidisplay.android.core.PixelSize
import br.multidisplay.android.core.Reason
import com.google.zxing.BarcodeFormat
import com.google.zxing.BinaryBitmap
import com.google.zxing.DecodeHintType
import com.google.zxing.NotFoundException
import com.google.zxing.PlanarYUVLuminanceSource
import com.google.zxing.ReaderException
import com.google.zxing.common.HybridBinarizer
import com.google.zxing.qrcode.QRCodeReader

/**
 * Procura o código de pareamento na imagem da câmera. Nenhum quadro é guardado ou enviado. `found`
 * recebe cada código uma vez só: ele continua na imagem depois de lido, e o convite vale uma vez.
 */
internal class CodeScanner(
    private val preview: Surface,
    size: PixelSize,
    private val found: (String) -> Unit,
) : CameraUse {
    override val front = false
    override val fps = 30

    private val thread = HandlerThread("leitor").apply { start() }
    private val reader = ImageReader.newInstance(size.width, size.height, ImageFormat.YUV_420_888, 2)
    private var pixels = ByteArray(0)
    private var last: String? = null

    override fun outputs(camera: CameraCharacteristics, broken: (Reason) -> Unit): List<Surface> {
        reader.setOnImageAvailableListener({ source ->
            // Um quadro já superado não interessa: a pessoa está movendo o aparelho.
            val text = source.acquireLatestImage()?.use(::read)
            if (text != null && text != last) {
                last = text
                found(text)
            }
        }, Handler(thread.looper))
        return listOf(preview, reader.surface)
    }

    private fun read(image: Image): String? {
        val brightness = image.planes[0]
        val size = brightness.buffer.remaining()
        if (pixels.size < size) pixels = ByteArray(size)
        brightness.buffer.get(pixels, 0, size)
        return decodeQr(pixels, brightness.rowStride, image.width, image.height)
    }

    override fun close() {
        thread.quit()
        thread.join()
        reader.close()
    }

    companion object {
        /** Bastante para ler o código a dois palmos. Câmeras antigas podem não ter este tamanho. */
        val WANTED = PixelSize(1280, 720)
    }
}

/** Texto do primeiro QR Code em uma imagem em tons de cinza, ou nulo. */
internal fun decodeQr(luminance: ByteArray, stride: Int, width: Int, height: Int): String? {
    val source = PlanarYUVLuminanceSource(luminance, stride, height, 0, 0, width, height, false)
    val hints = mapOf(
        DecodeHintType.POSSIBLE_FORMATS to listOf(BarcodeFormat.QR_CODE),
        DecodeHintType.TRY_HARDER to true,
    )
    return try {
        QRCodeReader().decode(BinaryBitmap(HybridBinarizer(source)), hints).text
    } catch (_: NotFoundException) {
        null
    } catch (_: ReaderException) {
        null // código borrado ou cortado: o próximo quadro resolve
    }
}
