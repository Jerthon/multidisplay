// A câmera que os programas do Windows enxergam é uma biblioteca nossa (multidisplay-camera.dll), que o
// próprio Windows carrega. Aqui está o que o agente e ela precisam combinar.
#pragma once

#include <windows.h>

namespace md::win {

// Como o instalador a registra e como o agente pede por ela.
inline constexpr CLSID kCameraClass{
    0x823bf15d, 0x55d0, 0x4c0d, {0x8c, 0xdc, 0x36, 0xa2, 0xb8, 0x55, 0x22, 0x20}};
inline constexpr const wchar_t* kCameraClassText = L"{823BF15D-55D0-4C0D-8CDC-36A2B8552220}";
// Atributo da câmera com o nome do pipe de onde vem a imagem.
inline constexpr GUID kCameraPipe{
    0xfe616063, 0xa739, 0x4276, {0x9e, 0xe7, 0x3a, 0xf7, 0x3d, 0xcf, 0x6f, 0x25}};

} // namespace md::win
