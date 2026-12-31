import AVFoundation
import VideoToolbox

/// Como a câmera deve funcionar, decidido pelo motor conforme a rede e a temperatura.
struct CameraPlan: Equatable {
    let epoch: UInt32
    let size: PixelSize
    let fps: Int32
    var bitrate: Int32
    let front: Bool
}

/// Codifica a câmera em H.264 no próprio aparelho e entrega os quadros a `deliver`, que é chamado em uma thread do
/// codificador.
final class WebcamEncoder: NSObject, CameraUse {
    var front: Bool { plan.front }
    var fps: Int32 { plan.fps }

    private let plan: CameraPlan
    private let deliver: @Sendable (CMSampleBuffer) -> Void
    /// Os quadros e os ajustes passam por esta fila, a única que toca no codificador.
    private let queue = DispatchQueue(label: "br.multidisplay.ios.webcam", qos: .userInteractive)
    private var encoder: VTCompressionSession?
    private var broken: (@Sendable (Reason) -> Void)?
    private var keyframeWanted = false

    init(_ plan: CameraPlan, deliver: @escaping @Sendable (CMSampleBuffer) -> Void) {
        self.plan = plan
        self.deliver = deliver
    }

    func attach(to session: AVCaptureSession, broken: @escaping @Sendable (Reason) -> Void) throws {
        let presets = Self.presets.filter { session.canSetSessionPreset($0.name) }
        guard let captured = captureSize(presets.map { $0.size }, covering: plan.size),
              let preset = presets.first(where: { $0.size == captured })
        else { throw CameraFailure(reason: .unsupported) }
        session.sessionPreset = preset.name

        let encoder = try Self.open(plan, size: encodedSize(plan.size, from: captured))
        queue.sync {
            self.encoder = encoder
            self.broken = broken
        }

        let output = AVCaptureVideoDataOutput()
        // O formato que o codificador recebe sem converter.
        output.videoSettings = [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
        ]
        output.alwaysDiscardsLateVideoFrames = true
        output.setSampleBufferDelegate(self, queue: queue)
        guard session.canAddOutput(output) else { throw CameraFailure(reason: .unsupported) }
        session.addOutput(output)
        // A imagem sai como o sensor a vê: o giro vai à parte, e quem decide espelhar é o computador.
        if let connection = output.connection(with: .video), connection.isVideoMirroringSupported {
            connection.automaticallyAdjustsVideoMirroring = false
            connection.isVideoMirrored = false
        }
    }

    func setBitrate(_ bitsPerSecond: Int32) {
        queue.async { [self] in
            if let encoder { Self.limit(encoder, to: bitsPerSecond) }
        }
    }

    func requestKeyframe() {
        queue.async { [self] in keyframeWanted = true }
    }

    func close() {
        queue.sync {
            if let encoder { VTCompressionSessionInvalidate(encoder) }
            encoder = nil
        }
    }

    /// Da menor para a maior. As câmeras frontais dos iPads mais antigos param em 720p.
    private static let presets: [(name: AVCaptureSession.Preset, size: PixelSize)] = [
        (.hd1280x720, PixelSize(width: 1280, height: 720)),
        (.hd1920x1080, PixelSize(width: 1920, height: 1080)),
    ]

    private static func open(_ plan: CameraPlan, size: PixelSize) throws -> VTCompressionSession {
        var opened: VTCompressionSession?
        let status = VTCompressionSessionCreate(
            allocator: nil, width: Int32(size.width), height: Int32(size.height), codecType: kCMVideoCodecType_H264,
            encoderSpecification: nil, imageBufferAttributes: nil, compressedDataAllocator: nil, outputCallback: nil,
            refcon: nil, compressionSessionOut: &opened
        )
        guard status == noErr, let encoder = opened else { throw CameraFailure(reason: .unsupported) }
        // O que um codificador não conhece fica no padrão dele.
        let settings: KeyValuePairs<CFString, Any> = [
            kVTCompressionPropertyKey_RealTime: true,
            kVTCompressionPropertyKey_ProfileLevel: kVTProfileLevel_H264_Baseline_AutoLevel,
            kVTCompressionPropertyKey_AllowFrameReordering: false,
            kVTCompressionPropertyKey_ExpectedFrameRate: plan.fps,
            // Quadros de referência saem a pedido; o intervalo longo evita picos na rede.
            kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration: 10,
            // Sem declarar, o padrão mudaria com a resolução e as cores mudariam junto com a qualidade.
            kVTCompressionPropertyKey_ColorPrimaries: kCVImageBufferColorPrimaries_ITU_R_709_2,
            kVTCompressionPropertyKey_TransferFunction: kCVImageBufferTransferFunction_ITU_R_709_2,
            kVTCompressionPropertyKey_YCbCrMatrix: kCVImageBufferYCbCrMatrix_ITU_R_709_2,
        ]
        for (key, value) in settings { VTSessionSetProperty(encoder, key: key, value: value as AnyObject) }
        limit(encoder, to: plan.bitrate)
        return encoder
    }

    private static func limit(_ encoder: VTCompressionSession, to bitsPerSecond: Int32) {
        let average = NSNumber(value: bitsPerSecond)
        VTSessionSetProperty(encoder, key: kVTCompressionPropertyKey_AverageBitRate, value: average)
        // A média sozinha deixaria uma cena agitada passar do que a rede aguenta: bytes em cada segundo.
        let ceiling = [Int(bitsPerSecond) / 8 * 3 / 2, 1] as CFArray
        VTSessionSetProperty(encoder, key: kVTCompressionPropertyKey_DataRateLimits, value: ceiling)
    }
}

extension WebcamEncoder: AVCaptureVideoDataOutputSampleBufferDelegate {
    func captureOutput(
        _ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer, from connection: AVCaptureConnection
    ) {
        guard let encoder, let image = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        let options = keyframeWanted ? [kVTEncodeFrameOptionKey_ForceKeyFrame: true] as CFDictionary : nil
        keyframeWanted = false
        let status = VTCompressionSessionEncodeFrame(
            encoder, imageBuffer: image, presentationTimeStamp: CMSampleBufferGetPresentationTimeStamp(sampleBuffer),
            duration: .invalid, frameProperties: options, infoFlagsOut: nil
        ) { [deliver] status, _, frame in
            if status == noErr, let frame { deliver(frame) }
        }
        if status != noErr { broken?(.internalError) }
    }
}
