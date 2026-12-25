/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QRect>
#include <QtGui/QImage>

class QWidget;

namespace HistoryScreenshot {

// Shows a fullscreen overlay to select an area from `screenShot`,
// grabbed from the screen with the given `screenGeometry`.
// Returns the cropped image in `result`.
[[nodiscard]] bool SelectArea(
	QWidget *parent,
	const QRect &screenGeometry,
	const QImage &screenShot,
	QImage *result);

// Opens an editor with pen / rectangle / ellipse / text tools, colors
// and undo. Returns the edited image in `result`.
[[nodiscard]] bool Edit(QWidget *parent, QImage image, QImage *result);

} // namespace HistoryScreenshot
