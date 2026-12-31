// Aplicação externa de ensaio: ocupa a saída virtual com quatro cores e escreve cada toque que o
// compositor lhe entrega. Modos: `principal` ocupa a outra tela, onde nenhum toque pode chegar;
// `movimento` numera cada quadro na própria imagem e pisca um canto quando é tocada; com `textura`,
// uma faixa muda por inteiro a cada quadro e pesa na rede como um vídeo cheio de detalhe; `texto`
// rola de uma página de letras miúdas até outra, volta de uma vez, e deixa as duas em /tmp para
// quem confere a nitidez; com `slides`, as páginas só trocam, sem movimento algum entre elas;
// `interruptor` acende ou apaga um canto a cada toque, e nada mais muda; `moldura` é uma janela comum
// maximizada, com barra de título. Com vários aparelhos, `saida=<nome>` diz qual tela ocupar, e todas
// passam a ser chamadas pelo nome que o sistema lhes dá.
#include <QBackingStore>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QProcess>
#include <QScreen>
#include <QTimer>
#include <QTouchEvent>
#include <QWindow>
#ifdef Q_OS_WIN
#include <windows.h>
#include <QtGui/qscreen_platform.h>
#endif
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>

// O papel da tela no ensaio, e não o nome dela, que muda com o ambiente. O KDE põe "xdp" no nome da
// saída que o portal criou; o GNOME a apresenta como um modelo de monitor remoto, e o Windows, com o
// modelo que o driver diz ter.
bool isSecond(const QScreen* screen) {
    return screen->name().contains(QLatin1String("xdp")) ||
           screen->model().contains(QLatin1String("remote")) ||
           screen->model().contains(QLatin1String("VDD"));
}
QString output; // a de `saida=`
QString nameOf(const QScreen* screen) {
#ifdef Q_OS_WIN
    // O Qt mostra o nome comercial do monitor, igual em todas as telas dos aparelhos.
    const auto* const native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (native != nullptr && ::GetMonitorInfoW(native->handle(), &info) != 0) {
        return QString::fromWCharArray(info.szDevice);
    }
#endif
    return screen->name();
}
QByteArray roleOf(const QScreen* screen) {
    if (!output.isEmpty()) return nameOf(screen).toUtf8();
    return isSecond(screen) ? "segunda" : "principal";
}

