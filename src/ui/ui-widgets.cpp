/*
 * RabbitFX v4 - Modern Dark Studio UI Widgets & Live Screen Eyedropper
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "ui-widgets.hpp"

#include "i18n.hpp"

#include <QColorDialog>
#include <QCursor>
#include <QEnterEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QWheelEvent>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>

namespace ovfx {

QColor to_qcolor(const Color3 &c)
{
	return QColor::fromRgbF(std::clamp(c.r, 0.0f, 1.0f), std::clamp(c.g, 0.0f, 1.0f),
				std::clamp(c.b, 0.0f, 1.0f));
}

Color3 from_qcolor(const QColor &c)
{
	return {static_cast<float>(c.redF()), static_cast<float>(c.greenF()), static_cast<float>(c.blueF())};
}

// =============================================================================
// PillToggleSwitch
// =============================================================================

PillToggleSwitch::PillToggleSwitch(QWidget *parent) : QAbstractButton(parent)
{
	setCheckable(true);
	setFixedSize(38, 20);
	setCursor(Qt::PointingHandCursor);
}

void PillToggleSwitch::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);

	const QRectF r = rect().adjusted(1, 1, -1, -1);
	const qreal rad = r.height() * 0.5;

	if (isChecked()) {
		QLinearGradient grad(r.topLeft(), r.topRight());
		grad.setColorAt(0.0, QColor("#5B7CFA"));
		grad.setColorAt(1.0, QColor("#38BDF8"));
		p.setPen(Qt::NoPen);
		p.setBrush(grad);
	} else {
		p.setPen(QPen(QColor("#333B4F"), 1.0));
		p.setBrush(QColor("#202533"));
	}
	p.drawRoundedRect(r, rad, rad);

	const qreal knob_d = r.height() - 4.0;
	const qreal knob_x = isChecked() ? (r.right() - knob_d - 2.0) : (r.left() + 2.0);
	const QRectF knob(knob_x, r.top() + 2.0, knob_d, knob_d);
	p.setPen(Qt::NoPen);
	p.setBrush(isChecked() ? QColor("#FFFFFF") : QColor("#94A3B8"));
	p.drawEllipse(knob);
}

// =============================================================================
// InfoCircleButton (100% perfect anti-aliased circle + geometric vector "i")
// =============================================================================

InfoCircleButton::InfoCircleButton(int diameter, QWidget *parent) : QAbstractButton(parent), diameter_(diameter)
{
	setCheckable(true);
	setFixedSize(diameter_, diameter_);
	setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	setCursor(Qt::PointingHandCursor);
	setFocusPolicy(Qt::NoFocus);
	setAttribute(Qt::WA_Hover, true);
}

void InfoCircleButton::enterEvent(QEnterEvent *event)
{
	hovered_ = true;
	update();
	QAbstractButton::enterEvent(event);
}

void InfoCircleButton::leaveEvent(QEvent *event)
{
	hovered_ = false;
	update();
	QAbstractButton::leaveEvent(event);
}

void InfoCircleButton::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);

	const qreal d = static_cast<qreal>(std::min(width(), height()));
	const qreal cx = width() * 0.5;
	const qreal cy = height() * 0.5;
	const qreal stroke_w = (d >= 16.0) ? 1.25 : 1.15;
	const qreal r = d * 0.5 - stroke_w * 0.5 - 0.4;

	QColor ring_col(0x64, 0x74, 0x8B);
	QColor fill_col(0, 0, 0, 0);
	QColor glyph_col(0x94, 0xA3, 0xB8);

	if (isChecked()) {
		ring_col = QColor(0x38, 0xBD, 0xF8);
		fill_col = QColor(56, 189, 248, 52);
		glyph_col = QColor(0xE0, 0xF2, 0xFE);
	} else if (hovered_) {
		ring_col = QColor(0x38, 0xBD, 0xF8);
		fill_col = QColor(56, 189, 248, 28);
		glyph_col = QColor(0xF1, 0xF5, 0xF9);
	}

	// Exact circular ring
	p.setPen(QPen(ring_col, stroke_w));
	p.setBrush(fill_col);
	p.drawEllipse(QPointF(cx, cy), r, r);

	// Clean geometric vector "i" (centered dot + rounded vertical stem)
	const qreal dot_r = std::max(0.85, r * 0.145);
	const qreal dot_y = cy - r * 0.44;
	p.setPen(Qt::NoPen);
	p.setBrush(glyph_col);
	p.drawEllipse(QPointF(cx, dot_y), dot_r, dot_r);

	QPen stem_pen(glyph_col, std::max(1.30, r * 0.22), Qt::SolidLine, Qt::RoundCap);
	p.setPen(stem_pen);
	p.drawLine(QPointF(cx, cy - r * 0.04), QPointF(cx, cy + r * 0.47));
}

// =============================================================================
// SegmentedNavBar
// =============================================================================

SegmentedNavBar::SegmentedNavBar(const QStringList &labels, QWidget *parent) : QFrame(parent)
{
	setObjectName("ovfxSegBar");
	setStyleSheet(
		"QFrame#ovfxSegBar { background: #141720; border: 1px solid #252B3B; border-radius: 9px; padding: 2px; }");
	auto *lay = new QHBoxLayout(this);
	lay->setContentsMargins(3, 3, 3, 3);
	lay->setSpacing(3);

	for (int i = 0; i < labels.size(); ++i) {
		auto *btn = new QPushButton(labels[i]);
		btn->setCursor(Qt::PointingHandCursor);
		btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		btn->setMinimumWidth(0);
		btn->setFixedHeight(28);
		lay->addWidget(btn, 1);
		buttons_.push_back(btn);

		connect(btn, &QPushButton::clicked, this, [this, i]() { setCurrentIndex(i); });
	}
	updateStyles();
}

void SegmentedNavBar::setCurrentIndex(int index)
{
	if (index < 0 || index >= static_cast<int>(buttons_.size()))
		return;
	if (current_index_ == index)
		return;
	current_index_ = index;
	updateStyles();
	emit currentChanged(index);
}

void SegmentedNavBar::updateStyles()
{
	for (int i = 0; i < static_cast<int>(buttons_.size()); ++i) {
		if (i == current_index_) {
			buttons_[i]->setStyleSheet(
				"QPushButton { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #5B7CFA, stop:1 #38BDF8); "
				"color: #FFFFFF; font-weight: bold; font-size: 12px; border: none; border-radius: 6px; padding: 0 4px; }");
		} else {
			buttons_[i]->setStyleSheet(
				"QPushButton { background: transparent; color: #94A3B8; font-size: 12px; border: none; border-radius: 6px; padding: 0 4px; }"
				"QPushButton:hover { background: #1E2332; color: #E2E8F0; }");
		}
	}
}

// =============================================================================
// StudioCard (Minimal icon+short title header; 1-line plain-Chinese hint expands on "?" click)
// =============================================================================

StudioCard::StudioCard(const QString &title, const QString &help_hint, QWidget *parent) : QFrame(parent)
{
	setObjectName("ovfxStudioCard");
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	setStyleSheet(
		"QFrame#ovfxStudioCard { background: #171B24; border: 1px solid #252B3B; border-radius: 10px; }");

	body_layout_ = new QVBoxLayout(this);
	body_layout_->setContentsMargins(10, 9, 10, 10);
	body_layout_->setSpacing(7);

	QLabel *hint_lbl = nullptr;
	if (!help_hint.isEmpty()) {
		hint_lbl = new QLabel(help_hint);
		hint_lbl->setWordWrap(true);
		hint_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		hint_lbl->setStyleSheet(
			"QLabel { color: #94A3B8; font-size: 11px; background: rgba(56, 189, 248, 0.08); "
			"border-left: 2px solid #38BDF8; border-radius: 4px; padding: 4px 7px; }");
		hint_lbl->setVisible(false);
	}

	if (!title.isEmpty()) {
		auto *hdr = new QHBoxLayout();
		hdr->setContentsMargins(0, 0, 0, 0);
		hdr->setSpacing(5);
		auto *dot = new QFrame();
		dot->setFixedSize(4, 14);
		dot->setStyleSheet(
			"background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #80DFE3, stop:1 #5B7CFA); border-radius: 2px;");
		auto *t_lbl = new QLabel(title);
		t_lbl->setStyleSheet("color: #F1F5F9; font-weight: 600; font-size: 12.5px; background: transparent;");
		t_lbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
		hdr->addWidget(dot);
		hdr->addWidget(t_lbl);

		if (hint_lbl) {
			auto *help_btn = new InfoCircleButton(16);
			help_btn->setToolTip(LQ("点一下展开/收起使用说明", "Click to expand/collapse guide"));
			connect(help_btn, &QAbstractButton::toggled, hint_lbl, &QLabel::setVisible);
			hdr->addWidget(help_btn, 0, Qt::AlignVCenter);
		}
		hdr->addStretch(1);
		body_layout_->addLayout(hdr);
	}
	if (hint_lbl) {
		body_layout_->addWidget(hint_lbl);
	}
}

// =============================================================================
// CollapsibleCard (Compact header; reveals 1-line plain-Chinese usage hint when expanded)
// =============================================================================

CollapsibleCard::CollapsibleCard(const QString &title, bool expanded, const QString &help_hint, QWidget *parent)
	: QFrame(parent), title_(title), expanded_(expanded)
{
	setObjectName("ovfxCollapseCard");
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	setStyleSheet(
		"QFrame#ovfxCollapseCard { background: #171B24; border: 1px solid #252B3B; border-radius: 10px; }");

	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->setSpacing(0);

	header_btn_ = new QPushButton();
	header_btn_->setCursor(Qt::PointingHandCursor);
	header_btn_->setFixedHeight(34);
	header_btn_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	header_btn_->setStyleSheet(
		"QPushButton { background: transparent; color: #F1F5F9; font-weight: 600; font-size: 12.5px; "
		"border: none; text-align: left; padding: 0 12px; }"
		"QPushButton:hover { background: rgba(99, 102, 241, 0.08); border-radius: 9px; }");

	body_widget_ = new QWidget();
	body_widget_->setStyleSheet("background: transparent;");
	body_layout_ = new QVBoxLayout(body_widget_);
	body_layout_->setContentsMargins(10, 2, 10, 10);
	body_layout_->setSpacing(7);

	if (!help_hint.isEmpty()) {
		auto *hint_lbl = new QLabel(help_hint);
		hint_lbl->setWordWrap(true);
		hint_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		hint_lbl->setStyleSheet(
			"QLabel { color: #94A3B8; font-size: 11px; background: rgba(56, 189, 248, 0.07); "
			"border-left: 2px solid #38BDF8; border-radius: 4px; padding: 4px 7px; }");
		body_layout_->addWidget(hint_lbl);
	}

	outer->addWidget(header_btn_);
	outer->addWidget(body_widget_);

	connect(header_btn_, &QPushButton::clicked, this, [this]() { setExpanded(!expanded_); });
	setExpanded(expanded);
}

void CollapsibleCard::setExpanded(bool expanded)
{
	expanded_ = expanded;
	header_btn_->setText((expanded_ ? "▾  " : "▸  ") + title_);
	body_widget_->setVisible(expanded_);
}

// =============================================================================
// ScreenEyedropperOverlay (Live DPI-Exact Desktop Magnifier Eyedropper)
// =============================================================================

ScreenEyedropperOverlay::ScreenEyedropperOverlay(QWidget *parent) : QWidget(parent)
{
	setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
	setAttribute(Qt::WA_DeleteOnClose, true);
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(true);
	setCursor(Qt::CrossCursor);

	captureDesktopSnapshot();

	// Cover full virtual desktop across all monitors in Qt logical coordinates
	QRect vgeo;
	for (QScreen *s : QGuiApplication::screens()) {
		vgeo = vgeo.united(s->geometry());
	}
	setGeometry(vgeo);
}

void ScreenEyedropperOverlay::captureDesktopSnapshot()
{
#ifdef _WIN32
	virt_x_ = GetSystemMetrics(SM_XVIRTUALSCREEN);
	virt_y_ = GetSystemMetrics(SM_YVIRTUALSCREEN);
	virt_w_ = GetSystemMetrics(SM_CXVIRTUALSCREEN);
	virt_h_ = GetSystemMetrics(SM_CYVIRTUALSCREEN);
	if (virt_w_ <= 0 || virt_h_ <= 0)
		return;

	HDC hScreen = GetDC(nullptr);
	HDC hMem = CreateCompatibleDC(hScreen);

	BITMAPINFO bmi = {};
	bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bmi.bmiHeader.biWidth = virt_w_;
	bmi.bmiHeader.biHeight = -virt_h_; // top-down DIB
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biBitCount = 32;
	bmi.bmiHeader.biCompression = BI_RGB;

	void *bits = nullptr;
	HBITMAP hBmp = CreateDIBSection(hScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
	if (hBmp && bits) {
		HGDIOBJ old = SelectObject(hMem, hBmp);
		BitBlt(hMem, 0, 0, virt_w_, virt_h_, hScreen, virt_x_, virt_y_, SRCCOPY | CAPTUREBLT);
		SelectObject(hMem, old);

		desktop_img_ = QImage(static_cast<const uchar *>(bits), virt_w_, virt_h_, virt_w_ * 4,
				      QImage::Format_RGB32)
				       .copy();
		DeleteObject(hBmp);
	}
	DeleteDC(hMem);
	ReleaseDC(nullptr, hScreen);
#endif
}

QColor ScreenEyedropperOverlay::sampleAtPhysical(int px, int py) const
{
	int ix = std::clamp(px - virt_x_, 0, std::max(0, desktop_img_.width() - 1));
	int iy = std::clamp(py - virt_y_, 0, std::max(0, desktop_img_.height() - 1));
	if (desktop_img_.isNull())
		return QColor(255, 255, 255);
	return desktop_img_.pixelColor(ix, iy);
}

void ScreenEyedropperOverlay::updateHoverFromCursor()
{
#ifdef _WIN32
	POINT pt{};
	if (GetCursorPos(&pt)) {
		cur_phys_x_ = pt.x;
		cur_phys_y_ = pt.y;
		cur_color_ = sampleAtPhysical(pt.x, pt.y);
	}
#endif
	cur_local_pos_ = mapFromGlobal(QCursor::pos());
	has_cursor_ = true;
	emit colorHovered(from_qcolor(cur_color_));
	update();
}

void ScreenEyedropperOverlay::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	// Draw crisp frozen desktop snapshot underneath so live loupe has zero flicker & zero alpha bias
	if (!desktop_img_.isNull()) {
		p.drawImage(rect(), desktop_img_);
	}

	if (!has_cursor_)
		return;

	p.setRenderHint(QPainter::Antialiasing, true);

	// Top-center floating instruction pill on the active cursor monitor
	QString tip = LQ("移动鼠标瞄准 OBS 画面取色  |  左键确认  |  右键 / Esc 取消",
			 "Aim cursor over OBS preview to pick  |  Left-click Confirm  |  Right-click / Esc Cancel");
	QFont tip_f = font();
	tip_f.setPointSize(10);
	tip_f.setBold(true);
	p.setFont(tip_f);
	QRect scr_rect = rect();
	if (QScreen *active_scr = QGuiApplication::screenAt(QCursor::pos())) {
		scr_rect = QRect(mapFromGlobal(active_scr->geometry().topLeft()), active_scr->geometry().size());
	}
	int tip_w = std::min(440, std::max(260, scr_rect.width() - 32));
	QRect tip_box(scr_rect.center().x() - tip_w / 2, scr_rect.top() + 24, tip_w, 34);
	p.setPen(QPen(QColor("#38BDF8"), 1.2));
	p.setBrush(QColor(16, 18, 24, 228));
	p.drawRoundedRect(tip_box, 17, 17);
	p.setPen(QColor("#F8FAFC"));
	p.drawText(tip_box, Qt::AlignCenter, tip);

	// Magnifier loupe positioned cleanly offset from cursor (flips near screen edges)
	const int loupe_size = 132;
	int lx = cur_local_pos_.x() + 26;
	int ly = cur_local_pos_.y() + 26;
	if (lx + loupe_size + 12 > width())
		lx = cur_local_pos_.x() - loupe_size - 26;
	if (ly + loupe_size + 42 > height())
		ly = cur_local_pos_.y() - loupe_size - 52;

	QRect loupe_rect(lx, ly, loupe_size, loupe_size);

	// Circular pixel zoom grid (11x11 physical pixels magnified 12x)
	QPainterPath clip;
	clip.addEllipse(loupe_rect);
	p.save();
	p.setClipPath(clip);
	const int grid = 11;
	const int half = grid / 2;
	const qreal cell = static_cast<qreal>(loupe_size) / grid;
	for (int dy = -half; dy <= half; ++dy) {
		for (int dx = -half; dx <= half; ++dx) {
			QColor c = sampleAtPhysical(cur_phys_x_ + dx, cur_phys_y_ + dy);
			QRectF cr(lx + (dx + half) * cell, ly + (dy + half) * cell, cell + 0.5, cell + 0.5);
			p.fillRect(cr, c);
		}
	}
	// Subtle pixel grid + crisp center target square
	p.setPen(QPen(QColor(255, 255, 255, 45), 0.7));
	for (int i = 1; i < grid; ++i) {
		p.drawLine(QPointF(lx + i * cell, ly), QPointF(lx + i * cell, ly + loupe_size));
		p.drawLine(QPointF(lx, ly + i * cell), QPointF(lx + loupe_size, ly + i * cell));
	}
	QRectF center_cell(lx + half * cell, ly + half * cell, cell, cell);
	p.setPen(QPen(Qt::white, 2.0));
	p.setBrush(Qt::NoBrush);
	p.drawRect(center_cell);
	p.restore();

	// Outer glowing ring tinted by currently sampled color
	p.setPen(QPen(cur_color_, 5.0));
	p.setBrush(Qt::NoBrush);
	p.drawEllipse(loupe_rect.adjusted(-2, -2, 2, 2));
	p.setPen(QPen(QColor("#0F172A"), 1.5));
	p.drawEllipse(loupe_rect.adjusted(-5, -5, 5, 5));

	// Hex readout pill below loupe
	QRect hex_rect(lx + 10, ly + loupe_size + 8, loupe_size - 20, 26);
	p.setPen(QPen(QColor("#334155"), 1.0));
	p.setBrush(QColor(16, 18, 24, 235));
	p.drawRoundedRect(hex_rect, 8, 8);
	p.setPen(Qt::NoPen);
	p.setBrush(cur_color_);
	p.drawEllipse(QRect(hex_rect.left() + 8, hex_rect.top() + 6, 14, 14));
	p.setPen(QColor("#F8FAFC"));
	QFont hf = font();
	hf.setPointSize(9);
	hf.setBold(true);
	p.setFont(hf);
	p.drawText(hex_rect.adjusted(26, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, cur_color_.name().toUpper());
}

void ScreenEyedropperOverlay::mouseMoveEvent(QMouseEvent *event)
{
	updateHoverFromCursor();
	event->accept();
}

void ScreenEyedropperOverlay::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		updateHoverFromCursor();
		emit colorPicked(from_qcolor(cur_color_));
		close();
	} else {
		emit cancelled();
		close();
	}
	event->accept();
}

void ScreenEyedropperOverlay::keyPressEvent(QKeyEvent *event)
{
	if (event->key() == Qt::Key_Escape) {
		emit cancelled();
		close();
		event->accept();
		return;
	}
	QWidget::keyPressEvent(event);
}

void ScreenEyedropperOverlay::pickColor(QWidget *, const Color3 &initial_color,
					std::function<void(const Color3 &)> on_hover,
					std::function<void(const Color3 &)> on_pick, std::function<void()> on_cancel)
{
	auto *overlay = new ScreenEyedropperOverlay(nullptr);
	connect(overlay, &ScreenEyedropperOverlay::colorHovered, overlay, [on_hover](const Color3 &c) {
		if (on_hover)
			on_hover(c);
	});
	connect(overlay, &ScreenEyedropperOverlay::colorPicked, overlay, [on_pick](const Color3 &c) {
		if (on_pick)
			on_pick(c);
	});
	connect(overlay, &ScreenEyedropperOverlay::cancelled, overlay, [initial_color, on_hover, on_cancel]() {
		if (on_hover)
			on_hover(initial_color);
		if (on_cancel)
			on_cancel();
	});

	overlay->show();
	overlay->raise();
	overlay->activateWindow();
	overlay->setFocus();
	overlay->updateHoverFromCursor();
}

// =============================================================================
// ColorControlWidget ([Swatch #HEX] + [吸色])
// =============================================================================

ColorControlWidget::ColorControlWidget(const QString &title, QWidget *parent) : QWidget(parent), title_(title)
{
	auto *lay = new QHBoxLayout(this);
	lay->setContentsMargins(0, 0, 0, 0);
	lay->setSpacing(5);

	swatch_btn_ = new QPushButton();
	swatch_btn_->setFixedHeight(24);
	swatch_btn_->setMinimumWidth(56);
	swatch_btn_->setMaximumWidth(74);
	swatch_btn_->setCursor(Qt::PointingHandCursor);
	swatch_btn_->setToolTip(LQ("点击打开调色盘精细选色", "Click to open color picker"));

	dropper_btn_ = new QPushButton(LQ("吸色", "Pick"));
	dropper_btn_->setFixedHeight(24);
	dropper_btn_->setFixedWidth(is_en() ? 42 : 38);
	dropper_btn_->setCursor(Qt::PointingHandCursor);
	dropper_btn_->setToolTip(LQ("直接从 OBS 画面/屏幕任意位置吸取颜色（带 11×11 放大镜实时预览）",
				    "Sample any pixel on screen with an 11x11 live magnifier loupe"));
	dropper_btn_->setStyleSheet(
		"QPushButton { background: #1F2636; color: #7DD3FC; font-size: 11px; font-weight: bold; "
		"border: 1px solid #2E3950; border-radius: 5px; padding: 0 4px; }"
		"QPushButton:hover { background: #26324A; border-color: #38BDF8; color: #FFFFFF; }");

	lay->addWidget(swatch_btn_);
	lay->addWidget(dropper_btn_);

	updateSwatchStyle();

	connect(swatch_btn_, &QPushButton::clicked, this, [this]() {
		QColor chosen = QColorDialog::getColor(to_qcolor(color_), this, title_);
		if (chosen.isValid()) {
			color_ = from_qcolor(chosen);
			updateSwatchStyle();
			emit colorChanged(color_);
		}
	});
	connect(dropper_btn_, &QPushButton::clicked, this, &ColorControlWidget::startEyedropper);
}

void ColorControlWidget::setColor(const Color3 &c)
{
	color_ = c;
	updateSwatchStyle();
}

void ColorControlWidget::updateSwatchStyle()
{
	QColor qc = to_qcolor(color_);
	// Pick crisp contrasting label color based on swatch luminance
	double lum = 0.299 * qc.redF() + 0.587 * qc.greenF() + 0.114 * qc.blueF();
	QString txt_col = lum > 0.56 ? "#0F172A" : "#F8FAFC";
	swatch_btn_->setText(qc.name().toUpper());
	swatch_btn_->setStyleSheet(
		QString("QPushButton { background-color: %1; color: %2; font-size: 10px; font-weight: bold; "
			"border: 1px solid rgba(255,255,255,0.22); border-radius: 5px; padding: 0 6px; }"
			"QPushButton:hover { border: 1px solid #FFFFFF; }")
			.arg(qc.name(), txt_col));
}

void ColorControlWidget::startEyedropper()
{
	Color3 before = color_;
	ScreenEyedropperOverlay::pickColor(
		this, before,
		[this](const Color3 &live_c) {
			color_ = live_c;
			updateSwatchStyle();
			emit colorPreviewed(live_c);
		},
		[this](const Color3 &picked) {
			color_ = picked;
			updateSwatchStyle();
			emit colorChanged(picked);
		},
		[this, before]() {
			color_ = before;
			updateSwatchStyle();
		});
}

// =============================================================================
// PresetCardButton (Modern Dual-Color Strip Preset Card)
// =============================================================================

PresetCardButton::PresetCardButton(const QString &id, const QString &name, const QString &pack, const QString &desc,
				   bool is_builtin, const Color3 &light_col, const Color3 &shadow_col, QWidget *parent,
				   int asset_layer_count, bool has_remote_assets)
	: QFrame(parent), id_(id)
{
	setObjectName("ovfxPresetCard");
	setCursor(Qt::PointingHandCursor);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	setToolTip(desc);

	auto *row = new QHBoxLayout(this);
	row->setContentsMargins(8, 7, 8, 7);
	row->setSpacing(8);

	// Dual-color vertical mood swatch strip (Key Light -> Shadow Tint)
	auto *strip = new QFrame();
	strip->setFixedSize(6, 36);
	strip->setStyleSheet(QString("border-radius: 3px; background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
				     "stop:0 %1, stop:1 %2);")
				     .arg(to_qcolor(light_col).name(), to_qcolor(shadow_col).name()));
	row->addWidget(strip);

	auto *col = new QVBoxLayout();
	col->setContentsMargins(0, 0, 0, 0);
	col->setSpacing(2);

	auto *top = new QHBoxLayout();
	top->setSpacing(4);
	auto *name_lbl = new QLabel(name);
	name_lbl->setStyleSheet("color: #F8FAFC; font-weight: bold; font-size: 12px; background: transparent;");
	name_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

	top->addWidget(name_lbl, 1);

	if (asset_layer_count > 0) {
		auto *layer_badge = new QLabel(LQ("%1 %2层", "%1 %2L")
						       .arg(has_remote_assets ? "☁" : "🖼")
						       .arg(asset_layer_count));
		layer_badge->setStyleSheet(
			has_remote_assets
				? "background: rgba(16, 185, 129, 0.22); color: #6EE7B7; font-size: 10px; "
				  "font-weight: bold; padding: 1px 6px; border-radius: 7px;"
				: "background: rgba(245, 158, 11, 0.20); color: #FCD34D; font-size: 10px; "
				  "font-weight: bold; padding: 1px 6px; border-radius: 7px;");
		top->addWidget(layer_badge);
	}

	auto *badge = new QLabel(is_builtin ? LQ("免费", "Free") : pack);
	badge->setStyleSheet(is_builtin
				     ? "background: rgba(56, 189, 248, 0.16); color: #7DD3FC; font-size: 10px; "
				       "padding: 1px 6px; border-radius: 7px;"
				     : "background: rgba(168, 85, 247, 0.22); color: #D8B4FE; font-size: 10px; "
				       "padding: 1px 6px; border-radius: 7px;");
	top->addWidget(badge);

	auto *desc_lbl = new QLabel(desc);
	desc_lbl->setWordWrap(true);
	desc_lbl->setMaximumHeight(34);
	desc_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	desc_lbl->setStyleSheet("color: #8B95AB; font-size: 10.5px; background: transparent;");

	col->addLayout(top);
	col->addWidget(desc_lbl);
	row->addLayout(col, 1);

	refreshStyle();
}

void PresetCardButton::setSelected(bool selected)
{
	selected_ = selected;
	refreshStyle();
}

void PresetCardButton::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		emit clicked(id_);
		event->accept();
		return;
	}
	QFrame::mousePressEvent(event);
}

void PresetCardButton::enterEvent(QEnterEvent *event)
{
	hovered_ = true;
	refreshStyle();
	QFrame::enterEvent(event);
}

void PresetCardButton::leaveEvent(QEvent *event)
{
	hovered_ = false;
	refreshStyle();
	QFrame::leaveEvent(event);
}

void PresetCardButton::refreshStyle()
{
	if (selected_) {
		setStyleSheet(
			"QFrame#ovfxPresetCard { background: rgba(91, 124, 250, 0.16); "
			"border: 1.5px solid #5B7CFA; border-radius: 9px; }");
	} else if (hovered_) {
		setStyleSheet(
			"QFrame#ovfxPresetCard { background: #1E2433; border: 1px solid #3B4763; border-radius: 9px; }");
	} else {
		setStyleSheet(
			"QFrame#ovfxPresetCard { background: #141822; border: 1px solid #242A3B; border-radius: 9px; }");
	}
}

// =============================================================================
// CameraFramingWidget (Interactive 16:9 Cinema Viewfinder with 2.5D Parallax Cues)
// =============================================================================

CameraFramingWidget::CameraFramingWidget(QWidget *parent) : QWidget(parent)
{
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	setFixedHeight(144);
	setCursor(Qt::OpenHandCursor);
	setMouseTracking(true);
	setToolTip(LQ("拖拽移动取景框 · 滚轮放大/缩小镜头 · 双击丝滑回全景",
		      "Drag to pan viewfinder · Scroll wheel to zoom · Double-click to reset to Wide"));
}

void CameraFramingWidget::setCameraState(float pan_x, float pan_y, float zoom, float roll_deg, float parallax)
{
	pan_x_ = std::clamp(pan_x, -0.45f, 0.45f);
	pan_y_ = std::clamp(pan_y, -0.45f, 0.45f);
	zoom_ = std::clamp(zoom, 0.85f, 2.40f);
	roll_deg_ = std::clamp(roll_deg, -15.0f, 15.0f);
	parallax_ = std::clamp(parallax, 0.0f, 1.60f);
	update();
}

QRectF CameraFramingWidget::stageRect() const
{
	const qreal pad = 6.0;
	const qreal avail_w = std::max(40.0, static_cast<qreal>(width()) - pad * 2.0);
	const qreal avail_h = std::max(24.0, static_cast<qreal>(height()) - pad * 2.0);
	const qreal target_aspect = 16.0 / 9.0;
	qreal sw = avail_w;
	qreal sh = sw / target_aspect;
	if (sh > avail_h) {
		sh = avail_h;
		sw = sh * target_aspect;
	}
	const qreal sx = (static_cast<qreal>(width()) - sw) * 0.5;
	const qreal sy = (static_cast<qreal>(height()) - sh) * 0.5;
	return QRectF(sx, sy, sw, sh);
}

void CameraFramingWidget::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);

	// Outer obsidian monitor housing
	QRectF outer = rect().adjusted(1, 1, -1, -1);
	p.setPen(QPen(QColor("#232B3E"), 1.0));
	p.setBrush(QColor("#0B0E15"));
	p.drawRoundedRect(outer, 9, 9);

	const QRectF st = stageRect();
	p.save();
	QPainterPath clip;
	clip.addRoundedRect(st, 6, 6);
	p.setClipPath(clip);

	// Full 16:9 canvas background gradient
	QLinearGradient bg_grad(st.topLeft(), st.bottomRight());
	bg_grad.setColorAt(0.0, QColor("#141926"));
	bg_grad.setColorAt(1.0, QColor("#0E121C"));
	p.fillRect(st, bg_grad);

	// Rule-of-thirds grid on full canvas
	p.setPen(QPen(QColor(148, 163, 184, 24), 1.0, Qt::DotLine));
	for (int i = 1; i <= 2; ++i) {
		qreal gx = st.left() + st.width() * (i / 3.0);
		qreal gy = st.top() + st.height() * (i / 3.0);
		p.drawLine(QPointF(gx, st.top()), QPointF(gx, st.bottom()));
		p.drawLine(QPointF(st.left(), gy), QPointF(st.right(), gy));
	}

	// Subtle VTuber bust reference silhouette in canvas center so framing is immediately intuitive
	{
		const qreal cx = st.center().x();
		const qreal head_r = st.height() * 0.135;
		const qreal head_cy = st.top() + st.height() * 0.37;
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(148, 163, 184, 34));
		p.drawEllipse(QPointF(cx, head_cy), head_r, head_r * 1.06);

		QPainterPath torso;
		const qreal sh_w = st.width() * 0.17;
		const qreal neck_y = head_cy + head_r * 0.92;
		torso.moveTo(cx - sh_w, st.bottom());
		torso.quadTo(cx - sh_w * 0.88, neck_y + st.height() * 0.08, cx - head_r * 0.45, neck_y);
		torso.lineTo(cx + head_r * 0.45, neck_y);
		torso.quadTo(cx + sh_w * 0.88, neck_y + st.height() * 0.08, cx + sh_w, st.bottom());
		torso.closeSubpath();
		p.drawPath(torso);
	}

	// Helper to draw a rotated camera plane box (shows BG / Char / FG 2.5D separation!)
	auto draw_plane_box = [&](float plane_pan_x, float plane_pan_y, float plane_zoom, float plane_roll,
				  const QPen &pen, const QColor &fill, bool draw_brackets) {
		const qreal vw = st.width() / std::max(plane_zoom, 0.5f);
		const qreal vh = st.height() / std::max(plane_zoom, 0.5f);
		const qreal cx = st.left() + st.width() * (0.5 + plane_pan_x);
		const qreal cy = st.top() + st.height() * (0.5 + plane_pan_y);

		p.save();
		p.translate(cx, cy);
		p.rotate(-plane_roll);
		QRectF r(-vw * 0.5, -vh * 0.5, vw, vh);
		p.setPen(pen);
		p.setBrush(fill);
		p.drawRect(r);

		if (draw_brackets) {
			const qreal bl = std::min(11.0, std::min(vw, vh) * 0.22);
			p.setPen(QPen(QColor("#7DD3FC"), 2.0, Qt::SolidLine, Qt::RoundCap));
			// Top-left
			p.drawLine(r.topLeft(), r.topLeft() + QPointF(bl, 0));
			p.drawLine(r.topLeft(), r.topLeft() + QPointF(0, bl));
			// Top-right
			p.drawLine(r.topRight(), r.topRight() + QPointF(-bl, 0));
			p.drawLine(r.topRight(), r.topRight() + QPointF(0, bl));
			// Bottom-left
			p.drawLine(r.bottomLeft(), r.bottomLeft() + QPointF(bl, 0));
			p.drawLine(r.bottomLeft(), r.bottomLeft() + QPointF(0, -bl));
			// Bottom-right
			p.drawLine(r.bottomRight(), r.bottomRight() + QPointF(-bl, 0));
			p.drawLine(r.bottomRight(), r.bottomRight() + QPointF(0, -bl));
			// Center reticle
			p.setPen(QPen(QColor(125, 211, 252, 165), 1.0));
			p.drawLine(QPointF(-5, 0), QPointF(5, 0));
			p.drawLine(QPointF(0, -5), QPointF(0, 5));
		}
		p.restore();
	};

	const bool has_motion = std::abs(pan_x_) > 0.004f || std::abs(pan_y_) > 0.004f ||
				std::abs(zoom_ - 1.0f) > 0.01f || std::abs(roll_deg_) > 0.1f;
	if (parallax_ > 0.05f && has_motion) {
		const float p_norm = std::clamp(parallax_ * 0.72f, 0.0f, 1.0f);
		const float bg_pan_k = std::max(0.18f, 1.0f - 0.42f * parallax_);
		const float fg_pan_k = 1.0f + 0.62f * parallax_;
		const float bg_zoom = std::max(0.6f, 1.0f + (zoom_ - 1.0f) * (1.0f - 0.24f * p_norm));
		const float fg_zoom = std::max(0.6f, 1.0f + (zoom_ - 1.0f) * (1.0f + 0.38f * parallax_));

		// BG parallax frame (indigo dashed)
		draw_plane_box(pan_x_ * bg_pan_k, pan_y_ * bg_pan_k, bg_zoom, roll_deg_ * (1.0f - 0.14f * p_norm),
			       QPen(QColor(129, 140, 248, 115), 1.0, Qt::DashLine), Qt::NoBrush, false);
		// FG parallax frame (pink dashed)
		draw_plane_box(pan_x_ * fg_pan_k, pan_y_ * fg_pan_k, fg_zoom, roll_deg_ * (1.0f + 0.14f * parallax_),
			       QPen(QColor(244, 114, 182, 110), 1.0, Qt::DotLine), Qt::NoBrush, false);
	}

	// Main character camera viewfinder frame (bright cyan)
	draw_plane_box(pan_x_, pan_y_, zoom_, roll_deg_, QPen(QColor("#38BDF8"), 1.5), QColor(56, 189, 248, 24), true);

	// Top-left live HUD pill
	QString hud = QString("%1×").arg(zoom_, 0, 'f', 2);
	if (std::abs(roll_deg_) >= 0.1f) {
		hud += QString("  %1°").arg(roll_deg_, 0, 'f', 1);
	}
	QFont hf = font();
	hf.setPixelSize(10);
	hf.setBold(true);
	p.setFont(hf);
	QFontMetrics fm(hf);
	int hw = fm.horizontalAdvance(hud) + 12;
	QRectF hud_rect(st.left() + 6, st.top() + 5, hw, 17);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(11, 14, 21, 195));
	p.drawRoundedRect(hud_rect, 5, 5);
	p.setPen(QColor("#7DD3FC"));
	p.drawText(hud_rect, Qt::AlignCenter, hud);

	// Bottom-right micro hint
	QString hint = LQ("拖拽平移 · 滚轮缩放 · 双击回全景", "Drag pan · Wheel zoom · Dbl-click reset");
	QFont sf = font();
	sf.setPixelSize(9);
	p.setFont(sf);
	p.setPen(QColor(148, 163, 184, 150));
	p.drawText(st.adjusted(6, 0, -6, -4), Qt::AlignRight | Qt::AlignBottom, hint);

	p.restore();

	// Crisp inner 16:9 bezel
	p.setPen(QPen(QColor("#2D3850"), 1.0));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(st, 6, 6);
}

void CameraFramingWidget::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		dragging_ = true;
		drag_start_pos_ = event->position();
		drag_start_pan_x_ = pan_x_;
		drag_start_pan_y_ = pan_y_;
		setCursor(Qt::ClosedHandCursor);
		event->accept();
		return;
	}
	QWidget::mousePressEvent(event);
}

void CameraFramingWidget::mouseMoveEvent(QMouseEvent *event)
{
	if (dragging_) {
		const QRectF st = stageRect();
		const qreal dx = (event->position().x() - drag_start_pos_.x()) / std::max(st.width(), 1.0);
		const qreal dy = (event->position().y() - drag_start_pos_.y()) / std::max(st.height(), 1.0);
		pan_x_ = std::clamp(drag_start_pan_x_ + static_cast<float>(dx), -0.45f, 0.45f);
		pan_y_ = std::clamp(drag_start_pan_y_ + static_cast<float>(dy), -0.45f, 0.45f);
		update();
		emit framingChanged(pan_x_, pan_y_, zoom_);
		event->accept();
		return;
	}
	QWidget::mouseMoveEvent(event);
}

void CameraFramingWidget::mouseReleaseEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton && dragging_) {
		dragging_ = false;
		setCursor(Qt::OpenHandCursor);
		emit framingFinished();
		event->accept();
		return;
	}
	QWidget::mouseReleaseEvent(event);
}

void CameraFramingWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		dragging_ = false;
		setCursor(Qt::OpenHandCursor);
		emit resetRequested();
		event->accept();
		return;
	}
	QWidget::mouseDoubleClickEvent(event);
}

void CameraFramingWidget::wheelEvent(QWheelEvent *event)
{
	const int delta = event->angleDelta().y();
	if (delta != 0) {
		const float step = (delta > 0) ? 0.08f : -0.08f;
		zoom_ = std::clamp(zoom_ + step, 0.85f, 2.40f);
		update();
		emit framingChanged(pan_x_, pan_y_, zoom_);
		emit framingFinished();
		event->accept();
		return;
	}
	QWidget::wheelEvent(event);
}

// =============================================================================
// CameraShotCardButton
// =============================================================================

CameraShotCardButton::CameraShotCardButton(const QString &id, const QString &name, const QString &meta,
					   int hotkey_slot, QWidget *parent)
	: QFrame(parent), id_(id)
{
	setObjectName("ovfxShotCard");
	setCursor(Qt::PointingHandCursor);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	setMinimumWidth(0);

	auto *lay = new QVBoxLayout(this);
	lay->setContentsMargins(8, 6, 8, 6);
	lay->setSpacing(2);

	auto *top = new QHBoxLayout();
	top->setSpacing(5);

	auto *title_lbl = new QLabel(name);
	title_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	title_lbl->setStyleSheet("color: #F1F5F9; font-size: 11.5px; font-weight: bold; background: transparent;");
	top->addWidget(title_lbl, 1);

	if (hotkey_slot >= 1 && hotkey_slot <= 6) {
		auto *hk = new QLabel(QString("#%1").arg(hotkey_slot));
		hk->setStyleSheet(
			"background: rgba(56, 189, 248, 0.16); color: #7DD3FC; font-size: 9.5px; font-weight: bold; "
			"padding: 1px 5px; border-radius: 6px; font-family: Consolas, monospace;");
		top->addWidget(hk);
	}
	lay->addLayout(top);

	auto *meta_lbl = new QLabel(meta);
	meta_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	meta_lbl->setStyleSheet(
		"color: #8B95AB; font-size: 10px; font-family: Consolas, 'Segoe UI', monospace; background: transparent;");
	lay->addWidget(meta_lbl);

	refreshStyle();
}

void CameraShotCardButton::setSelected(bool selected)
{
	selected_ = selected;
	refreshStyle();
}

void CameraShotCardButton::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		emit clicked(id_);
		event->accept();
		return;
	}
	QFrame::mousePressEvent(event);
}

void CameraShotCardButton::enterEvent(QEnterEvent *event)
{
	hovered_ = true;
	refreshStyle();
	QFrame::enterEvent(event);
}

void CameraShotCardButton::leaveEvent(QEvent *event)
{
	hovered_ = false;
	refreshStyle();
	QFrame::leaveEvent(event);
}

void CameraShotCardButton::refreshStyle()
{
	if (selected_) {
		setStyleSheet(
			"QFrame#ovfxShotCard { background: rgba(56, 189, 248, 0.16); "
			"border: 1.5px solid #38BDF8; border-radius: 8px; }");
	} else if (hovered_) {
		setStyleSheet(
			"QFrame#ovfxShotCard { background: #1E2433; border: 1px solid #3B4763; border-radius: 8px; }");
	} else {
		setStyleSheet(
			"QFrame#ovfxShotCard { background: #141822; border: 1px solid #242A3B; border-radius: 8px; }");
	}
}

// =============================================================================
// BeatMonitorWidget: Live Audio Level Meter + Glowing Beat Group LEDs + BPM HUD
// =============================================================================

BeatMonitorWidget::BeatMonitorWidget(QWidget *parent) : QWidget(parent)
{
	setFixedHeight(46);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void BeatMonitorWidget::setTelemetry(const BeatTelemetry &tel)
{
	const bool changed =
		(tel.enabled != tel_.enabled) || (tel.bound != tel_.bound) || (tel.signal_active != tel_.signal_active) ||
		(tel.beat_in_group != tel_.beat_in_group) || (tel.group_in_cycle != tel_.group_in_cycle) ||
		(tel.group_size != tel_.group_size) || (tel.switch_groups != tel_.switch_groups) ||
		(std::abs(tel.level_01 - tel_.level_01) > 0.008f) ||
		(std::abs(tel.beat_flash - tel_.beat_flash) > 0.015f) ||
		(std::abs(tel.switch_flash - tel_.switch_flash) > 0.015f) || (std::abs(tel.bpm - tel_.bpm) > 0.4f);
	tel_ = tel;
	if (changed)
		update();
}

void BeatMonitorWidget::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);

	const QRectF r = rect().adjusted(0.5, 0.5, -0.5, -0.5);
	const float sw = std::clamp(tel_.switch_flash, 0.0f, 1.0f);
	const float bf = std::clamp(tel_.beat_flash, 0.0f, 1.0f);

	// Obsidian studio panel with live beat-cut rim flash
	QColor border = QColor("#252D40");
	if (tel_.enabled && sw > 0.04f) {
		border = QColor(static_cast<int>(37 + (244 - 37) * sw), static_cast<int>(45 + (114 - 45) * sw),
				static_cast<int>(64 + (182 - 64) * sw));
	} else if (tel_.enabled && bf > 0.05f) {
		border = QColor(static_cast<int>(37 + (56 - 37) * bf), static_cast<int>(45 + (189 - 45) * bf),
				static_cast<int>(64 + (248 - 64) * bf));
	}
	p.setPen(QPen(border, sw > 0.1f ? 1.5 : 1.0));
	p.setBrush(QColor("#0E121C"));
	p.drawRoundedRect(r, 7, 7);

	QFont f = font();
	f.setPixelSize(10);
	f.setBold(true);
	p.setFont(f);

	const float top_y = 14.5f;
	const float pad_x = 9.0f;

	// Left: Beat LEDs (up to 8 dots cleanly; compact pill if >8 beats/group)
	const int gs = std::clamp(tel_.group_size, 1, 16);
	float dots_end_x = pad_x;
	if (gs <= 8) {
		const float dot_r = (gs <= 4) ? 4.3f : 3.3f;
		const float step = (gs <= 4) ? 13.5f : 10.5f;
		for (int i = 0; i < gs; ++i) {
			const float cx = pad_x + dot_r + i * step;
			const int beat_num = i + 1;
			const bool is_cur = tel_.enabled && (tel_.beat_in_group == beat_num);
			const bool is_past = tel_.enabled && (tel_.beat_in_group > beat_num);
			const bool is_downbeat = (i == 0);

			if (is_cur && bf > 0.05f) {
				QColor glow = is_downbeat ? QColor(244, 114, 182, static_cast<int>(135 * bf))
							  : QColor(56, 189, 248, static_cast<int>(135 * bf));
				p.setPen(Qt::NoPen);
				p.setBrush(glow);
				p.drawEllipse(QPointF(cx, top_y), dot_r + 3.2f * bf, dot_r + 3.2f * bf);
			}

			QColor fill = QColor("#1D2436");
			if (is_cur) {
				fill = is_downbeat ? QColor("#F472B6") : QColor("#38BDF8");
			} else if (is_past) {
				fill = is_downbeat ? QColor(244, 114, 182, 110) : QColor(56, 189, 248, 105);
			}
			p.setPen(QPen(QColor("#2E3A54"), 0.8));
			p.setBrush(fill);
			p.drawEllipse(QPointF(cx, top_y), dot_r, dot_r);
			dots_end_x = cx + dot_r + 6.0f;
		}
	} else {
		QString beat_txt = QString("%1/%2").arg(tel_.beat_in_group).arg(gs);
		p.setPen(tel_.enabled ? QColor("#7DD3FC") : QColor("#64748B"));
		QRectF br(pad_x, 5, 42, 19);
		p.drawText(br, Qt::AlignLeft | Qt::AlignVCenter, beat_txt);
		dots_end_x = pad_x + 44.0f;
	}

	// Right: Group progress + Live BPM / Status HUD
	QString status_text;
	QColor status_col("#7C8AA5");
	if (!tel_.enabled) {
		status_text = LQ("已关闭 · 打开上方开关监听节拍", "Off · Enable above");
		status_col = QColor("#64748B");
	} else if (!tel_.bound) {
		status_text = LQ("等待所选音频通道就绪...", "Waiting for audio source...");
		status_col = QColor("#FBBF24");
	} else {
		QString grp = LQ("组 %1/%2", "Bar %1/%2").arg(tel_.group_in_cycle).arg(std::max(1, tel_.switch_groups));
		if (tel_.bpm >= 50.0f) {
			status_text = QString("%1  ·  %2 BPM").arg(grp).arg(std::lround(tel_.bpm));
			status_col = (sw > 0.15f) ? QColor("#F9A8D4") : QColor("#6EE7B7");
		} else if (tel_.signal_active) {
			status_text = grp + LQ("  ·  识拍中...", "  ·  Locking...");
			status_col = QColor("#7DD3FC");
		} else {
			status_text = LQ("等待音乐播放...", "Waiting for music...");
			status_col = QColor("#8B95AB");
		}
	}

	p.setPen(status_col);
	QRectF txt_rect(dots_end_x, 4, std::max(20.0, r.right() - pad_x - dots_end_x), 20);
	p.drawText(txt_rect, Qt::AlignRight | Qt::AlignVCenter, status_text);

	// Bottom: Real-time Perceptual Audio Level Bar
	const QRectF bar_bg(pad_x, 29.0, std::max(10.0, r.width() - pad_x * 2.0), 8.0);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor("#181E2C"));
	p.drawRoundedRect(bar_bg, 4, 4);

	const float lvl = tel_.enabled ? std::clamp(tel_.level_01, 0.0f, 1.0f) : 0.0f;
	if (lvl > 0.005f) {
		QRectF bar_fill(bar_bg.left(), bar_bg.top(), std::max(4.0, bar_bg.width() * lvl), bar_bg.height());
		QLinearGradient grad(bar_bg.left(), 0, bar_bg.right(), 0);
		grad.setColorAt(0.0, QColor("#10B981"));
		grad.setColorAt(0.55, QColor("#38BDF8"));
		grad.setColorAt(1.0, QColor("#F472B6"));
		p.setBrush(grad);
		p.drawRoundedRect(bar_fill, 4, 4);
	}
}

} // namespace ovfx
