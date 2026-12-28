#pragma once

#include "video/videowidget.h"

#include <QOpenGLFunctions>
#include <algorithm>

namespace FrameRows {
inline QByteArray displayedRows(VideoWidget &video)
{
    // Reading the existing FBO after frameSwapped avoids grabFramebuffer(),
    // which invokes paintGL and could render the target before it is shown.
    const QSize size = video.size() * video.devicePixelRatioF();
    constexpr int rowCount = 7;
    QByteArray rows(size.width() * rowCount * 4, Qt::Uninitialized);
    video.makeCurrent();
    auto *gl = video.context()->functions();
    for (int row = 0; row < rowCount; ++row) {
        const int y = size.height() * (row + 1) / (rowCount + 1);
        gl->glReadPixels(0, y, size.width(), 1, GL_RGBA, GL_UNSIGNED_BYTE, rows.data() + row * size.width() * 4);
    }
    const auto error = gl->glGetError();
    video.doneCurrent();
    return error == GL_NO_ERROR ? rows : QByteArray{};
}

inline int maxChannelDifference(QByteArrayView a, QByteArrayView b)
{
    if (a.isEmpty() || a.size() != b.size()) return 255;
    int difference = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        difference = std::max(difference, std::abs(int(uchar(a[i])) - int(uchar(b[i]))));
    return difference;
}
}
