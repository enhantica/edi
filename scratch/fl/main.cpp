// Draws the structure view's model kinds on WARP at one Direct3D 11 feature level.
#include <QGuiApplication>
#include <QImage>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuick3DGeometry>
#include <QQuickGraphicsDevice>
#include <QQuickView>
#include <QTimer>
#include <QVector3D>
#include <QtQuick3D/QQuick3DInstancing>
#include <algorithm>
#include <cstdio>
#include <dxgi.h>

static int layout_failures = 0;
static int pipeline_failures = 0;

static void handler(QtMsgType, const QMessageLogContext&, const QString& message) {
    if (message.contains(QLatin1String("input layout"))) ++layout_failures;
    if (message.contains(QLatin1String("graphics pipeline"))) ++pipeline_failures;
    std::fprintf(stdout, "%s\n", qPrintable(message));
    std::fflush(stdout);
}

// The same table edi's StructureInstances packs.
class Instances : public QQuick3DInstancing {
    Q_OBJECT
    Q_PROPERTY(QString shape MEMBER shape_)

   protected:
    QByteArray getInstanceBuffer(int* count) override {
        QByteArray buffer(int(4 * sizeof(InstanceTableEntry)), Qt::Uninitialized);
        auto* out = reinterpret_cast<InstanceTableEntry*>(buffer.data());
        for (int i = 0; i < 4; ++i) {
            const QVector3D scale = shape_ == "cylinder" ? QVector3D(4, 300, 4) : QVector3D(40, 40, 40);
            out[i] = calculateTableEntryFromQuaternion(QVector3D(-240 + 160 * i, 0, 0), scale,
                                                       QQuaternion::fromEulerAngles(0, 0, 30.f * i), QColor(40, 40, 200));
        }
        if (count) *count = 4;
        return buffer;
    }

   private:
    QString shape_;
};

// The vertex layouts of edi's PolyhedraGeometry (position, normal, colour) and SharedSiteGeometry (also uv and an
// index buffer).
class Mesh : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(bool shared READ shared WRITE setShared)

   public:
    bool shared() const { return shared_; }
    void setShared(bool shared) {
        shared_ = shared;
        struct Vertex {
            float position[3];
            float normal[3];
            float uv[2];
            float color[4];
        };
        const float s = 120;
        const Vertex corners[3]{{{-s, -s, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
                                {{s, -s, 0}, {0, 0, 1}, {1, 0}, {0, 1, 0, 1}},
                                {{0, s, 0}, {0, 0, 1}, {0, 1}, {0, 0, 1, 1}}};
        clear();
        QByteArray data;
        if (shared_) {
            data = QByteArray(reinterpret_cast<const char*>(corners), sizeof(corners));
            setStride(int(sizeof(Vertex)));
            addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
            addAttribute(Attribute::NormalSemantic, int(offsetof(Vertex, normal)), Attribute::F32Type);
            addAttribute(Attribute::TexCoord0Semantic, int(offsetof(Vertex, uv)), Attribute::F32Type);
            addAttribute(Attribute::ColorSemantic, int(offsetof(Vertex, color)), Attribute::F32Type);
            addAttribute(Attribute::IndexSemantic, 0, Attribute::U32Type);
            const quint32 index[3]{0, 1, 2};
            setIndexData(QByteArray(reinterpret_cast<const char*>(index), sizeof(index)));
        } else {
            struct Plain {
                float position[3];
                float normal[3];
                float color[4];
            };
            Plain plain[3];
            for (int i = 0; i < 3; ++i) {
                std::copy(corners[i].position, corners[i].position + 3, plain[i].position);
                std::copy(corners[i].normal, corners[i].normal + 3, plain[i].normal);
                std::copy(corners[i].color, corners[i].color + 4, plain[i].color);
            }
            data = QByteArray(reinterpret_cast<const char*>(plain), sizeof(plain));
            setStride(int(sizeof(Plain)));
            addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
            addAttribute(Attribute::NormalSemantic, int(offsetof(Plain, normal)), Attribute::F32Type);
            addAttribute(Attribute::ColorSemantic, int(offsetof(Plain, color)), Attribute::F32Type);
        }
        setVertexData(data);
        setPrimitiveType(PrimitiveType::Triangles);
        setBounds(QVector3D(-s, -s, -1), QVector3D(s, s, 1));
        update();
    }

   private:
    bool shared_ = false;
};

static bool warp(LUID* luid) {
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return false;
    bool found = false;
    IDXGIAdapter1* adapter = nullptr;
    for (UINT i = 0; !found && factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc;
        adapter->GetDesc1(&desc);
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            *luid = desc.AdapterLuid;
            found = true;
        }
        adapter->Release();
    }
    factory->Release();
    return found;
}

int main(int argc, char** argv) {
    qInstallMessageHandler(handler);
    QGuiApplication app(argc, argv);
    const QString part = argc > 1 ? QString::fromLatin1(argv[1]) : QStringLiteral("all");
    const int level = argc > 2 ? QString::fromLatin1(argv[2]).toInt(nullptr, 16) : 0;
    qmlRegisterType<Instances>("Probe", 1, 0, "Instances");
    qmlRegisterType<Mesh>("Probe", 1, 0, "Mesh");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
    QQuickView view;
    LUID luid{};
    if (!warp(&luid)) {
        std::printf("RESULT %s %x no-warp\n", qPrintable(part), level);
        return 2;
    }
    view.setGraphicsDevice(QQuickGraphicsDevice::fromAdapter(luid.LowPart, luid.HighPart, level));
    view.rootContext()->setContextProperty("part", part);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setSource(QUrl("qrc:/scene.qml"));
    view.resize(800, 600);
    view.show();
    QTimer::singleShot(3000, &app, [&] {
        const QImage image = view.grabWindow();
        int drawn = 0;
        for (int y = 0; y < image.height(); y += 2)
            for (int x = 0; x < image.width(); x += 2)
                if (image.pixel(x, y) != qRgb(255, 255, 255)) ++drawn;
        std::printf("RESULT part=%s level=%x layout_failures=%d pipeline_failures=%d drawn=%d size=%dx%d\n",
                    qPrintable(part), level, layout_failures, pipeline_failures, drawn, image.width(), image.height());
        std::fflush(stdout);
        app.quit();
    });
    return app.exec();
}

#include "main.moc"
