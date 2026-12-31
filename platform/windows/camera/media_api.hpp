// O que o Media Foundation do Windows 11 pede de uma câmera e que os cabeçalhos do MinGW ainda não têm.
#pragma once

#include <mfidl.h>
#include <mfobjects.h>

namespace md::win {

// Como em todas as interfaces do COM, sem destrutor virtual.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"

struct IMFMediaSource2 : public IMFMediaSourceEx {
    virtual HRESULT STDMETHODCALLTYPE SetMediaType(DWORD stream, IMFMediaType* type) = 0;
};

struct IMFMediaStream2 : public IMFMediaStream {
    virtual HRESULT STDMETHODCALLTYPE SetStreamState(MF_STREAM_STATE state) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetStreamState(MF_STREAM_STATE* state) = 0;
};

// De onde vem a memória das imagens de um vídeo.
enum class SampleAllocatorUsage : std::int32_t { Provided = 0, Custom = 1, None = 2 };

struct IMFSampleAllocatorControl : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetDefaultAllocator(DWORD stream, IUnknown* allocator) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAllocatorUsage(DWORD stream, DWORD* input,
                                                        SampleAllocatorUsage* usage) = 0;
};

// Um modo de uso da câmera, com os formatos que valem nele.
struct IMFSensorProfile : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetProfileId(void* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddProfileFilter(DWORD stream, const wchar_t* filter) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsMediaTypeSupported(DWORD stream, IMFMediaType* type,
                                                           BOOL* supported) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddBlockedControl(const wchar_t* control) = 0;
};

struct IMFSensorProfileCollection : public IUnknown {
    virtual DWORD STDMETHODCALLTYPE GetProfileCount() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProfile(DWORD index, IMFSensorProfile** profile) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddProfile(IMFSensorProfile* profile) = 0;
    virtual HRESULT STDMETHODCALLTYPE FindProfile(void* id, IMFSensorProfile** profile) = 0;
    virtual void STDMETHODCALLTYPE RemoveProfileByIndex(DWORD index) = 0;
    virtual void STDMETHODCALLTYPE RemoveProfile(IMFSensorProfile* profile) = 0;
};

#pragma GCC diagnostic pop

inline constexpr GUID kProvideAssociatedCameras{
    0xf0273718, 0x4a4d, 0x4ac5, {0xa1, 0x5d, 0x30, 0x5e, 0xb5, 0xe9, 0x06, 0x67}};
inline constexpr GUID kStreamFrameSourceTypes{
    0x17145fd1, 0x1b2b, 0x423c, {0x80, 0x01, 0x2b, 0x68, 0x33, 0xed, 0x35, 0x88}};
inline constexpr UINT32 kColorFrames = 1;
inline constexpr GUID kStreamShared{
    0x1cb378e9, 0xb279, 0x41d4, {0xaf, 0x97, 0x34, 0xa2, 0x43, 0xe6, 0x83, 0x20}};
inline constexpr GUID kStreamCategory{
    0x2939e7b8, 0xa62e, 0x4579, {0xb6, 0x74, 0xd4, 0x07, 0x3d, 0xfa, 0xbb, 0xba}};
inline constexpr GUID kStreamId{
    0x11bd5120, 0xd124, 0x446b, {0x88, 0xe6, 0x17, 0x06, 0x02, 0x57, 0xff, 0xf9}};
inline constexpr GUID kProfileCollection{
    0x36ebdc44, 0xb12c, 0x441b, {0x89, 0xf4, 0x08, 0xb2, 0xf4, 0x1a, 0x9c, 0xfc}};
inline constexpr GUID kLegacyProfile{
    0xb4894d81, 0x62b7, 0x4eec, {0x87, 0x40, 0x80, 0x65, 0x8c, 0x4a, 0x9d, 0x3e}};
// O tipo de vídeo de uma webcam comum.
inline constexpr GUID kVideoCapture{
    0xfb6c4281, 0x0353, 0x11d1, {0x90, 0x5f, 0x00, 0x00, 0xc0, 0xcc, 0x16, 0xba}};

} // namespace md::win

extern "C" {
HRESULT WINAPI MFCreateSensorProfile(REFGUID type, UINT32 index, const wchar_t* constraints,
                                     md::win::IMFSensorProfile** profile);
HRESULT WINAPI MFCreateSensorProfileCollection(md::win::IMFSensorProfileCollection** profiles);
}

__CRT_UUID_DECL(md::win::IMFMediaSource2, 0xfbb03414, 0xd13b, 0x4786, 0x83, 0x19, 0x5a, 0xc5, 0x1f,
                0xc0, 0xa1, 0x36)
__CRT_UUID_DECL(md::win::IMFMediaStream2, 0xc5bc37d6, 0x75c7, 0x46a1, 0xa1, 0x32, 0x81, 0xb5, 0xf7,
                0x23, 0xc2, 0x0f)
__CRT_UUID_DECL(md::win::IMFSampleAllocatorControl, 0xda62b958, 0x3a38, 0x4a97, 0xbd, 0x27, 0x14,
                0x9c, 0x64, 0x0c, 0x07, 0x71)
__CRT_UUID_DECL(md::win::IMFSensorProfile, 0x22f765d1, 0x8dab, 0x4107, 0x84, 0x6d, 0x56, 0xba, 0xf7,
                0x22, 0x15, 0xe7)
__CRT_UUID_DECL(md::win::IMFSensorProfileCollection, 0xc95ea55b, 0x0187, 0x48be, 0x93, 0x53, 0x8d,
                0x25, 0x07, 0x66, 0x23, 0x51)
