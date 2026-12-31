package br.multidisplay.android.device

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.hardware.camera2.CameraAccessException
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraManager
import android.media.MediaCodecInfo
import android.media.MediaCodecInfo.CodecCapabilities
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Build
import androidx.core.content.ContextCompat
import br.multidisplay.android.core.Feature
import br.multidisplay.android.core.PixelSize
import br.multidisplay.android.core.service

/** Limite de um codec H.264 deste aparelho. */
internal data class CodecAbility(val name: String, val maxSize: PixelSize, val maxFps: Int, val hardware: Boolean)

/** O que o aparelho consegue oferecer, consultado uma vez por abertura do aplicativo. */
internal data class MediaAbilities(
    val decoder: CodecAbility?,
    val encoder: CodecAbility?,
    val frontCamera: Boolean,
    val backCamera: Boolean,
    val microphone: Boolean,
    val maxTouches: Int,
) {
    /** Na ordem esperada por `setCapabilities` em jni_entry.cpp. */
    fun toWire(panel: PixelSize, densityDpi: Int, refreshHz: Int) = intArrayOf(
        panel.width, panel.height, densityDpi, refreshHz, maxTouches,
        *codec(decoder), *codec(encoder),
        frontCamera.toInt(), backCamera.toInt(), microphone.toInt(),
    )

    private fun codec(ability: CodecAbility?) = intArrayOf(
        ability?.maxSize?.width ?: 0, ability?.maxSize?.height ?: 0, ability?.maxFps ?: 0,
        (ability?.hardware == true).toInt(),
    )

    companion object {
        /** Referência do produto para a tela: Full HD em painel 16:10. */
        private val SCREEN = PixelSize(1920, 1200)
        private val WEBCAM = PixelSize(1920, 1080)

        fun probe(context: Context): MediaAbilities {
            val packages = context.packageManager
            val encoder = best(encoder = true, WEBCAM)
            // Sem codificador de vídeo não há webcam para oferecer.
            val facings = if (encoder == null) emptySet() else cameraFacings(context)
            return MediaAbilities(
                decoder = best(encoder = false, SCREEN),
                encoder = encoder,
                frontCamera = CameraCharacteristics.LENS_FACING_FRONT in facings,
                backCamera = CameraCharacteristics.LENS_FACING_BACK in facings,
                microphone = packages.hasSystemFeature(PackageManager.FEATURE_MICROPHONE),
                maxTouches = when {
                    packages.hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN_MULTITOUCH_JAZZHAND) -> 5
                    packages.hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN_MULTITOUCH_DISTINCT) -> 2
                    packages.hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN) -> 1
                    else -> 0
                },
            )
        }

        private fun cameraFacings(context: Context): Set<Int> {
            val cameras = context.service<CameraManager>()
            return try {
                cameras.cameraIdList.mapNotNull {
                    cameras.getCameraCharacteristics(it)[CameraCharacteristics.LENS_FACING]
                }.toSet()
            } catch (_: CameraAccessException) {
                emptySet()
            }
        }

        /** Prefere hardware e, entre os de hardware, o que declara modo de baixa latência. */
        private fun best(encoder: Boolean, reference: PixelSize): CodecAbility? =
            MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos
                .filter { it.isEncoder == encoder && !it.repeated && MIME in it.supportedTypes }
                .maxByOrNull { score(it) }
                ?.let { describe(it, reference) }

        private fun score(info: MediaCodecInfo): Int {
            val lowLatency = !info.isEncoder && info.getCapabilitiesForType(MIME)
                .isFeatureSupported(CodecCapabilities.FEATURE_LowLatency)
            return (if (info.hardware) 2 else 0) + lowLatency.toInt()
        }

        /** Outro nome para um codec que já está na lista. */
        private val MediaCodecInfo.repeated get() = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && isAlias

        /** Antes do Android 10, só o nome distingue o codec do fabricante do que roda no processador. */
        private val MediaCodecInfo.hardware
            get() = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) isHardwareAccelerated
            else SOFTWARE_CODECS.none(name::startsWith)

        private fun describe(info: MediaCodecInfo, reference: PixelSize): CodecAbility {
            val video = info.getCapabilitiesForType(MIME).videoCapabilities!!
            val width = video.supportedWidths.upper
            val height = video.getSupportedHeightsFor(width).upper
            // A taxa máxima só vale para um tamanho. Interessa a do tamanho que será usado.
            val fps = if (video.isSizeSupported(reference.width, reference.height)) {
                video.getSupportedFrameRatesFor(reference.width, reference.height).upper.toInt()
            } else {
                video.getSupportedFrameRatesFor(width, height).upper.toInt()
            }
            return CodecAbility(info.name, PixelSize(width, height), fps.coerceIn(1, 60), info.hardware)
        }

        private val SOFTWARE_CODECS = listOf("OMX.google.", "c2.android.")
        private const val MIME = MediaFormat.MIMETYPE_VIDEO_AVC
        private fun Boolean.toInt() = if (this) 1 else 0
    }
}

/** Permissões do Android que cada função exige além do consentimento no aplicativo. */
internal object SensorPermission {
    const val MICROPHONE = Manifest.permission.RECORD_AUDIO
    const val CAMERA = Manifest.permission.CAMERA

    /** Nulo para as funções que não exigem nenhuma. */
    fun of(feature: Feature): String? = when (feature) {
        Feature.Microphone -> MICROPHONE
        Feature.Camera -> CAMERA
        else -> null
    }

    fun granted(context: Context, permission: String) =
        ContextCompat.checkSelfPermission(context, permission) == PackageManager.PERMISSION_GRANTED

    fun granted(context: Context, feature: Feature) = of(feature)?.let { granted(context, it) } ?: true
}
