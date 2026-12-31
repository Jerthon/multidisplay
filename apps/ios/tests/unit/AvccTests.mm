// A conversão entre o H.264 do protocolo e o da Apple, com unidades inventadas: só importa o tipo delas.
#include <initializer_list>
#include <vector>

#import <XCTest/XCTest.h>

#include "avcc.hpp"
#include "md/media/h264.hpp"

using md::Bytes;
using md::ios::parameterSets;
using md::ios::toAnnexB;
using md::ios::toAvcc;

namespace {

const Bytes sps{0x67, 0x42, 0x00, 0x1F};
const Bytes pps{0x68, 0xCE, 0x3C, 0x80};
const Bytes reference{0x65, 0x88, 0x84, 0x21};
const Bytes slice{0x41, 0x9A, 0x02};

Bytes annexB(std::initializer_list<Bytes> units) {
    Bytes frame;
    for (const Bytes& unit : units) md::h264::appendNal(frame, unit);
    return frame;
}

} // namespace

@interface AvccTests : XCTestCase
@end

@implementation AvccTests

- (void)testParametrosSaemUmaVezCadaESemCodigoDeInicio {
    const std::vector<Bytes> sets = parameterSets(annexB({pps, sps, sps, pps, reference}));
    const std::vector<Bytes> expected{sps, pps};
    XCTAssertTrue(sets == expected);
    XCTAssertTrue(parameterSets(annexB({slice})).empty());
}

- (void)testQuadroLevaSoAImagemComOTamanhoNaFrente {
    const Bytes delimiter{0x09, 0x10};
    const Bytes filler{0x0C, 0xFF, 0x80};
    const Bytes frame = toAvcc(annexB({delimiter, sps, pps, reference, slice, filler}));
    const Bytes expected{0, 0, 0, 4, 0x65, 0x88, 0x84, 0x21, 0, 0, 0, 3, 0x41, 0x9A, 0x02};
    XCTAssertTrue(frame == expected);
}

- (void)testQuadroDaCameraGanhaOsParametrosNaFrente {
    const Bytes expected = annexB({sps, pps, reference, slice});
    XCTAssertTrue(toAnnexB(toAvcc(expected), 4, {sps, pps}) == expected);
    const Bytes shortSizes{0, 4, 0x65, 0x88, 0x84, 0x21, 0, 3, 0x41, 0x9A, 0x02};
    XCTAssertTrue(toAnnexB(shortSizes, 2, {sps, pps}) == expected);
}

- (void)testTamanhoErradoDescartaOQuadro {
    const Bytes beyond{0, 0, 0, 9, 0x65, 0x88};
    XCTAssertTrue(toAnnexB(beyond, 4, {}).empty());
    const Bytes nothing{0, 0, 0, 0};
    XCTAssertTrue(toAnnexB(nothing, 4, {}).empty());
    const Bytes cut{0, 0, 1};
    XCTAssertTrue(toAnnexB(cut, 4, {}).empty());
}

@end
