/// Textos da interface, os mesmos do Android menos o que fala do cabo. O aplicativo só fala português, e por isso eles
/// ficam aqui em vez de em um catálogo de traduções.
enum Texts {
    static let appName = "MultiDisplay"

    // Tela inicial
    static let homeTitle = "Conecte ao computador"
    static let homeIntro = "Abra o MultiDisplay no computador e escolha como conectar. Não é preciso internet."
    static let computer = "Computador"
    static let scanCode = "Ler código do computador"
    static let typeAddress = "Digitar endereço"
    static let nearbyTitle = "Na sua rede agora"
    static let pairedTitle = "Já pareados"
    static let pairedText = "Na mesma rede, eles também podem chamar este aparelho enquanto o MultiDisplay estiver aberto."
    static let networkDenied = "Falta a permissão de Rede Local. Sem ela, o MultiDisplay não acha o computador nem se conecta a ele."
    static let connect = "Conectar"
    static let settings = "Ajustes"
    static let systemSettings = "Abrir ajustes do aparelho"
    static let cancel = "Cancelar"
    static let close = "Fechar"

    // Conexão em andamento
    static let connectingTitle = "Conectando…"
    static let connectingText = "Procurando o computador. Isso leva poucos segundos."
    static let awaitingTitle = "Confirme no computador"
    static let awaitingText = "O computador mostra um pedido com o nome deste aparelho. Aceite lá para continuar."
    static func compareTitle(_ host: String) -> String { "Parear com \(host)?" }
    static let compareText = "Confira se o computador mostra o mesmo número. Se for diferente, recuse: outra pessoa pode estar tentando se conectar."
    static let compareSame = "O número é igual"
    static let refuse = "Recusar"
    static let allow = "Permitir"

    // Leitor de código
    static let scanTitle = "Aponte para o código"
    static let scanText = "No computador, escolha “Conectar por Wi-Fi” para mostrar o código."
    static let scanForeign = "Este código não é do MultiDisplay."
    static let scanDenied = "O MultiDisplay precisa da câmera para ler o código. Você também pode digitar o endereço."

    // Endereço
    static let addressTitle = "Endereço do computador"
    static let addressText = "O computador mostra o endereço ao lado do código."
    static let addressExample = "192.168.0.10"
    static let addressInvalid = "Digite um endereço da rede local, como 192.168.0.10."

    // Sessão
    static let openPanel = "Abrir painel do MultiDisplay"
    static let connected = "Conectado pela rede"
    static let waitingPicture = "Aguardando a imagem do computador…"
    static let suspended = "Sem sinal do computador. A imagem volta assim que a conexão for retomada."
    static let reconnecting = "Reconectando ao computador…"
    static let locked = "Esperando o computador ser desbloqueado. A segunda tela volta sozinha."
    static let screenOff = "A segunda tela está desligada."
    static let screenOpening = "Abrindo a segunda tela… Se o computador pedir uma autorização, responda nele."
    static let openScreen = "Abrir a segunda tela"
    static let pictureFailed = "Este aparelho não conseguiu mostrar a imagem. Escolha uma resolução menor nos ajustes do computador."
    static let pictureDescription = "Tela estendida do computador"
    static let stopSharing = "Parar compartilhamento"
    static let disconnect = "Desconectar"

    // Funções
    static let featureScreen = "Segunda tela"
    static let featureTouch = "Toque"
    static let featurePlayback = "Som do PC"
    static let featureMicrophone = "Microfone"
    static let featureCamera = "Câmera"
    static let featureOff = "Desligado"
    static func featureOffBecause(_ why: String) -> String { "Desligado. \(why)" }
    static func featureUnavailable(_ why: String) -> String { "Indisponível. \(why)" }
    static let featureAwaiting = "Aguardando autorização no computador"
    static func featureStopped(_ why: String) -> String { "Parado. \(why)" }
    static let pausedScreen = "Em pausa. Liga junto com a segunda tela."
    static let pausedComputer = "Em pausa. Volta quando o MultiDisplay estiver aberto no computador."
    static let pausedLink = "Em pausa. Volta com a conexão."
    static let pausedLocked = "Em pausa. Volta quando o computador for desbloqueado."
    static let pausedThermal = "Em pausa. Volta quando o aparelho esfriar."
    static let tryAgain = "Tentar de novo"
    static func picture(_ size: PixelSize, _ fps: Int) -> String {
        "\(size.width) × \(size.height) a \(fps) imagens por segundo"
    }
    static func pictureLatency(_ details: String, _ latencyMs: Int) -> String { "\(details), atraso de \(latencyMs) ms" }
    static func pictureReduced(_ why: String) -> String { "Imagem reduzida. \(why)" }
    static let touchOn = "Ligado. A área da imagem controla o computador."
    static func playbackOn(_ name: String) -> String { "Ligado. No computador, a saída é “\(name)”." }
    static func microphoneOn(_ name: String) -> String { "Ligado. No computador, a entrada é “\(name)”." }
    static func cameraOn(_ name: String) -> String { "Ligada. No computador, a câmera é “\(name)”." }
    static let volume = "Volume neste aparelho"
    static let mute = "Silenciar"
    static let unmute = "Voltar o som"
    static let lensTitle = "Câmera em uso"
    static let lensFront = "Frontal"
    static let lensBack = "Traseira"
    static let cameraQualityTitle = "Imagem da câmera"
    static let profileTitle = "Quando faltar desempenho"
    static let profileAutomatic = "Equilibrar"
    static let profileReading = "Manter nitidez"
    static let profileFluidity = "Manter fluidez"
    static let rotationLock = "Travar rotação"
    static let rotationLockText = "A tela fica na orientação atual."

