package br.multidisplay.android.core

import android.view.Surface
import java.nio.ByteBuffer

/** Avisos do motor nativo. Chegam em threads internas e não podem bloquear. */
internal interface EngineListener {
    /** Retrato completo da sessão, em JSON. */
    fun onState(json: ByteArray)

    /** Posição em [Picture]. */
    fun onPicture(picture: Int)
    fun onCameraPlan(epoch: Int, width: Int, height: Int, fps: Int, bitrate: Int, front: Boolean)
    fun onCameraClosed()
    fun onCameraKeyframe()
    fun onAudio(playback: Boolean, microphone: Boolean)

    /** Sessão de áudio da captura, à qual o Android liga o cancelador de eco. */
    fun onMicrophoneOpened(session: Int)

    /** Grava os vínculos. Falso desfaz a alteração no motor. */
    fun saveTrusted(json: ByteArray): Boolean
}

/** Fronteira com a biblioteca em C++. As assinaturas são conferidas na carga (jni_entry.cpp). */
internal object NativeEngine {
    init {
        System.loadLibrary("multidisplay")
    }

    @JvmStatic external fun newIdentity(): ByteArray?
    @JvmStatic external fun create(listener: EngineListener, secret: ByteArray, name: ByteArray, trusted: ByteArray): Long
    @JvmStatic external fun destroy(engine: Long)
    @JvmStatic external fun setVerbose(verbose: Boolean)

    @JvmStatic external fun connectAddress(engine: Long, address: ByteArray, allowPairing: Boolean): Boolean
    @JvmStatic external fun connectInvite(engine: Long, uri: ByteArray): Boolean
    @JvmStatic external fun isInvite(uri: ByteArray): Boolean
    @JvmStatic external fun connectUsb(engine: Long, descriptor: Int, allowPairing: Boolean)
    @JvmStatic external fun standBy(engine: Long, hosts: ByteArray)
    @JvmStatic external fun disconnect(engine: Long)
    @JvmStatic external fun answerPairing(engine: Long, accepted: Boolean)
    @JvmStatic external fun forget(engine: Long, id: String)
    @JvmStatic external fun askAgain(engine: Long, id: String)
    @JvmStatic external fun trustedHosts(engine: Long): ByteArray

    @JvmStatic external fun setFeature(engine: Long, feature: String, on: Boolean)
    @JvmStatic external fun answerApproval(engine: Long, feature: String, approved: Boolean)
    @JvmStatic external fun interrupted(engine: Long, feature: String, reason: String)
    @JvmStatic external fun stopSharing(engine: Long)
    @JvmStatic external fun setCameraPreference(engine: Long, front: Boolean, maxHeight: Int)
    @JvmStatic external fun setProfile(engine: Long, profile: String)

    @JvmStatic external fun setDisplayName(engine: Long, name: ByteArray)
    @JvmStatic external fun setCapabilities(engine: Long, values: IntArray)
    @JvmStatic external fun setForeground(engine: Long, foreground: Boolean)
    @JvmStatic external fun setPanel(engine: Long, width: Int, height: Int, densityDpi: Int)
    @JvmStatic external fun setThermal(engine: Long, status: Int)

    @JvmStatic external fun setDecoder(engine: Long, name: String)
    @JvmStatic external fun setRefreshRate(engine: Long, hz: Float)
    @JvmStatic external fun setSurface(engine: Long, surface: Surface?)
    @JvmStatic external fun touch(engine: Long, phase: Int, ids: IntArray, positions: FloatArray, count: Int)
    @JvmStatic external fun cancelTouch(engine: Long)

    @JvmStatic external fun setVolume(engine: Long, volume: Float)
    @JvmStatic external fun setPlaybackPaused(engine: Long, paused: Boolean)
    @JvmStatic external fun setCameraRotation(engine: Long, degrees: Int)
    @JvmStatic external fun sendCamera(
        engine: Long, epoch: Int, buffer: ByteBuffer, offset: Int, size: Int, capturedUs: Long,
        keyframe: Boolean, parameters: Boolean,
    )
}
