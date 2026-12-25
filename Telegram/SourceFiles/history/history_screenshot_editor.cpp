/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "history/history_screenshot_editor.h"

#include <QtCore/QPointF>
#include <QtCore/QPointer>
#include <QtCore/QSize>
#include <QtCore/QtMath>
#include <QtGui/QColor>
#include <QtGui/QCursor>
#include <QtGui/QFont>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QInputDialog>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <vector>

namespace HistoryScreenshot {
namespace {

enum class Tool {
	Pen,
	Rect,
	Ellipse,
	Text,
};

constexpr auto kMinSelection = 8;
constexpr auto kUndoLimit = 20;

QColor DefaultColor() {
	return QColor(255, 59, 48);
}

QRectF Normalized(const QPointF &a, const QPointF &b) {
	return QRectF(
		QPointF(std::min(a.x(), b.x()), std::min(a.y(), b.y())),
		QPointF(std::max(a.x(), b.x()), std::max(a.y(), b.y())));
}

class AreaSelector final : public QDialog {
public:
	AreaSelector(QWidget *parent, const QRect &screenGeometry, const QImage &shot);

	[[nodiscard]] bool hasResult() const {
		return !_result.isNull();
	}
	[[nodiscard]] QImage result() const {
		return _result;
	}

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	QImage _shot;
	QImage _result;
	QPointF _start;
	QPointF _current;
	bool _dragging = false;

};

AreaSelector::AreaSelector(
	QWidget *parent,
	const QRect &screenGeometry,
	const QImage &shot)
: QDialog(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
, _shot(shot) {
	setModal(true);
	setGeometry(screenGeometry);
	setCursor(Qt::CrossCursor);
	setFocusPolicy(Qt::StrongFocus);
	setStyleSheet(QStringLiteral("QDialog { background: black; }"));
}

void AreaSelector::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.drawImage(rect(), _shot);
	p.fillRect(rect(), QColor(0, 0, 0, 120));

	auto sel = QRectF();
	if (_dragging) {
		sel = Normalized(_start, _current).intersected(QRectF(rect()));
	}
	if (!sel.isEmpty()) {
		p.save();
		p.setClipRect(sel);
		p.drawImage(rect(), _shot);
		p.restore();

		auto pen = QPen(QColor(90, 170, 255));
		pen.setWidth(2);
		p.setPen(pen);
		p.setBrush(Qt::NoBrush);
		p.drawRect(sel);
	} else if (!_dragging) {
		auto font = p.font();
		font.setPixelSize(22);
		p.setFont(font);
		p.setPen(Qt::white);
		p.drawText(
			rect(),
			Qt::AlignCenter,
			QStringLiteral("Drag to select an area - Esc to cancel"));
	}
}

void AreaSelector::mousePressEvent(QMouseEvent *e) {
	if (e->button() == Qt::RightButton) {
		reject();
		return;
	}
	if (e->button() != Qt::LeftButton) {
		return;
	}
	_dragging = true;
	_start = e->position();
	_current = _start;
	update();
}

void AreaSelector::mouseMoveEvent(QMouseEvent *e) {
	if (!_dragging) {
		return;
	}
	_current = e->position();
	update();
}

void AreaSelector::mouseReleaseEvent(QMouseEvent *e) {
	if (!_dragging || e->button() != Qt::LeftButton) {
		return;
	}
	_dragging = false;
	_current = e->position();

	const auto sel = Normalized(_start, _current).intersected(QRectF(rect()));
	if (sel.width() < kMinSelection || sel.height() < kMinSelection) {
		update();
		return;
	}
	const auto scaleX = qreal(_shot.width()) / width();
	const auto scaleY = qreal(_shot.height()) / height();
	const auto dev = QRect(
		qRound(sel.x() * scaleX),
		qRound(sel.y() * scaleY),
		qRound(sel.width() * scaleX),
		qRound(sel.height() * scaleY));
	_result = _shot.copy(dev);
	accept();
}

void AreaSelector::keyPressEvent(QKeyEvent *e) {
	if (e->key() == Qt::Key_Escape) {
		reject();
		return;
	}
	QDialog::keyPressEvent(e);
}

class EditorCanvas final : public QWidget {
public:
	EditorCanvas(QWidget *parent, const QImage &image, qreal scale);

	[[nodiscard]] QImage image() const {
		return _image;
	}
	void setTool(Tool tool) {
		_tool = tool;
	}
	void setColor(const QColor &color) {
		_color = color;
	}
	void undo();

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;

private:
	void addText(const QPointF &pos);
	void commit();
	void pushUndo();

