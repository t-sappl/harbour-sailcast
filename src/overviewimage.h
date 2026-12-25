// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef OVERVIEWIMAGE_H
#define OVERVIEWIMAGE_H

#include <QImage>

#include "../core/overview.h"

// (479) The quick overview as a picture in portrait format (1080 x 1920), for messages
QImage paintOverview(const Overview::Sheet &sheet);

#endif // OVERVIEWIMAGE_H