class TouchWindow final : public QWindow {
  public:
    TouchWindow(bool moving, bool textured, bool written, bool slides, bool switching)
        : store_(this), moving_(moving), textured_(textured), written_(written),
          switching_(switching) {
        setSurfaceType(QSurface::RasterSurface);
        // Trocar de tela sem mudar de tamanho não redesenha a janela.
        connect(this, &QWindow::screenChanged, this, &TouchWindow::report);
        if (!written_) return;
        connect(&turn_, &QTimer::timeout, this, [this, slides] {
            if (scrolled_ == 0 && !slides) return roll_.start(16);
            scrolled_ = scrolled_ == 0 ? height() : 0;
            paint();
            announce("troca");
        });
        connect(&roll_, &QTimer::timeout, this, [this] {
            // Três telas, uma a cada nove quadros, como quem gira a roda do mouse depressa. É
            // movimento demais para a taxa, e a imagem chega borrada ao fim.
            scrolled_ = std::min(scrolled_ + height() / 9, height() * 3);
            paint();
            if (scrolled_ < height() * 3) return;
            roll_.stop();
            announce("rolagem");
        });
        turn_.start(2'000);
    }

  protected:
    void exposeEvent(QExposeEvent* /*event*/) override { paint(); }
    void resizeEvent(QResizeEvent* event) override {
        store_.resize(event->size());
        if (textured_) weave();
        if (written_) write();
        paint();
    }
    void touchEvent(QTouchEvent* event) override {
        for (const QEventPoint& point : event->points()) {
            std::printf("toque tipo=%d id=%d x=%.0f y=%.0f %s\n", static_cast<int>(event->type()),
                        point.id(), point.position().x(), point.position().y(),
                        point.state() == QEventPoint::Released ? "saiu" : "encostado");
        }
        if (event->type() == QEvent::TouchCancel) std::puts("cancelado"); // vem sem os dedos
        if (event->type() == QEvent::TouchBegin) {
            lit_ = !lit_;
            if (switching_) paint();
        }
        std::fflush(stdout);
        event->accept();
    }
    // No ritmo do compositor, como um vídeo ou um jogo.
    bool event(QEvent* event) override {
        if (event->type() != QEvent::UpdateRequest || !moving_) return QWindow::event(event);
        ++number_;
        std::printf("quadro %u %lld\n", number_ & 0xFFU, static_cast<long long>(nowUs()));
        std::fflush(stdout);
        QRegion changed = QRegion(strip()).united(track()).united(corner());
        if (textured_) changed += cloth();
        store_.beginPaint(changed);
        {
            QPainter painter(store_.paintDevice());
            paintMotion(painter);
        }
        store_.endPaint();
        store_.flush(changed);
        requestUpdate();
        return true;
    }

  private:
    static long long nowUs() {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        return std::chrono::duration_cast<std::chrono::microseconds>(now).count();
    }
    [[nodiscard]] QRect strip() const {
        const int top = height() * 9 / 10;
        return {0, top, width(), height() - top};
    }
    [[nodiscard]] QRect track() const { return {0, height() * 45 / 100, width(), height() / 10}; }
    [[nodiscard]] QRect corner() const { return {0, 0, width() / 8, height() / 5}; }
    [[nodiscard]] QRect cloth() const {
        return {0, height() * 56 / 100, width(), height() * 6 / 100};
    }

    // Chuvisco maior que a faixa: cada quadro mostra um pedaço, longe demais do anterior para o
    // codificador aproveitar o movimento.
    void weave() {
        weave_ = QImage(width() * 2, cloth().height() * 8, QImage::Format_RGB32);
        for (int y = 0; y < weave_.height(); ++y) {
            auto* const line = reinterpret_cast<QRgb*>(weave_.scanLine(y));
            for (int x = 0; x < weave_.width(); ++x) {
                const int light = 64 + static_cast<int>(random_() % 128U);
                line[x] = qRgb(light, light, light);
            }
        }
    }

    // Letras de 12 e 14 pontos com acentos, dígitos e cores, e linhas de um ponto, como em T07. A
    // primeira página é toda preta, porque letras coloridas dão ao codificador mais motivos para
    // refinar um bloco parado.
    void write() {
        const QString letters =
            QStringLiteral("abcdefghijklmnopqrstuvwxyzáâãàçéêíóôõú"
                           "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,;:%$()       ");
        const std::array inks{Qt::black, Qt::darkRed, Qt::darkBlue, Qt::darkGreen};
        for (unsigned number = 0; number < pages_.size(); ++number) {
            QImage& page = pages_[number];
            page = QImage(size(), QImage::Format_RGB32);
            page.fill(Qt::white);
            QPainter painter(&page);
            std::minstd_rand random(number + 1);
            for (int line = 0, top = 4; top < height(); ++line) {
                QFont font;
                font.setPixelSize(line % 2 == 0 ? 12 : 14);
                QString text;
                while (text.size() < width() / 6) {
                    text += letters[static_cast<qsizetype>(random()) % letters.size()];
                }
                painter.setFont(font);
                painter.setPen(number == 0
                                   ? Qt::black
                                   : inks[static_cast<std::size_t>(line) / 2 % inks.size()]);
                painter.drawText(8, top + font.pixelSize(), text);
                top += font.pixelSize() * 3 / 2;
                if (line % 4 == 3) painter.fillRect(0, top++, width(), 1, Qt::black);
            }
            painter.end();
            save(page, number);
        }
    }
    void announce(const char* how) const {
        std::printf("pagina %d %s %lld\n", scrolled_ == 0 ? 0 : 1, how,
                    static_cast<long long>(nowUs()));
        std::fflush(stdout);
    }
    // Só a luminância, na faixa e no padrão de cor do vídeo.
    static void save(const QImage& page, unsigned number) {
        QByteArray luma;
        luma.reserve(page.sizeInBytes() / 4);
        for (int y = 0; y < page.height(); ++y) {
            const auto* const line = reinterpret_cast<const QRgb*>(page.constScanLine(y));
            for (int x = 0; x < page.width(); ++x) {
                const double light =
                    0.2126 * qRed(line[x]) + 0.7152 * qGreen(line[x]) + 0.0722 * qBlue(line[x]);
                luma.append(static_cast<char>(std::lround(16 + light * 219 / 255)));
            }
        }
        QFile file(QStringLiteral("/tmp/pagina-%1.y").arg(number));
        if (file.open(QIODevice::WriteOnly)) file.write(luma);
    }

    // Número do quadro em oito blocos claros ou escuros, uma barra que corre e o canto que pisca.
    void paintMotion(QPainter& painter) {
        for (int bit = 0; bit < 8; ++bit) {
            const int left = width() * bit / 8;
            painter.fillRect(left, strip().top(), width() * (bit + 1) / 8 - left, strip().height(),
                             (number_ >> bit & 1U) != 0 ? Qt::white : Qt::black);
        }
        painter.fillRect(track(), Qt::darkGray);
        const int bar = width() / 20;
        painter.fillRect(static_cast<int>(number_ * 8U % static_cast<unsigned>(width())),
                         track().top(), bar, track().height(), Qt::white);
        painter.fillRect(corner(), lit_ ? Qt::white : Qt::black);
        if (!textured_) return;
        const QPoint from(
            static_cast<int>(random_() % static_cast<unsigned>(width())),
            static_cast<int>(random_() % static_cast<unsigned>(cloth().height() * 7)));
        painter.drawImage(cloth().topLeft(), weave_, QRect(from, cloth().size()));
    }
    void paint() {
        if (!isExposed()) return;
        const QRect all(QPoint(0, 0), size());
        store_.beginPaint(all);
        if (written_) {
            QPainter painter(store_.paintDevice());
            const int page = scrolled_ / height();
            const int top = -(scrolled_ % height());
            painter.drawImage(0, top, pages_[page % 2]);
            painter.drawImage(0, top + height(), pages_[(page + 1) % 2]);
        } else {
            QPainter painter(store_.paintDevice());
            const int w = width() / 2;
            const int h = height() / 2;
            painter.fillRect(0, 0, w, h, QColor(200, 0, 0));
            painter.fillRect(w, 0, width() - w, h, QColor(0, 200, 0));
            painter.fillRect(0, h, w, height() - h, QColor(0, 0, 200));
            painter.fillRect(w, h, width() - w, height() - h, QColor(200, 200, 200));
            if (moving_) paintMotion(painter);
            if (switching_ && lit_) painter.fillRect(corner(), Qt::white);
        }
        store_.endPaint();
        store_.flush(all);
        report();
        if (moving_) requestUpdate();
    }
    void report() const {
        std::printf("janela %dx%d em %s\n", width(), height(), roleOf(screen()).constData());
        std::fflush(stdout);
    }

    QBackingStore store_;
    const bool moving_;
    const bool textured_;
    const bool written_;
    const bool switching_;
    QImage weave_;
    std::array<QImage, 2> pages_;
    int scrolled_ = 0; // em pontos; as duas páginas se revezam pelo caminho
    QTimer turn_;
    QTimer roll_;
    std::minstd_rand random_{1};
    unsigned number_ = 0;
    bool lit_ = false;
};

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    const QStringList arguments = QGuiApplication::arguments();
    const bool primary = arguments.contains(QLatin1String("principal"));
    const QLatin1String chosen("saida=");
    for (const QString& argument : arguments) {
        if (argument.startsWith(chosen)) output = argument.mid(chosen.size());
    }
    const auto wanted = [&](const QScreen* screen) {
        return output.isEmpty() ? isSecond(screen) != primary : nameOf(screen) == output;
    };
    TouchWindow window(arguments.contains(QLatin1String("movimento")),
                       arguments.contains(QLatin1String("textura")),
                       arguments.contains(QLatin1String("texto")),
                       arguments.contains(QLatin1String("slides")),
                       arguments.contains(QLatin1String("interruptor")));
    // É pelo título que carry_window.sh a acha.
    window.setTitle(!output.isEmpty() ? output : QLatin1String(primary ? "principal" : "segunda"));
    // No GNOME, a janela nasce pequena na tela principal, é levada para a outra e só então a ocupa
    // inteira, como a pessoa faria. No KDE, basta o programa escolher a tela.
    const bool carried = !primary && qgetenv("XDG_CURRENT_DESKTOP") == "GNOME";

