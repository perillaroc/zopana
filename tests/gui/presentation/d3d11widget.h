#pragma once

#include <QJsonObject>
#include <QRhiWidget>
#include <memory>

class QOpenGLContext;

// This adapter is linked only by the standalone Windows presentation study.
// libmpv still draws with OpenGL. QRhiWidget submits a D3D11 texture to Qt.
class D3D11Widget : public QRhiWidget
{
    Q_OBJECT

public:
    enum class Failure { None, Unavailable, Register, Transfer };
    struct Counters {
        int contexts = 0, destroyed = 0, allocations = 0;
        int registrations = 0, unregistered = 0, locks = 0, unlocks = 0;
        int copies = 0, uploads = 0, submissions = 0;
        int requestedInterval = -1;
        QString adapter, fallback, error;
        QJsonObject report() const;
    };

    static void configurePresentation();
    explicit D3D11Widget(QWidget *parent);
    ~D3D11Widget() override;
    std::shared_ptr<const Counters> counters() const;
    void injectFailure(Failure failure);
    QOpenGLContext *context() const;
    bool isValid() const;
    void makeCurrent();
    void doneCurrent();
    unsigned defaultFramebufferObject() const;

signals:
    // Matches the existing widget interface. Measures submission, not scanout.
    void frameSwapped();

protected:
    virtual void initializeGL() = 0;
    virtual void paintGL() = 0;
    void initialize(QRhiCommandBuffer *) override;
    void render(QRhiCommandBuffer *commands) override;
    void releaseResources() override;

private:
    struct State;
    std::unique_ptr<State> state_;
};
