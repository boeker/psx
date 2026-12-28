#ifndef OPENGLWINDOW_H
#define OPENGLWINDOW_H

#include <atomic>
#include <QWindow>

#include "psx/rendering/opengl_common/render_target.h"

class QOpenGLContext;

class OpenGLWindow : public QWindow, public PSX::Rendering::OpenGLCommon::RenderTarget {
    Q_OBJECT

public:
    OpenGLWindow(QWindow *parent = nullptr);
    ~OpenGLWindow();

    void createContext();
    QOpenGLContext* getContext();
    int get_height() override;
    int get_width() override;
    void swap_buffers() override;
    void make_current() override;
    bool is_visible() override;

signals:
    void closed();

protected:
    bool event(QEvent *event) override;
    void exposeEvent(QExposeEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    static QOpenGLContext *globalContext;
};

#endif
