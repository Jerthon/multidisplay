#include "duplication.hpp"

#include <array>
#include <utility>

#include "md/core/log.hpp"

namespace md::win {
namespace {

// A saída de vídeo por trás de um monitor, e a placa em que ela está. A cópia só funciona nessa placa.
Com<IDXGIOutput1> outputOf(const std::wstring& device, Com<IDXGIAdapter1>& owner) {
    Com<IDXGIFactory1> factory;
    if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) return nullptr;
    Com<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()) == S_OK; ++i) {
        Com<IDXGIOutput> output;
        for (UINT j = 0; adapter->EnumOutputs(j, output.ReleaseAndGetAddressOf()) == S_OK; ++j) {
            DXGI_OUTPUT_DESC description{};
            Com<IDXGIOutput1> found;
            if (FAILED(output->GetDesc(&description)) || device != description.DeviceName ||
                FAILED(output.As(&found))) {
                continue;
            }
            owner = adapter;
            return found;
        }
    }
    return nullptr;
}

pixels::PointerKind kindOf(UINT type) {
    if (type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME) return pixels::PointerKind::Mask;
    if (type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR) return pixels::PointerKind::ColorMask;
    return pixels::PointerKind::Color;
}

} // namespace

std::unique_ptr<Duplication> Duplication::open(const std::wstring& device, Failure& failure) {
    std::unique_ptr<Duplication> duplication(new Duplication);
    return duplication->connect(device, failure) ? std::move(duplication) : nullptr;
}

Duplication::~Duplication() {
    if (holding_) duplication_->ReleaseFrame();
}

bool Duplication::connect(const std::wstring& device, Failure& failure) {
    // A thread acompanha a área de trabalho em uso. Sem direito a ela, é uma tela de senha.
    const HDESK desktop = ::OpenInputDesktop(0, FALSE, GENERIC_READ);
    if (desktop == nullptr) {
        failure = Failure::Protected;
        return false;
    }
    ::SetThreadDesktop(desktop);
    ::CloseDesktop(desktop);

    Com<IDXGIAdapter1> adapter;
    const Com<IDXGIOutput1> output = outputOf(device, adapter);
    if (!output) {
        failure = Failure::Gone;
        return false;
    }
    failure = Failure::Refused;
    HRESULT result = ::D3D11CreateDevice(
        adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
        0, D3D11_SDK_VERSION, device_.GetAddressOf(), nullptr, context_.GetAddressOf());
    if (SUCCEEDED(result)) {
        result = output->DuplicateOutput(device_.Get(), duplication_.GetAddressOf());
    }
    if (FAILED(result)) {
        if (result == E_ACCESSDENIED) failure = Failure::Protected;
        log::debug("vídeo", "a cópia da tela foi recusada ({:#x})",
                   static_cast<std::uint32_t>(result));
        return false;
    }
    DXGI_OUTDUPL_DESC description{};
    duplication_->GetDesc(&description);
    size_ = {static_cast<std::int32_t>(description.ModeDesc.Width),
             static_cast<std::int32_t>(description.ModeDesc.Height)};
    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = description.ModeDesc.Width;
    texture.Height = description.ModeDesc.Height;
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texture.SampleDesc.Count = 1;
    texture.Usage = D3D11_USAGE_DEFAULT;
    if (FAILED(device_->CreateTexture2D(&texture, nullptr, last_.GetAddressOf()))) return false;
    texture.Usage = D3D11_USAGE_STAGING;
    texture.CPUAccessFlags = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(device_->CreateTexture2D(&texture, nullptr, staging_.GetAddressOf()));
}

Duplication::Update Duplication::wait(Millis limit) {
    // Devolver o quadro só agora deixa o Windows juntar nele tudo o que mudou enquanto isso.
    if (std::exchange(holding_, false) && FAILED(duplication_->ReleaseFrame())) return Update::Lost;
    DXGI_OUTDUPL_FRAME_INFO frame{};
    Com<IDXGIResource> resource;
    const HRESULT result = duplication_->AcquireNextFrame(static_cast<UINT>(limit.count()), &frame,
                                                          resource.GetAddressOf());
    if (result == DXGI_ERROR_WAIT_TIMEOUT) return Update::Nothing;
    if (FAILED(result)) return Update::Lost;
    holding_ = true;
    // Quando o ponteiro já faz parte da imagem, o Windows o anuncia como invisível.
    const bool drawn = visible_;
    const bool pointer = frame.LastMouseUpdateTime.QuadPart != 0;
    if (pointer) updatePointer(frame);
    // Sem uma apresentação nova, o quadro só traz notícias do ponteiro.
    const bool image = frame.LastPresentTime.QuadPart != 0 || !started_;
    if (image) {
        Com<ID3D11Texture2D> texture;
        if (FAILED(resource.As(&texture))) return Update::Lost;
        context_->CopyResource(last_.Get(), texture.Get());
        started_ = true;
    }
    return image || (pointer && (visible_ || drawn)) ? Update::Image : Update::Nothing;
}

void Duplication::updatePointer(const DXGI_OUTDUPL_FRAME_INFO& frame) {
    visible_ = frame.PointerPosition.Visible != 0;
    if (visible_) corner_ = frame.PointerPosition.Position;
    if (frame.PointerShapeBufferSize == 0) return;
    pointer_.data.resize(frame.PointerShapeBufferSize);
    DXGI_OUTDUPL_POINTER_SHAPE_INFO shape{};
    UINT size = 0;
    if (FAILED(duplication_->GetFramePointerShape(static_cast<UINT>(pointer_.data.size()),
                                                  pointer_.data.data(), &size, &shape))) {
        pointer_.size = {};
        return;
    }
    pointer_.kind = kindOf(shape.Type);
    pointer_.size = {static_cast<std::int32_t>(shape.Width),
                     static_cast<std::int32_t>(shape.Height)};
    pointer_.stride = shape.Pitch;
}

bool Duplication::read(const std::function<void(const pixels::Bgra& image)>& use) {
    context_->CopyResource(staging_.Get(), last_.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context_->Map(staging_.Get(), 0, D3D11_MAP_READ_WRITE, 0, &mapped))) return false;
    const pixels::Bgra image{static_cast<std::uint8_t*>(mapped.pData), mapped.RowPitch, size_};
    if (visible_) pixels::draw(pointer_, corner_.x, corner_.y, image);
    use(image);
    context_->Unmap(staging_.Get(), 0);
    return true;
}

} // namespace md::win