    const auto describe = [](const QScreen* screen) {
        const QRect area = screen->geometry();
        std::printf("tela %s %dx%d em %d,%d\n", roleOf(screen).constData(), area.width(),
                    area.height(), area.x(), area.y());
        std::fflush(stdout);
    };
    const auto follow = [&](const QScreen* screen) {
        describe(screen);
        QObject::connect(screen, &QScreen::geometryChanged, screen,
                         [&window, wanted, describe, screen] {
                             describe(screen);
#ifdef Q_OS_WIN
                             // Lá, uma janela que ocupa a tela inteira só acompanha a tela por conta própria.
                             if (wanted(screen)) window.setGeometry(screen->geometry());
#endif
                         });
    };
    QObject::connect(&app, &QGuiApplication::screenAdded, &app, follow);
    QObject::connect(&app, &QGuiApplication::screenRemoved, &app, [](const QScreen* screen) {
        std::printf("saiu %s\n", roleOf(screen).constData());
        std::fflush(stdout);
    });
    QTimer::singleShot(0, [&] {
        for (QScreen* screen : QGuiApplication::screens()) {
            follow(screen);
            if (wanted(screen) == carried) continue;
            window.setScreen(screen);
            window.setGeometry(screen->geometry()); // o Qt escolhe a tela de criação pela posição
        }
        if (arguments.contains(QLatin1String("moldura"))) return window.showMaximized();
        if (!carried) return window.showFullScreen();
        window.resize(640, 360);
        window.show();
        QObject::connect(&window, &QWindow::screenChanged, &window, [&](const QScreen* screen) {
            if (wanted(screen)) window.showFullScreen();
        });
        QProcess::startDetached(QStringLiteral("/src/tests/desktop/carry_window.sh"),
                                output.isEmpty() ? QStringList() : QStringList(output));
    });
    return app.exec();
}
