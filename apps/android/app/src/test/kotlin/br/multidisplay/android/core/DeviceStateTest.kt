package br.multidisplay.android.core

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Lê o mesmo arquivo que os testes em C++ (tests/fixtures), para os dois lados não divergirem. */
class DeviceStateTest {
    private val contract = JSONObject(
        checkNotNull(javaClass.getResource("/device-state.json")) { "falta tests/fixtures" }.readText(),
    )

    private fun names(list: String) = contract.getJSONArray(list).let { names -> List(names.length()) { names.getString(it) } }

    @Test
    fun `retrato do motor chega inteiro a interface`() {
        val state = DeviceState.parse(contract.getJSONObject("state").toString())
        assertEquals(
            DeviceState(
                phase = Phase.Connected,
                usb = true,
                host = "Mesa da sala é aqui",
                hostId = "00ff00ff",
                address = "192.168.0.10:47800",
                code = "012345",
                reason = Reason.LinkLost,
                features = mapOf(
                    Feature.Screen to FeatureStatus(FeatureState.On, wanted = true),
                    Feature.Touch to FeatureStatus(FeatureState.Requested, wanted = true),
                    Feature.Playback to FeatureStatus(FeatureState.Off, Reason.Background, wanted = true),
                    Feature.Microphone to FeatureStatus(FeatureState.Off, Reason.PermissionDenied),
                    Feature.Camera to FeatureStatus(FeatureState.Unavailable, Reason.Unsupported),
                ),
                approvals = listOf(Feature.Microphone, Feature.Camera),
                speakersName = "Tablet",
                microphoneName = "MultiDisplay Microphone",
                cameraName = "MultiDisplay Camera",
                display = PixelSize(1920, 1200),
                video = PixelSize(1280, 800),
                fps = 30,
                limitedBy = Reason.Congestion,
                profile = Profile.Reading,
                frontCamera = false,
                cameraHeight = 1080,
                latencyMs = 42,
            ),
            state,
        )
        assertTrue(state.inSession)
        assertTrue(state.isOn(Feature.Screen))
        assertFalse(state.isOn(Feature.Touch))
    }

    @Test
    fun `chave acompanha a marca e nao so o que esta ligado`() {
        val state = DeviceState.parse(contract.getJSONObject("state").toString())
        assertEquals(
            listOf(Feature.Screen, Feature.Touch, Feature.Playback),
            Feature.entries.filter { state.status(it).marked },
        )
        assertEquals(listOf(Feature.Playback), Feature.entries.filter { state.status(it).paused })
        // Um recurso que o computador não oferece mais não tem chave para mostrar marcada.
        val gone = FeatureStatus(FeatureState.Unavailable, Reason.Unsupported, wanted = true)
        assertFalse(gone.marked || gone.paused)
    }

    @Test
    fun `sem reducao vale a qualidade da configuracao`() {
        val json = contract.getJSONObject("state")
        json.getJSONObject("quality").put("video", JSONObject(mapOf("w" to 0, "h" to 0)))
        val state = DeviceState.parse(json.toString())
        assertEquals(PixelSize(1920, 1200), state.video)
        assertEquals(60, state.fps)
    }

    @Test
    fun `cada nome do motor tem um valor proprio na interface`() {
        assertEquals(names("reasons"), Reason.entries.map(Reason::wire))
        assertEquals(names("features"), Feature.entries.map(Feature::wire))
        assertEquals(names("profiles"), Profile.entries.map(Profile::wire))
        val json = contract.getJSONObject("state")
        assertEquals(
            Phase.entries,
            names("phases").map { DeviceState.parse(json.put("phase", it).toString()).phase },
        )
        val touch = json.getJSONObject("features").getJSONObject("touch")
        assertEquals(
            FeatureState.entries,
            names("feature_states").map {
                touch.put("state", it)
                DeviceState.parse(json.toString()).status(Feature.Touch).state
            },
        )
    }

    @Test
    fun `valor desconhecido nao derruba a interface`() {
        val json = contract.getJSONObject("state").put("phase", "teleporting").put("reason", "cosmic_ray")
        json.put("approvals", JSONArray(listOf("smell", "camera")))
        val state = DeviceState.parse(json.toString())
        assertEquals(Phase.Idle, state.phase)
        assertEquals(Reason.None, state.reason)
        assertEquals(listOf(Feature.Camera), state.approvals)
    }

    @Test
    fun `computadores confiaveis`() {
        assertEquals(emptyList<TrustedHost>(), DeviceState.parseHosts("[]"))
        assertEquals(
            listOf(TrustedHost("ab", "Escritório", listOf(Feature.Camera)), TrustedHost("cd", "Sala")),
            DeviceState.parseHosts(
                """[{"id":"ab","name":"Escritório","allowed":["camera"],"extra":1},{"id":"cd","name":"Sala","allowed":[]}]""",
            ),
        )
    }
}
