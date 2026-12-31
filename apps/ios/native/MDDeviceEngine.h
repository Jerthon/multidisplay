// O motor do aparelho visto pelo Swift, com a mesma superfície que o Android alcança pelo JNI.
#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#include <stdbool.h>
#include <stdint.h>

NS_ASSUME_NONNULL_BEGIN

// Situação da imagem na camada de vídeo.
typedef NS_ENUM(NSInteger, MDPicture) {
    MDPictureHidden,
    MDPictureVisible,
    MDPictureFailed,
} NS_SWIFT_NAME(Picture);

// Cancel solta o dedo sem que a janela do computador o entenda como um toque.
typedef NS_ENUM(NSInteger, MDTouchPhase) {
    MDTouchPhaseDown,
    MDTouchPhaseMove,
    MDTouchPhaseUp,
    MDTouchPhaseCancel,
} NS_SWIFT_NAME(TouchPhase);

// Um dedo na área da imagem, em pixels.
typedef struct {
    int32_t identifier;
    double x;
    double y;
} MDContact;

// O que o aparelho oferece. O computador escolhe a tela e a qualidade a partir daqui.
typedef struct {
    int32_t panelWidth;
    int32_t panelHeight;
    int32_t densityDpi;
    int32_t refreshHz;
    int32_t maxTouches;
    int32_t decoderWidth;
    int32_t decoderHeight;
    int32_t decoderFps;
    int32_t encoderWidth;
    int32_t encoderHeight;
    int32_t encoderFps;
    bool frontCamera;
    bool backCamera;
    bool microphone;
} MDCapabilities;

// Avisos do motor, na fila principal e na ordem em que aconteceram.
NS_SWIFT_UI_ACTOR
NS_SWIFT_NAME(EngineListener)
@protocol MDEngineListener <NSObject>
- (void)stateChanged:(NSData*)json NS_SWIFT_NAME(onState(_:));
- (void)pictureChanged:(MDPicture)picture NS_SWIFT_NAME(onPicture(_:));
- (void)cameraPlanned:(uint32_t)epoch
                width:(int32_t)width
               height:(int32_t)height
                  fps:(int32_t)fps
              bitrate:(int32_t)bitrate
                front:(BOOL)front
    NS_SWIFT_NAME(onCameraPlan(epoch:width:height:fps:bitrate:front:));
- (void)cameraClosed NS_SWIFT_NAME(onCameraClosed());
- (void)cameraKeyframeNeeded NS_SWIFT_NAME(onCameraKeyframe());
@end

// Salvo indicação, seguro em qualquer thread.
NS_SWIFT_SENDABLE
NS_SWIFT_NAME(NativeEngine)
@interface MDDeviceEngine : NSObject

// Chave e certificado novos, em PEM. Só podem ir para o cofre do sistema.
+ (nullable NSData*)createIdentity NS_SWIFT_NAME(createIdentity());
// Verdadeiro quando o texto é um convite de pareamento do MultiDisplay.
+ (BOOL)isInvite:(NSString*)text NS_SWIFT_NAME(isInvite(_:));

// Nulo quando o segredo não pode ser lido. `saveTrusted` grava os vínculos e é chamado na thread do motor.
- (nullable instancetype)initWithListener:(id<MDEngineListener>)listener
                                   secret:(NSData*)secret
                                     name:(NSString*)name
                                  trusted:(NSData*)trusted
                              saveTrusted:(BOOL (NS_SWIFT_SENDABLE ^)(NSData* json))saveTrusted
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// ---- Conexão ----

// Falso quando o texto não é um endereço da rede local.
- (BOOL)connectAddress:(NSString*)address
          allowPairing:(BOOL)allowPairing NS_SWIFT_NAME(connect(address:allowPairing:));
- (void)connectInvite:(NSString*)invite NS_SWIFT_NAME(connect(invite:));
// `hosts`: os computadores pareados e o último endereço de cada um, [{"id", "address"}].
- (void)standBy:(NSData*)hosts NS_SWIFT_NAME(standBy(_:));
- (void)disconnect;
- (void)answerPairing:(BOOL)accepted NS_SWIFT_NAME(answerPairing(_:));
- (void)forget:(NSString*)host NS_SWIFT_NAME(forget(_:));
- (void)askAgain:(NSString*)host NS_SWIFT_NAME(askAgain(_:));
// [{"id", "name", "allowed"}]. `allowed`: o que o computador liga sem perguntar.
- (NSData*)trustedHosts NS_SWIFT_NAME(trustedHosts());

// ---- Funções, pelos nomes do protocolo ----

- (void)setFeature:(NSString*)feature on:(BOOL)on NS_SWIFT_NAME(setFeature(_:on:));
- (void)answerApproval:(NSString*)feature
              approved:(BOOL)approved NS_SWIFT_NAME(answerApproval(_:approved:));
- (void)interrupted:(NSString*)feature reason:(NSString*)reason NS_SWIFT_NAME(interrupted(_:reason:));
- (void)stopSharing;
- (void)setCameraFront:(BOOL)front
             maxHeight:(int32_t)maxHeight NS_SWIFT_NAME(setCamera(front:maxHeight:));
- (void)setProfile:(NSString*)profile NS_SWIFT_NAME(setProfile(_:));

// ---- Situação do aparelho ----

- (void)setDisplayName:(NSString*)name NS_SWIFT_NAME(setDisplayName(_:));
- (void)setCapabilities:(MDCapabilities)capabilities NS_SWIFT_NAME(setCapabilities(_:));
- (void)setForeground:(BOOL)foreground NS_SWIFT_NAME(setForeground(_:));
- (void)setPanelWidth:(int32_t)width
               height:(int32_t)height
           densityDpi:(int32_t)densityDpi NS_SWIFT_NAME(setPanel(width:height:densityDpi:));
// Na escala do Android, que é a do protocolo: 0 é frio, 4 é crítico e 5 é emergência.
- (void)setThermal:(int32_t)status NS_SWIFT_NAME(setThermal(_:));

// ---- Tela, toque, som e câmera ----

// Nulo solta a camada. Só na thread principal.
- (void)setLayer:(nullable AVSampleBufferDisplayLayer*)layer NS_SWIFT_NAME(setLayer(_:));
- (void)touch:(MDTouchPhase)phase
     contacts:(const MDContact*)contacts
        count:(NSInteger)count NS_SWIFT_NAME(touch(_:contacts:count:));
- (void)cancelTouch;
- (void)setVolume:(float)volume NS_SWIFT_NAME(setVolume(_:));
- (void)setCameraRotation:(int32_t)degrees NS_SWIFT_NAME(setCameraRotation(_:));
// Quadro H.264 como sai do codificador da Apple. `epoch` é o do plano que o pediu.
- (void)sendCamera:(CMSampleBufferRef)frame epoch:(uint32_t)epoch NS_SWIFT_NAME(sendCamera(_:epoch:));

@end

NS_ASSUME_NONNULL_END
