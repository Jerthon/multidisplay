extension Feature {
    /// Nome da função como a pessoa a conhece.
    var title: String {
        switch self {
        case .screen: return Texts.featureScreen
        case .touch: return Texts.featureTouch
        case .playback: return Texts.featurePlayback
        case .microphone: return Texts.featureMicrophone
        case .camera: return Texts.featureCamera
        }
    }
}

extension Reason {
    /// Explicação com o próximo passo, ou nulo quando não há o que explicar.
    var explanation: String? {
        switch self {
        case .nothing, .userRequest, .replaced: return nil
        case .permissionDenied: return Texts.reasonPermissionDenied
        case .sensorBusy: return Texts.reasonSensorBusy
        case .unsupported: return Texts.reasonUnsupported
        case .linkLost: return Texts.reasonLinkLost
        case .unreachable: return Texts.reasonUnreachable
        case .background: return Texts.reasonBackground
        case .locked: return Texts.reasonLocked
        case .revoked: return Texts.reasonRevoked
        case .timeout: return Texts.reasonTimeout
        case .protocolError: return Texts.reasonProtocolError
        case .notPaired: return Texts.reasonNotPaired
        case .busy: return Texts.reasonBusy
        case .congestion: return Texts.reasonCongestion
        case .thermal: return Texts.reasonThermal
        case .performance: return Texts.reasonPerformance
        case .internalError: return Texts.reasonInternal
        }
    }

    /// Por que a conexão terminou. Aqui, sem suporte só pode ser a versão, e permissão negada, o pareamento.
    var ending: String? {
        switch self {
        case .unsupported: return Reason.protocolError.explanation
        case .permissionDenied: return Texts.reasonPairingDenied
        default: return explanation
        }
    }
}

extension DeviceState {
    /// Situação de uma função por extenso, para a cor da chave nunca ser a única pista.
    func description(of feature: Feature) -> String {
        let status = self.status(feature)
        switch status.state {
        case .on: return turnedOn(feature)
        case .requested: return Texts.featureAwaiting
        case .unavailable: return Texts.featureUnavailable(status.reason.explanation ?? Texts.reasonUnsupported)
        case .off:
            if status.paused { return paused(feature, because: status.reason) }
            return status.reason.explanation.map(Texts.featureOffBecause) ?? Texts.featureOff
        }
    }

    /// Os textos que se alternam sozinhos em uma função ligada, sem ninguém mexer nela.
    func alternatives(of feature: Feature) -> [String] {
        guard feature == .screen, isOn(feature) else { return [] }
        return [Reason.nothing, .congestion, .thermal, .performance].map(picture(limitedBy:))
    }

    /// Uma função marcada e parada: quando volta sozinha ou, numa falha, por que parou.
    private func paused(_ feature: Feature, because reason: Reason) -> String {
        switch reason {
        // Sem motivo próprio, ela depende do computador: da tela ou de haver uma janela dele para mostrar que está
        // ligada.
        case .nothing: return feature == .touch && !isOn(.screen) ? Texts.pausedScreen : Texts.pausedComputer
        case .linkLost: return Texts.pausedLink
        case .locked: return Texts.pausedLocked
        case .thermal: return Texts.pausedThermal
        default: return Texts.featureStopped(reason.explanation ?? "")
        }
    }

    /// O que acrescentar quando a função está ligada: qualidade, lente ou o nome dela no computador.
    private func turnedOn(_ feature: Feature) -> String {
        switch feature {
        case .screen: return picture(limitedBy: limitedBy)
        case .touch: return Texts.touchOn
        // O nome é o que o computador realmente mostra: é ele que a pessoa procura no programa.
        case .playback: return Texts.playbackOn(speakersName)
        case .microphone: return Texts.microphoneOn(microphoneName)
        case .camera: return Texts.cameraOn(cameraName)
        }
    }

    /// A imagem da segunda tela: tamanho, ritmo e atraso ou, quando está reduzida, por quê.
    private func picture(limitedBy reason: Reason) -> String {
        if let why = reason.explanation { return Texts.pictureReduced(why) }
        let details = Texts.picture(video, fps)
        return latencyMs > 0 ? Texts.pictureLatency(details, latencyMs) : details
    }
}
