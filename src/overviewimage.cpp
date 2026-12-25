// SPDX-License-Identifier: GPL-3.0-or-later
#include "overviewimage.h"

#include <QFontMetrics>
#include <QGuiApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

namespace {

const int Width = 1080;
const int Height = 1920;
const int Margin = 60;
const int Inner = Width - 2 * Margin;
const QColor Accent(0xff, 0xb4, 0xa0);
const QColor Muted(0xe6, 0xc3, 0xb9);

QFont fontOf(int pixels, bool bold = false)
{
    QFont font = QGuiApplication::font();
    font.setPixelSize(pixels);
    font.setBold(bold);
    return font;
}

// One line, cut at its end; the size goes down first (to two thirds) when it does not fit
void line(QPainter &p, const QRect &box, const QString &text, int pixels, const QColor &color, bool bold = false,
          Qt::Alignment align = Qt::AlignLeft)
{
    int size = pixels;
    while (size > pixels * 2 / 3 && QFontMetrics(fontOf(size, bold)).width(text) > box.width()) {
        size -= 2;
    }
    p.setFont(fontOf(size, bold));
    p.setPen(color);
    p.drawText(box, int(align | Qt::AlignVCenter) | Qt::TextSingleLine,
               QFontMetrics(p.font()).elidedText(text, Qt::ElideRight, box.width()));
}

void cover(QPainter &p, const QRect &box, const Overview::Item &item, int radius)
{
    p.save();
    QPainterPath path;
    path.addRoundedRect(box, radius, radius);
    p.setClipPath(path);
    const QImage image = item.cover.isEmpty() ? QImage() : QImage::fromData(item.cover);
    if (image.isNull()) {
        p.fillRect(box, QColor(255, 255, 255, 45));
        line(p, box, item.title.trimmed().left(1).toUpper(), box.height() / 2, Qt::white, true, Qt::AlignHCenter);
    } else {
        p.drawImage(box, image.scaled(box.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)
                                 .copy(0, 0, box.width(), box.height()));
    }
    p.restore();
}

void bar(QPainter &p, const QRect &box, const QColor &color)
{
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawRoundedRect(box, box.height() / 2.0, box.height() / 2.0);
}

} // namespace

