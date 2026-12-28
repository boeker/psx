#include "openglwindow.h"

#include <glad/glad.h>
#include <QOpenGLContext>

#include <iostream>

#include "psx/util/log.h"

using namespace util;

QOpenGLContext *OpenGLWindow::globalContext = nullptr;

OpenGLWindow::OpenGLWindow(QWindow *parent)
    : QWindow(parent) {
    setSurfaceType(QWindow::OpenGLSurface);
    show();
}

OpenGLWindow::~OpenGLWindow() {
}

QOpenGLContext* OpenGLWindow::getContext() {
    return globalContext;
}

int OpenGLWindow::get_height() {
    return devicePixelRatio() * height();
}

int OpenGLWindow::get_width() {
    return devicePixelRatio() * width();
}

void OpenGLWindow::swap_buffers() {
    globalContext->swapBuffers(this);
}

void OpenGLWindow::make_current() {
    if (globalContext) {
        globalContext->makeCurrent(this);
    }
}

bool OpenGLWindow::is_visible() {
    return QWindow::isVisible();
}

bool OpenGLWindow::event(QEvent *event) {
    switch (event->type()) {
        case QEvent::UpdateRequest:
            // TODO update
            return true;
        default:
            return QWindow::event(event);
    }
}

void OpenGLWindow::exposeEvent(QExposeEvent *event) {
    // TODO update
}

void OpenGLWindow::resizeEvent(QResizeEvent *event) {
}

void OpenGLWindow::closeEvent(QCloseEvent *event) {
    emit closed();
}

void OpenGLWindow::createContext() {
    if (globalContext != nullptr) {
        return;
    }

    LOGL_MSC(LogLevel::INFO, "Creating OpenGL context");
    globalContext = new QOpenGLContext(this);
    QSurfaceFormat format(requestedFormat());
    format.setSwapInterval(0); // Disable vertical sync
    globalContext->setFormat(format);
    globalContext->create();
    globalContext->makeCurrent(this);

    LOGL_MSC(LogLevel::INFO, "Initializing GLAD");
    auto getProcAddress = [](const char *name) -> QFunctionPointer {
        return globalContext->getProcAddress(name);
    };

    if (!gladLoadGLLoader((GLADloadproc)+getProcAddress)) {
        LOGL_MSC(LogLevel::INFO, "Failed to initialize GLAD");
    }
}