    // Pedidos do computador
    static func askMicrophone(_ host: String) -> String {
        "\(host) quer usar o microfone deste aparelho. Permitir vale também para as próximas conexões."
    }
    static func askCamera(_ host: String) -> String {
        "\(host) quer usar a câmera deste aparelho. Permitir vale também para as próximas conexões."
    }

    // Câmera e microfone que ligaram sozinhos
    static let returnedCamera = "A câmera está ligada, porque você já a permitiu."
    static let returnedMicrophone = "O microfone está ligado, porque você já o permitiu."
    static let returnedBoth = "A câmera e o microfone estão ligados, porque você já os permitiu."
    static let turnOff = "Desligar"
    static let understood = "Entendi"

    // Indicador permanente
    static let sharingTouch = "O toque controla o computador"
    static let sharingMicrophone = "Microfone ligado"
    static let sharingCamera = "Câmera ligada"

    // Motivos
    static let reasonPermissionDenied = "A permissão foi negada. Ligue de novo para pedir outra vez."
    static let reasonPairingDenied = "O pareamento foi recusado no computador. Conecte de novo para tentar outra vez."
    static let reasonSystemDenied = "A permissão está negada. Libere nos ajustes do aparelho."
    static let reasonSensorBusy = "Outro aplicativo está usando este recurso."
    static let reasonUnsupported = "Sem suporte neste aparelho ou no computador."
    static let reasonLinkLost = "A conexão caiu. Confira a rede e conecte de novo."
    static let reasonUnreachable = "O computador não foi encontrado. Abra o MultiDisplay nele e leia o código de novo. Os dois precisam estar na mesma rede, e este aplicativo precisa da permissão de Rede Local."
    static let reasonBackground = "O MultiDisplay saiu da frente."
    static let reasonLocked = "O computador dormiu ou está bloqueado. Desbloqueie-o para continuar."
    static let reasonRevoked = "O vínculo com este computador foi removido."
    static let reasonTimeout = "O computador não respondeu a tempo."
    static let reasonProtocolError = "As versões do MultiDisplay são incompatíveis. Atualize os dois lados."
    static let reasonNotPaired = "O computador não reconhece este aparelho. No computador, escolha Conectar na linha dele, ou Conectar por Wi-Fi para ler um código novo."
    static let reasonBusy = "O computador já está com quatro aparelhos. Desconecte um deles para usar este."
    static let reasonCongestion = "Rede congestionada. Mais perto do roteador, ela melhora."
    static let reasonThermal = "O aparelho está quente demais."
    static let reasonPerformance = "O aparelho ou o computador está sobrecarregado."
    static let reasonInternal = "Algo falhou. Tente de novo."

    // Ajustes
    static let nameTitle = "Nome mostrado no computador"
    static let nameText = "Evite nomes de pessoas: ele aparece para quem estiver usando o computador."
    static let save = "Salvar"
    static let pairedComputers = "Computadores pareados"
    static let pairedNone = "Nenhum computador pareado ainda."
    static let pairedAllowsCamera = "Pode ligar a câmera sem perguntar."
    static let pairedAllowsMicrophone = "Pode ligar o microfone sem perguntar."
    static let pairedAllowsBoth = "Pode ligar a câmera e o microfone sem perguntar."
    static let askAgain = "Voltar a perguntar"
    static let forget = "Esquecer"
    static func forgetHost(_ host: String) -> String { "Esquecer \(host)" }
    static func forgetConfirm(_ host: String) -> String { "Esquecer \(host) encerra a sessão e exige parear de novo." }
    static let keep = "Manter"
    static let about = "Sobre"
    static func aboutVersion(_ version: String) -> String { "MultiDisplay \(version)" }
    static let aboutPrivacy = "Nada é gravado nem enviado para fora da sua rede. O computador só recebe o que você ligar."
    static let licenses = "Licenças de terceiros"
    static let back = "Voltar"
}
