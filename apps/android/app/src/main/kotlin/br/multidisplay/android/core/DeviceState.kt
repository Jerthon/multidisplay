package br.multidisplay.android.core

import org.json.JSONArray
import org.json.JSONObject

/** Funções da sessão. `wire` é o nome usado pelo motor nativo. */
enum class Feature(val wire: String) {
    Screen("screen"),
    Touch("touch"),
    Playback("playback"),
    Microphone("microphone"),
    Camera("camera");

    /** Expõe a pessoa ou o computador e, por isso, aparece no indicador permanente. */
    val sensitive get() = this == Touch || this == Microphone || this == Camera
}

/** Os quatro estados do consentimento, iguais nos dois lados. */
enum class FeatureState { Unavailable, Off, Requested, On }

/** Por que algo terminou, foi recusado ou perdeu qualidade. */
enum class Reason {
    None, UserRequest, PermissionDenied, SensorBusy, Unsupported, LinkLost, Unreachable, Background,
    Locked, Revoked, Timeout, ProtocolError, NotPaired, Busy, Congestion, Thermal, Performance,
    Replaced, Internal,
}

/** Etapa da conexão. */
enum class Phase { Idle, Connecting, ComparingCode, AwaitingHost, Connected, Suspended, Reconnecting }

/** O que preservar quando falta desempenho. */
enum class Profile(val wire: String) {
    Automatic("automatic"),
    Reading("reading"),
    Fluidity("fluidity"),
}

/** Situação da imagem na superfície, na mesma ordem do lado nativo. */
enum class Picture { Hidden, Visible, Failed }

/** Situação de uma função e o motivo dela. `wanted` diz que ela ficou marcada, mesmo que não possa ligar agora. */
data class FeatureStatus(
    val state: FeatureState = FeatureState.Unavailable,
    val reason: Reason = Reason.None,
    val wanted: Boolean = false,
) {
    /** Marcada e parada, por uma queda, pelo calor ou por outro aplicativo. */
    val paused get() = wanted && state == FeatureState.Off

    /** Como a chave aparece. */
    val marked get() = paused || state == FeatureState.On || state == FeatureState.Requested
}

/** Dimensões em pixels. */
data class PixelSize(val width: Int, val height: Int) {
    val valid get() = width > 0 && height > 0
}

/** Computador em que este aparelho confia e os sensores que ele liga sem perguntar. */
data class TrustedHost(val id: String, val name: String, val allowed: List<Feature> = emptyList())

/** Tudo o que a interface mostra sobre a sessão, sempre copiado do motor. */
data class DeviceState(
    val phase: Phase = Phase.Idle,
    val usb: Boolean = false,
    val host: String = "",
    val hostId: String = "",
    val address: String = "",
    val code: String = "",
    val reason: Reason = Reason.None,
    val features: Map<Feature, FeatureStatus> = emptyMap(),
    val approvals: List<Feature> = emptyList(),
    val speakersName: String = "",
    val microphoneName: String = "",
    val cameraName: String = "",
    val display: PixelSize = PixelSize(0, 0),
    val video: PixelSize = PixelSize(0, 0),
    val fps: Int = 0,
    val limitedBy: Reason = Reason.None,
    val profile: Profile = Profile.Automatic,
    val frontCamera: Boolean = true,
    val cameraHeight: Int = 720,
    val latencyMs: Int = 0,
) {
    fun status(feature: Feature) = features[feature] ?: FeatureStatus()
    fun isOn(feature: Feature) = status(feature).state == FeatureState.On

    /** Há uma sessão em andamento, mesmo que momentaneamente sem sinal. */
    val inSession get() = phase == Phase.Connected || phase == Phase.Suspended || phase == Phase.Reconnecting

    /** O computador está bloqueado ou dormindo, e a conexão continua quando ele voltar. */
    val awaitingUnlock get() = phase == Phase.Reconnecting && reason == Reason.Locked

    companion object {
        fun parse(json: String): DeviceState {
            val root = JSONObject(json)
            val names = root.getJSONObject("names")
            val screen = root.getJSONObject("screen")
            val quality = root.getJSONObject("quality")
            val camera = root.getJSONObject("camera")
            val features = root.getJSONObject("features")
            // Depois de uma redução, vale a qualidade anunciada; antes dela, a da configuração.
            val adapted = size(quality.getJSONObject("video"))
            return DeviceState(
                phase = named(root.getString("phase"), Phase.Idle),
                usb = root.getString("route") == "usb",
                host = root.getString("host"),
                hostId = root.getString("host_id"),
                address = root.getString("address"),
                code = root.getString("code"),
                reason = named(root.getString("reason"), Reason.None),
                features = Feature.entries.associateWith { feature ->
                    val status = features.getJSONObject(feature.wire)
                    FeatureStatus(
                        named(status.getString("state"), FeatureState.Unavailable),
                        named(status.getString("reason"), Reason.None),
                        status.getBoolean("wanted"),
                    )
                },
                approvals = root.getJSONArray("approvals").features(),
                speakersName = names.getString("speakers"),
                microphoneName = names.getString("microphone"),
                cameraName = names.getString("camera"),
                display = size(screen.getJSONObject("display")),
                video = if (adapted.valid) adapted else size(screen.getJSONObject("video")),
                fps = if (adapted.valid) quality.getInt("fps") else screen.getInt("fps"),
                limitedBy = named(quality.getString("cause"), Reason.None),
                profile = named(root.getString("profile"), Profile.Automatic),
                frontCamera = camera.getBoolean("front"),
                cameraHeight = camera.getInt("height"),
                latencyMs = root.getDouble("latency_ms").toInt(),
            )
        }

        fun parseHosts(json: String): List<TrustedHost> = JSONArray(json).objects().map {
            TrustedHost(it.getString("id"), it.getString("name"), it.getJSONArray("allowed").features())
        }

        private fun size(value: JSONObject) = PixelSize(value.getInt("w"), value.getInt("h"))

        /** Nome do protocolo (`awaiting_host`) para o valor correspondente (`AwaitingHost`). */
        private inline fun <reified T : Enum<T>> named(name: String, fallback: T): T {
            val plain = name.replace("_", "")
            return enumValues<T>().find { it.name.equals(plain, ignoreCase = true) } ?: fallback
        }

        private fun JSONArray.features() = List(length()) { getString(it) }
            .mapNotNull { name -> Feature.entries.find { it.wire == name } }

        private fun JSONArray.objects() = List(length()) { getJSONObject(it) }
    }
}
