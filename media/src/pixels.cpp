#include "md/media/pixels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace md::pixels {
namespace {

constexpr std::int32_t kWhole = 256;
constexpr std::uint8_t kColorless = 128;

constexpr std::size_t toSize(std::int32_t value) {
    return static_cast<std::size_t>(value);
}

// Os centros das duas imagens coincidem. O último ponto nunca aponta para a borda: quem lê sempre
// pode olhar também o vizinho seguinte.
std::vector<Sample> samples(std::int32_t from, std::int32_t to) {
    std::vector<Sample> result(toSize(to));
    const double step = static_cast<double>(from) / to;
    for (std::int32_t index = 0; index < to; ++index) {
        const double position = std::clamp((index + 0.5) * step - 0.5, 0.0, from - 1.0);
        const std::int32_t at = std::min(static_cast<std::int32_t>(position), from - 2);
        const auto weight = static_cast<std::int32_t>(std::lround((position - at) * kWhole));
        result[toSize(index)] = {at, weight};
    }
    return result;
}

// ---- Tela ----

std::uint32_t load(const std::uint8_t* data) {
    std::uint32_t value = 0;
    std::memcpy(&value, data, sizeof value);
    return value;
}

// Mistura as quatro cores de dois pontos com metade das multiplicações: cada número leva duas.
std::uint32_t blend(std::uint32_t first, std::uint32_t second, std::uint32_t weight) {
    constexpr std::uint32_t kPair = 0x00FF00FF;
    constexpr std::uint32_t kHalf = 0x00800080;
    const std::uint32_t rest = kWhole - weight;
    const std::uint32_t even = (first & kPair) * rest + (second & kPair) * weight + kHalf;
    const std::uint32_t odd =
        ((first >> 8U) & kPair) * rest + ((second >> 8U) & kPair) * weight + kHalf;
    return ((even >> 8U) & kPair) | (odd & ~kPair);
}

// Os laços abaixo são simples de propósito: assim o compilador faz as contas de vários pontos juntos.
// Os pesos são os da norma BT.709 em 256 avos; os das cores somam zero, e um cinza nunca ganha cor.

void blendLines(const std::uint8_t* first, const std::uint8_t* second, std::int32_t weight,
                std::size_t bytes, std::uint8_t* out) {
    const auto share = static_cast<std::uint16_t>(weight);
    const auto rest = static_cast<std::uint16_t>(kWhole - weight);
    for (std::size_t index = 0; index < bytes; ++index) {
        out[index] =
            static_cast<std::uint8_t>((first[index] * rest + second[index] * share + 128) >> 8);
    }
}

// Uma linha com cada cor em separado.
struct Colors {
    std::uint8_t* blue;
    std::uint8_t* green;
    std::uint8_t* red;
};

void separate(const std::uint8_t* __restrict line, std::size_t width, const Colors& out) {
    std::uint8_t* __restrict blue = out.blue;
    std::uint8_t* __restrict green = out.green;
    std::uint8_t* __restrict red = out.red;
    for (std::size_t x = 0; x < width; ++x) {
        blue[x] = line[4 * x];
        green[x] = line[4 * x + 1];
        red[x] = line[4 * x + 2];
    }
}

void brightness(const Colors& line, std::size_t width, std::uint8_t* __restrict out) {
    const std::uint8_t* __restrict blue = line.blue;
    const std::uint8_t* __restrict green = line.green;
    const std::uint8_t* __restrict red = line.red;
    for (std::size_t x = 0; x < width; ++x) {
        const auto sum =
            static_cast<std::uint16_t>(47 * red[x] + 157 * green[x] + 16 * blue[x] + 128);
        out[x] = static_cast<std::uint8_t>(16 + (sum >> 8U));
    }
}

// Uma cor a cada quatro pontos: a média de dois da linha de cima e dois da de baixo.
std::int16_t average(const std::uint8_t* above, const std::uint8_t* below, std::size_t x) {
    return static_cast<std::int16_t>(
        (above[2 * x] + above[2 * x + 1] + below[2 * x] + below[2 * x + 1] + 2) >> 2);
}

void color(const Colors& above, const Colors& below, std::size_t pairs,
           std::uint8_t* __restrict out) {
    for (std::size_t x = 0; x < pairs; ++x) {
        const std::int16_t blue = average(above.blue, below.blue, x);
        const std::int16_t green = average(above.green, below.green, x);
        const std::int16_t red = average(above.red, below.red, x);
        const auto toBlue = static_cast<std::int16_t>(112 * blue - 86 * green - 26 * red + 128);
        const auto toRed = static_cast<std::int16_t>(112 * red - 102 * green - 10 * blue + 128);
        out[2 * x] = static_cast<std::uint8_t>(kColorless + (toBlue >> 8));
        out[2 * x + 1] = static_cast<std::uint8_t>(kColorless + (toRed >> 8));
    }
}

// ---- Câmera ----

// Um plano de imagem, com um ou dois bytes por ponto.
struct Plane {
    std::uint8_t* data;
    std::size_t stride;
};

// Preenche o destino a partir de quatro vizinhos de cada ponto da origem. Com `turned`, andar pela
// linha do destino é andar pela coluna da origem.
template <std::size_t kChannels>
void fill(const Plane& from, const std::vector<Sample>& across, const std::vector<Sample>& down,
          bool turned, const Plane& to) {
    const std::size_t columnStep = turned ? from.stride : kChannels;
    const std::size_t lineStep = turned ? kChannels : from.stride;
    for (std::size_t y = 0; y < down.size(); ++y) {
        const std::uint8_t* line = from.data + toSize(down[y].at) * lineStep;
        const std::int32_t below = down[y].weight;
        std::uint8_t* out = to.data + y * to.stride;
        for (const Sample& column : across) {
            const std::uint8_t* point = line + toSize(column.at) * columnStep;
            for (std::size_t channel = 0; channel < kChannels; ++channel, ++point) {
                const std::int32_t upper =
                    point[0] * (kWhole - column.weight) + point[columnStep] * column.weight;
                const std::int32_t lower = point[lineStep] * (kWhole - column.weight) +
                                           point[lineStep + columnStep] * column.weight;
                *out++ = static_cast<std::uint8_t>(
                    (upper * (kWhole - below) + lower * below + 32'768) >> 16);
            }
        }
    }
}

void paint(const Nv12& image, std::uint8_t luma, std::uint8_t blue, std::uint8_t red) {
    const std::size_t width = toSize(image.size.width);
    for (std::size_t y = 0; y < toSize(image.size.height); ++y) {
        std::memset(image.luma + y * image.stride, luma, width);
    }
    for (std::size_t y = 0; y < toSize(image.size.height / 2); ++y) {
        std::uint8_t* line = image.chroma + y * image.stride;
        for (std::size_t x = 0; x < width; x += 2) {
            line[x] = blue;
            line[x + 1] = red;
        }
    }
}

std::int32_t even(double value) {
    return static_cast<std::int32_t>(std::lround(value / 2.0)) * 2;
}

// A parte do destino que uma imagem ocupa inteira, no meio dele. O resto já sai pintado de preto.
Nv12 inside(Size content, const Nv12& to) {
    const RectF area = fitInside(content, to.size);
    const Size size{std::max(even(area.width), 2), std::max(even(area.height), 2)};
    if (size == to.size) return to;
    paint(to, 16, kColorless, kColorless);
    const std::size_t left = toSize(even((to.size.width - size.width) / 2.0 - 0.5));
    const std::size_t top = toSize(even((to.size.height - size.height) / 2.0 - 0.5));
    return {to.luma + top * to.stride + left, to.chroma + top / 2 * to.stride + left, to.stride,
            size};
}

} // namespace

Nv12 Nv12::over(std::span<std::uint8_t> block, Size size) {
    const std::size_t stride = toSize(size.width);
    return {block.data(), block.data() + stride * toSize(size.height), stride, size};
}

void ScreenConverter::prepare(Size from, Size to) {
    if (from == from_ && to == to_) return;
    from_ = from;
    to_ = to;
    columns_ = samples(from.width, to.width);
    lines_ = samples(from.height, to.height);
    blended_.resize(toSize(from.width) * 4);
    pair_.resize(toSize(to.width) * 4 * 2);
    colors_.resize(toSize(to.width) * 3 * 2);
}

const std::uint8_t* ScreenConverter::line(const Bgra& from, std::int32_t index, std::uint8_t* own) {
    if (from_ == to_) return from.data + toSize(index) * from.stride;
    const Sample& source = lines_[toSize(index)];
    const std::uint8_t* above = from.data + toSize(source.at) * from.stride;
    blendLines(above, above + from.stride, source.weight, blended_.size(), blended_.data());
    std::uint8_t* out = own;
    for (const Sample& column : columns_) {
        const std::uint8_t* point = blended_.data() + toSize(column.at) * 4;
        const std::uint32_t mixed =
            blend(load(point), load(point + 4), static_cast<std::uint32_t>(column.weight));
        std::memcpy(out, &mixed, sizeof mixed);
        out += sizeof mixed;
    }
    return own;
}

void ScreenConverter::convert(const Bgra& from, const Nv12& to) {
    prepare(from.size, to.size);
    const std::size_t width = toSize(to.size.width);
    const auto colorsAt = [&](std::size_t part) {
        std::uint8_t* base = colors_.data() + part * 3 * width;
        return Colors{base, base + width, base + 2 * width};
    };
    const std::array<Colors, 2> pair{colorsAt(0), colorsAt(1)};
    for (std::int32_t y = 0; y < to.size.height; y += 2) {
        for (std::int32_t part = 0; part < 2; ++part) {
            const Colors& colors = pair[toSize(part)];
            separate(line(from, y + part, pair_.data() + toSize(part) * 4 * width), width, colors);
            brightness(colors, width, to.luma + toSize(y + part) * to.stride);
        }
        color(pair[0], pair[1], width / 2, to.chroma + toSize(y / 2) * to.stride);
    }
}

void ScreenConverter::convertInside(const Bgra& from, const Nv12& to) {
    convert(from, inside(from.size, to));
}

void fit(const Nv12& from, Rotation rotation, const Nv12& to) {
    const bool turned = rotation == Rotation::Quarter || rotation == Rotation::ThreeQuarters;
    const Nv12 target = inside(turned ? from.size.transposed() : from.size, to);
    const Size size = target.size;

    // O destino é percorrido em ordem; o que muda com a rotação é o eixo da origem que cada um dos
    // dele acompanha, e em que sentido.
    const auto axes = [&](std::int32_t divisor) {
        const Size source{from.size.width / divisor, from.size.height / divisor};
        std::vector<Sample> across =
            samples(turned ? source.height : source.width, size.width / divisor);
        std::vector<Sample> down =
            samples(turned ? source.width : source.height, size.height / divisor);
        if (rotation == Rotation::Quarter || rotation == Rotation::Half) {
            std::ranges::reverse(across);
        }
        if (rotation == Rotation::Half || rotation == Rotation::ThreeQuarters) {
            std::ranges::reverse(down);
        }
        return std::pair{std::move(across), std::move(down)};
    };
    const auto luma = axes(1);
    fill<1>({from.luma, from.stride}, luma.first, luma.second, turned,
            {target.luma, target.stride});
    const auto chroma = axes(2);
    fill<2>({from.chroma, from.stride}, chroma.first, chroma.second, turned,
            {target.chroma, target.stride});
}

void blank(const Nv12& image) {
    paint(image, 36, 144, 120);
}

void draw(const Pointer& pointer, std::int32_t x, std::int32_t y, const Bgra& image) {
    // As duas máscaras vêm uma embaixo da outra, e a altura anunciada soma as duas.
    const std::int32_t height =
        pointer.kind == PointerKind::Mask ? pointer.size.height / 2 : pointer.size.height;
    const std::int32_t left = std::max(-x, 0);
    const std::int32_t right = std::min(pointer.size.width, image.size.width - x);
    for (std::int32_t row = std::max(-y, 0); row < std::min(height, image.size.height - y); ++row) {
        const std::uint8_t* source = pointer.data.data() + toSize(row) * pointer.stride;
        std::uint8_t* target = image.data + toSize(y + row) * image.stride;
        for (std::int32_t column = left; column < right; ++column) {
            std::uint8_t* point = target + toSize(x + column) * 4;
            if (pointer.kind == PointerKind::Mask) {
                const std::size_t byte = toSize(column / 8);
                const auto bit = static_cast<std::uint8_t>(0x80 >> (column % 8));
                const bool keep = (source[byte] & bit) != 0;
                const bool invert = (source[byte + toSize(height) * pointer.stride] & bit) != 0;
                for (int channel = 0; channel < 3; ++channel) {
                    const int kept = keep ? point[channel] : 0;
                    point[channel] = static_cast<std::uint8_t>(invert ? kept ^ 0xFF : kept);
                }
                continue;
            }
            const std::uint8_t* color = source + toSize(column) * 4;
            const int opacity = color[3];
            for (int channel = 0; channel < 3; ++channel) {
                if (pointer.kind == PointerKind::ColorMask) {
                    point[channel] =
                        opacity == 0 ? color[channel]
                                     : static_cast<std::uint8_t>(point[channel] ^ color[channel]);
                } else {
                    point[channel] = static_cast<std::uint8_t>(
                        (color[channel] * opacity + point[channel] * (255 - opacity) + 127) / 255);
                }
            }
        }
    }
}

} // namespace md::pixels