	QImage _image;
	std::vector<QImage> _undo;
	QPainterPath _path;
	QPointF _start;
	QPointF _current;
	QColor _color = DefaultColor();
	qreal _scale = 1.;
	int _width = 4;
	Tool _tool = Tool::Pen;
	bool _dragging = false;

};

EditorCanvas::EditorCanvas(
	QWidget *parent,
	const QImage &image,
	qreal scale)
: QWidget(parent)
, _image(image.convertToFormat(QImage::Format_ARGB32_Premultiplied))
, _scale(scale)
, _width(std::max(2, image.width() / 300)) {
	setFixedSize(
		qCeil(image.width() * scale),
		qCeil(image.height() * scale));
	setCursor(Qt::CrossCursor);
	setFocusPolicy(Qt::StrongFocus);
}

void EditorCanvas::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.scale(_scale, _scale);
	p.drawImage(0, 0, _image);

	if (!_dragging) {
		return;
	}
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QPen(
		_color,
		_width,
		Qt::SolidLine,
		Qt::RoundCap,
		Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);
	if (_tool == Tool::Pen) {
		p.drawPath(_path);
	} else if (_tool == Tool::Rect) {
		p.drawRect(Normalized(_start, _current));
	} else if (_tool == Tool::Ellipse) {
		p.drawEllipse(Normalized(_start, _current));
	}
}

void EditorCanvas::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto pos = e->position() / _scale;
	if (_tool == Tool::Text) {
		addText(pos);
		return;
	}
	_dragging = true;
	_start = _current = pos;
	if (_tool == Tool::Pen) {
		_path = QPainterPath(_start);
	}
	update();
}

void EditorCanvas::mouseMoveEvent(QMouseEvent *e) {
	if (!_dragging) {
		return;
	}
	_current = e->position() / _scale;
	if (_tool == Tool::Pen) {
		_path.lineTo(_current);
	}
	update();
}

void EditorCanvas::mouseReleaseEvent(QMouseEvent *e) {
	if (!_dragging || e->button() != Qt::LeftButton) {
		return;
	}
	_dragging = false;
	_current = e->position() / _scale;
	if (_tool == Tool::Pen) {
		_path.lineTo(_current);
	}
	commit();
}

