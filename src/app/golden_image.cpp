#include "app/golden_image.h"

#include "app/viewport/vulkan_viewport.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace cumadh::app {

std::optional<QImage> reduceFrame(const ReadbackImage& frame, int outWidth, int outHeight, QString& error) {
    const int height = frame.height;
    const int width = height * 4 / 3;
    if (frame.width < width || height < outHeight) {
        error = QStringLiteral("the viewport (%1 x %2) is narrower than 4:3 or too small")
                    .arg(frame.width)
                    .arg(height);
        return std::nullopt;
    }
    const int left = (frame.width - width) / 2;
    QImage image(outWidth, outHeight, QImage::Format_RGB888);
    for (int y = 0; y < outHeight; ++y) {
        const int y0 = y * height / outHeight;
        const int y1 = (y + 1) * height / outHeight;
        for (int x = 0; x < outWidth; ++x) {
            const int x0 = left + x * width / outWidth;
            const int x1 = left + (x + 1) * width / outWidth;
            double r = 0.0;
            double g = 0.0;
            double b = 0.0;
            for (int sy = y0; sy < y1; ++sy) {
                for (int sx = x0; sx < x1; ++sx) {
                    const render::Rgb8 p = frame.at(sx, sy);
                    r += p.r;
                    g += p.g;
                    b += p.b;
                }
            }
            const double n = static_cast<double>((y1 - y0) * (x1 - x0));
            image.setPixel(x, y,
                           qRgb(static_cast<int>(std::lround(r / n)), static_cast<int>(std::lround(g / n)),
                                static_cast<int>(std::lround(b / n))));
        }
    }
    return image;
}

GoldenDifference compareImages(const QImage& a, const QImage& b, int pixelTolerance, int changedLevels) {
    GoldenDifference d;
    const int n = a.width() * a.height();
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            const int dr = std::abs(qRed(p) - qRed(q));
            const int dg = std::abs(qGreen(p) - qGreen(q));
            const int db = std::abs(qBlue(p) - qBlue(q));
            d.mean += dr + dg + db;
            const int worst = std::max({dr, dg, db});
            d.outliers += worst > pixelTolerance ? 1 : 0;
            d.changed += worst > changedLevels ? 1 : 0;
        }
    }
    d.mean /= 3.0 * n;
    d.outliers /= n;
    d.changed /= n;
    return d;
}

QImage frameImage(const ReadbackImage& frame) {
    QImage image(frame.width, frame.height, QImage::Format_RGB888);
    for (int y = 0; y < frame.height; ++y) {
        for (int x = 0; x < frame.width; ++x) {
            const render::Rgb8 p = frame.at(x, y);
            image.setPixel(x, y, qRgb(p.r, p.g, p.b));
        }
    }
    return image;
}

} // namespace cumadh::app