QImage paintOverview(const Overview::Sheet &s)
{
    QImage image(Width, Height, QImage::Format_RGB32);
    QPainter p(&image);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    QLinearGradient ground(0, 0, Width, Height);
    ground.setColorAt(0, QColor(0x54, 0x1c, 0x3a));
    ground.setColorAt(0.5, QColor(0x2b, 0x12, 0x0b));
    ground.setColorAt(1, QColor(0x0f, 0x2a, 0x33));
    p.fillRect(image.rect(), ground);

    int y = 0;
    if (!s.wall.isEmpty()) {
        const int side = Width / 8;
        for (int i = 0; i < s.wall.size(); ++i) {
            cover(p, QRect((i % 8) * side + 1, (i / 8) * side + 1, side - 3, side - 3), s.wall.at(i), 6);
        }
        y = ((s.wall.size() + 7) / 8) * side;
    }

    // The heights of the parts; what is left over goes between them
    const int rows = qMax(0, s.top.size() - 1);
    const int head = 80 + 52 + 180 + (s.comparison.isEmpty() ? 0 : 54);
    const int boxes = 140;
    const int top = s.top.isEmpty() ? 0 : 62 + 210 + rows * 74;
    const int found = s.discovery.isEmpty() ? 0 : 62 + 84;
    const int course = s.bars.size() > 1 ? 56 + 110 + 36 : 0;
    const int foot = (s.closing.isEmpty() ? 0 : 58) + 50;
    int parts = 3;
    parts += (top > 0) + (found > 0) + (course > 0);
    const int gap = qBound(12, (Height - 30 - y - head - boxes - top - found - course - foot) / parts, 90);

    y += gap;
    line(p, QRect(Margin, y, Inner, 80), s.title, 66, Qt::white, true);
    y += 80;
    line(p, QRect(Margin, y, Inner, 52), s.period, 38, Accent);
    y += 52;
    p.setFont(fontOf(180, true));
    const int numberWidth = qMin(Inner - 260, p.fontMetrics().width(s.number));
    line(p, QRect(Margin, y, numberWidth + 4, 180), s.number, 180, Accent, true);
    line(p, QRect(Margin + numberWidth + 34, y + 70, Inner - numberWidth - 34, 100), s.unit, 64, Qt::white);
    y += 180;
    if (!s.comparison.isEmpty()) {
        line(p, QRect(Margin, y, Inner, 54), s.comparison, 38, Muted);
        y += 54;
    }

    y += gap;
    const int half = (Inner - 30) / 2;
    const QString values[2] = { s.episodes, s.podcasts };
    const QString labels[2] = { s.episodesLabel, s.podcastsLabel };
    for (int i = 0; i < 2; ++i) {
        const QRect box(Margin + i * (half + 30), y, half, boxes);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 32));
        p.drawRoundedRect(box, 22, 22);
        line(p, QRect(box.x() + 12, y + 12, half - 24, 70), values[i], 62, i == 0 ? QColor(0x9d, 0xe0, 0xba) : QColor(0x9c, 0xcb, 0xff),
             true, Qt::AlignHCenter);
        line(p, QRect(box.x() + 12, y + 84, half - 24, 44), labels[i], 32, Muted, false, Qt::AlignHCenter);
    }
    y += boxes;

    static const QColor colors[4] = { QColor(0x6a, 0x9a, 0x3f), QColor(0xb8, 0x76, 0x2c), QColor(0xc2, 0x3a, 0x3a), QColor(0x2f, 0x93, 0x93) };
    if (top > 0) {
        y += gap;
        line(p, QRect(Margin, y, Inner, 56), s.topTitle, 42, Accent, true);
        y += 62;
        const Overview::Item &first = s.top.first();
        cover(p, QRect(Margin, y, 200, 200), first, 20);
        const int x = Margin + 236;
        line(p, QRect(x, y + 14, Width - Margin - x, 70), first.title, 52, Qt::white, true);
        line(p, QRect(x, y + 84, Width - Margin - x, 50), first.value, 38, Muted);
        bar(p, QRect(x, y + 152, Width - Margin - x, 18), Accent);
        y += 210;
        for (int i = 1; i < s.top.size(); ++i) {
            const Overview::Item &item = s.top.at(i);
            cover(p, QRect(Margin, y + 6, 62, 62), item, 10);
            line(p, QRect(Margin + 84, y + 6, 380, 62), item.title, 34, Qt::white);
            bar(p, QRect(Margin + 486, y + 30, qMax(14, qRound(280 * qBound(0.0, item.share, 1.0))), 14), colors[(i - 1) % 4]);
            line(p, QRect(Margin + 776, y + 6, Inner - 776, 62), item.value, 34, Accent, false, Qt::AlignRight);
            y += 74;
        }
    }
    if (found > 0) {
        y += gap;
        line(p, QRect(Margin, y, Inner, 56), s.discoveryTitle, 42, Accent, true);
        y += 62;
        const Overview::Item &item = s.discovery.first();
        cover(p, QRect(Margin, y, 80, 80), item, 12);
        line(p, QRect(Margin + 104, y, 660, 80), item.title, 38, Qt::white, true);
        line(p, QRect(Margin + 776, y, Inner - 776, 80), item.value, 34, Accent, false, Qt::AlignRight);
        y += 84;
    }
    if (course > 0) {
        y += gap;
        line(p, QRect(Margin, y, Inner, 50), s.barsTitle, 36, Muted);
        y += 56;
        const double step = double(Inner) / s.bars.size();
        for (int i = 0; i < s.bars.size(); ++i) {
            const int height = qMax(5, qRound(110 * qBound(0.0, s.bars.at(i).share, 1.0)));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(Accent.red(), Accent.green(), Accent.blue(), 220));
            p.drawRoundedRect(QRectF(Margin + i * step, y + 110 - height, qMax(3.0, step * 0.74), height), 5, 5);
        }
        y += 110;
        line(p, QRect(Margin, y, Inner / 2, 36), s.bars.first().label, 26, Muted);
        line(p, QRect(Margin + Inner / 2, y, Inner / 2, 36), s.bars.last().label, 26, Muted, false, Qt::AlignRight);
        y += 36;
    }
    y = Height - 26 - foot;
    if (!s.closing.isEmpty()) {
        line(p, QRect(Margin, y, Inner, 50), s.closing, 36, Qt::white, false, Qt::AlignHCenter);
        y += 58;
    }
    // The icon beside the line, both centered together
    const QImage icon = s.icon.isEmpty() ? QImage() : QImage::fromData(s.icon);
    p.setFont(fontOf(28));
    const int textWidth = qMin(Inner - 60, p.fontMetrics().width(s.madeWith) + 4);
    const int iconWidth = icon.isNull() ? 0 : 54;
    const int x = (Width - textWidth - iconWidth) / 2;
    if (!icon.isNull()) {
        p.drawImage(QRect(x, y + 4, 42, 42), icon);
    }
    line(p, QRect(x + iconWidth, y, textWidth, 50), s.madeWith, 28, Muted);
    p.end();
    return image;
}