void EditorCanvas::addText(const QPointF &pos) {
	auto ok = false;
	const auto text = QInputDialog::getText(
		this,
		QStringLiteral("Add text"),
		QStringLiteral("Text:"),
		QLineEdit::Normal,
		QString(),
		&ok);
	if (!ok || text.isEmpty()) {
		return;
	}
	pushUndo();
	auto p = QPainter(&_image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(_color);
	auto font = p.font();
	font.setPixelSize(std::max(16, _image.height() / 28));
	font.setBold(true);
	p.setFont(font);
	p.drawText(pos, text);
	update();
}

void EditorCanvas::commit() {
	pushUndo();
	auto p = QPainter(&_image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QPen(
		_color,
		_width,
		Qt::SolidLine,
		Qt::RoundCap,
		Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);
	switch (_tool) {
	case Tool::Pen: p.drawPath(_path); break;
	case Tool::Rect: p.drawRect(Normalized(_start, _current)); break;
	case Tool::Ellipse: p.drawEllipse(Normalized(_start, _current)); break;
	case Tool::Text: break;
	}
	_path = QPainterPath();
	update();
}

void EditorCanvas::pushUndo() {
	if (_undo.size() >= kUndoLimit) {
		_undo.erase(_undo.begin());
	}
	_undo.push_back(_image);
}

void EditorCanvas::undo() {
	if (_undo.empty()) {
		return;
	}
	_image = _undo.back();
	_undo.pop_back();
	update();
}

class EditorDialog final : public QDialog {
public:
	EditorDialog(QWidget *parent, const QImage &image);

	[[nodiscard]] QImage result() const {
		return _canvas->image();
	}

private:
	EditorCanvas *_canvas = nullptr;

};

EditorDialog::EditorDialog(QWidget *parent, const QImage &image)
: QDialog(parent) {
	setWindowTitle(QStringLiteral("Screenshot"));
	setWindowFlags(windowFlags() | Qt::WindowStaysOnTopHint);

	const auto screen = QGuiApplication::screenAt(QCursor::pos());
	const auto avail = screen
		? screen->availableGeometry().size()
		: QSize(1280, 800);
	const auto maxW = std::max(320, int(avail.width() * 0.85));
	const auto maxH = std::max(240, int(avail.height() * 0.72));
	const auto scale = std::min(
		1.,
		std::min(
			qreal(maxW) / image.width(),
			qreal(maxH) / image.height()));

	auto layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);

	_canvas = new EditorCanvas(this, image, scale);
	layout->addWidget(_canvas, 0, Qt::AlignCenter);

	auto bar = new QWidget(this);
	auto barLayout = new QHBoxLayout(bar);
	barLayout->setContentsMargins(8, 6, 8, 6);
	barLayout->setSpacing(6);

	const auto tools = new QButtonGroup(this);
	tools->setExclusive(true);
	auto addTool = [&](const QString &text, Tool tool) {
		const auto b = new QPushButton(text, bar);
		b->setCheckable(true);
		b->setFocusPolicy(Qt::NoFocus);
		b->setCursor(Qt::PointingHandCursor);
		tools->addButton(b);
		barLayout->addWidget(b);
		QObject::connect(b, &QPushButton::clicked, this, [=] {
			_canvas->setTool(tool);
		});
		return b;
	};
	const auto pen = addTool(QStringLiteral("Pen"), Tool::Pen);
	addTool(QStringLiteral("Rect"), Tool::Rect);
	addTool(QStringLiteral("Circle"), Tool::Ellipse);
	addTool(QStringLiteral("Text"), Tool::Text);
	pen->setChecked(true);

	const auto colors = {
		QColor(255, 59, 48),
		QColor(255, 204, 0),
		QColor(52, 199, 89),
		QColor(10, 132, 255),
		QColor(255, 255, 255),
		QColor(0, 0, 0),
	};
	const auto colorGroup = new QButtonGroup(this);
	colorGroup->setExclusive(true);
	for (const auto &color : colors) {
		const auto b = new QPushButton(bar);
		b->setCheckable(true);
		b->setFixedSize(24, 24);
		b->setFocusPolicy(Qt::NoFocus);
		b->setCursor(Qt::PointingHandCursor);
		b->setStyleSheet(QStringLiteral(
			"QPushButton { background: %1; border: 2px solid #555;"
			" border-radius: 12px; padding: 0px; min-width: 20px;"
			" max-width: 24px; min-height: 20px; max-height: 24px; }"
			"QPushButton:checked { border: 2px solid #ffffff; }")
			.arg(color.name()));
		colorGroup->addButton(b);
		barLayout->addWidget(b);
		QObject::connect(b, &QPushButton::clicked, this, [=] {
			_canvas->setColor(color);
		});
	}
	if (const auto first = colorGroup->buttons().isEmpty()
		? nullptr
		: colorGroup->buttons().first()) {
		first->setChecked(true);
	}

	barLayout->addStretch();

	const auto undoButton = new QPushButton(QStringLiteral("Undo"), bar);
	undoButton->setFocusPolicy(Qt::NoFocus);
	barLayout->addWidget(undoButton);
	QObject::connect(undoButton, &QPushButton::clicked, this, [=] {
		_canvas->undo();
	});

	const auto cancelButton = new QPushButton(QStringLiteral("Cancel"), bar);
	cancelButton->setFocusPolicy(Qt::NoFocus);
	barLayout->addWidget(cancelButton);
	QObject::connect(
		cancelButton,
		&QPushButton::clicked,
		this,
		&QDialog::reject);

	const auto sendButton = new QPushButton(QStringLiteral("Send"), bar);
	sendButton->setFocusPolicy(Qt::NoFocus);
	sendButton->setDefault(true);
	barLayout->addWidget(sendButton);
	QObject::connect(sendButton, &QPushButton::clicked, this, &QDialog::accept);

	layout->addWidget(bar);

	setStyleSheet(QStringLiteral(
		"QDialog { background-color: #1c1c1e; }"
		"QPushButton { color: #f0f0f0; background-color: #3a3a3c;"
		" border: 1px solid #48484a; padding: 5px 12px; border-radius: 6px;"
		" font-size: 13px; }"
		"QPushButton:hover { background-color: #48484a; }"
		"QPushButton:checked { background-color: #2f6fed;"
		" border-color: #5b8def; }"));

	adjustSize();
	if (screen) {
		const auto g = screen->availableGeometry();
		move(
			g.center().x() - width() / 2,
			g.center().y() - height() / 2);
	}
}

} // namespace

bool SelectArea(
		QWidget *parent,
		const QRect &screenGeometry,
		const QImage &screenShot,
		QImage *result) {
	if (screenShot.isNull() || !result) {
		return false;
	}
	auto selector = AreaSelector(parent, screenGeometry, screenShot);
	selector.raise();
	selector.activateWindow();
	if (selector.exec() != QDialog::Accepted || !selector.hasResult()) {
		return false;
	}
	*result = selector.result();
	return true;
}

bool Edit(QWidget *parent, QImage image, QImage *result) {
	if (image.isNull() || !result) {
		return false;
	}
	auto dialog = EditorDialog(parent, image);
	if (dialog.exec() != QDialog::Accepted) {
		return false;
	}
	*result = dialog.result();
	return true;
}

} // namespace HistoryScreenshot
