/*
 * RabbitFX v4 - Modern Dark Studio UI Widgets & Live Screen Eyedropper
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include "../filter/beat-detector.hpp"
#include "../filter/fx-params.hpp"

#include <QAbstractButton>
#include <QColor>
#include <QFrame>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>
#include <vector>

namespace ovfx {

QColor to_qcolor(const Color3 &c);
Color3 from_qcolor(const QColor &c);

// =============================================================================
// PillToggleSwitch: Sleek modern capsule switch (replaces clunky QCheckBox)
// =============================================================================
class PillToggleSwitch : public QAbstractButton {
	Q_OBJECT
public:
	explicit PillToggleSwitch(QWidget *parent = nullptr);
	QSize sizeHint() const override { return QSize(38, 20); }

protected:
	void paintEvent(QPaintEvent *event) override;
};

// =============================================================================
// InfoCircleButton: Anti-aliased perfect circle enclosing a crisp geometric "i"
// Custom-painted on QAbstractButton so OBS QPushButton QSS can never stretch it
// into an oval or misalign the glyph.
// =============================================================================
class InfoCircleButton : public QAbstractButton {
	Q_OBJECT
public:
	explicit InfoCircleButton(int diameter = 15, QWidget *parent = nullptr);
	QSize sizeHint() const override { return QSize(diameter_, diameter_); }
	QSize minimumSizeHint() const override { return QSize(diameter_, diameter_); }

protected:
	void paintEvent(QPaintEvent *event) override;
	void enterEvent(QEnterEvent *event) override;
	void leaveEvent(QEvent *event) override;

private:
	int diameter_ = 15;
	bool hovered_ = false;
};

// =============================================================================
// SegmentedNavBar: Modern pill segmented control for switching studio tabs
// =============================================================================
class SegmentedNavBar : public QFrame {
	Q_OBJECT
public:
	explicit SegmentedNavBar(const QStringList &labels, QWidget *parent = nullptr);
	void setCurrentIndex(int index);
	int currentIndex() const { return current_index_; }

signals:
	void currentChanged(int index);

private:
	void updateStyles();
	std::vector<QPushButton *> buttons_;
	int current_index_ = 0;
};

// =============================================================================
// StudioCard: Elevated dark obsidian rounded card with short title & click-to-expand 1-line hint
// =============================================================================
class StudioCard : public QFrame {
	Q_OBJECT
public:
	explicit StudioCard(const QString &title = QString(), const QString &help_hint = QString(),
			    QWidget *parent = nullptr);
	QVBoxLayout *bodyLayout() const { return body_layout_; }

private:
	QVBoxLayout *body_layout_ = nullptr;
};

// =============================================================================
// CollapsibleCard: Smooth dark studio accordion card with expandable 1-line plain-Chinese hint
// =============================================================================
class CollapsibleCard : public QFrame {
	Q_OBJECT
public:
	explicit CollapsibleCard(const QString &title, bool expanded = false, const QString &help_hint = QString(),
				 QWidget *parent = nullptr);
	QVBoxLayout *bodyLayout() const { return body_layout_; }
	void setExpanded(bool expanded);

private:
	QPushButton *header_btn_ = nullptr;
	QWidget *body_widget_ = nullptr;
	QVBoxLayout *body_layout_ = nullptr;
	QString title_;
	bool expanded_ = false;
};

// =============================================================================
// ScreenEyedropperOverlay: DPI-accurate fullscreen virtual-desktop pixel sampler
// with live 11x11 magnifier loupe, live hover callback & Esc/right-click cancel!
// =============================================================================
class ScreenEyedropperOverlay : public QWidget {
	Q_OBJECT
public:
	explicit ScreenEyedropperOverlay(QWidget *parent = nullptr);

	// Launch full-desktop eyedropper; emits colorHovered live, colorPicked on left-click, cancelled on Esc/right-click
	static void pickColor(QWidget *owner, const Color3 &initial_color,
			      std::function<void(const Color3 &)> on_hover,
			      std::function<void(const Color3 &)> on_pick, std::function<void()> on_cancel);

signals:
	void colorHovered(const Color3 &c);
	void colorPicked(const Color3 &c);
	void cancelled();

protected:
	void paintEvent(QPaintEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;

private:
	void captureDesktopSnapshot();
	QColor sampleAtPhysical(int px, int py) const;
	void updateHoverFromCursor();

	QImage desktop_img_;
	int virt_x_ = 0;
	int virt_y_ = 0;
	int virt_w_ = 0;
	int virt_h_ = 0;

	QPoint cur_local_pos_;
	int cur_phys_x_ = 0;
	int cur_phys_y_ = 0;
	QColor cur_color_{255, 255, 255};
	bool has_cursor_ = false;
};

// =============================================================================
// ColorControlWidget: Compact [Swatch + #HEX] + [吸色 Eyedropper] button pair
// =============================================================================
class ColorControlWidget : public QWidget {
	Q_OBJECT
public:
	explicit ColorControlWidget(const QString &title, QWidget *parent = nullptr);
	void setColor(const Color3 &c);
	Color3 color() const { return color_; }

signals:
	void colorChanged(const Color3 &c);
	void colorPreviewed(const Color3 &c); // emitted live while hovering eyedropper!

private:
	void updateSwatchStyle();
	void startEyedropper();

	QString title_;
	Color3 color_{1.0f, 1.0f, 1.0f};
	QPushButton *swatch_btn_ = nullptr;
	QPushButton *dropper_btn_ = nullptr;
};

// =============================================================================
// PresetCardButton: Sleek clickable mood card with dual-tone color strip & badge
// =============================================================================
class PresetCardButton : public QFrame {
	Q_OBJECT
public:
	explicit PresetCardButton(const QString &id, const QString &name, const QString &pack, const QString &desc,
				  bool is_builtin, const Color3 &light_col, const Color3 &shadow_col,
				  QWidget *parent = nullptr, int asset_layer_count = 0,
				  bool has_remote_assets = false);
	QString presetId() const { return id_; }
	void setSelected(bool selected);

signals:
	void clicked(const QString &preset_id);

protected:
	void mousePressEvent(QMouseEvent *event) override;
	void enterEvent(QEnterEvent *event) override;
	void leaveEvent(QEvent *event) override;

private:
	void refreshStyle();

	QString id_;
	bool selected_ = false;
	bool hovered_ = false;
};

// =============================================================================
// CameraFramingWidget: Interactive 16:9 Cinema Viewfinder with 2.5D Parallax Cues
// Drag to pan framing, mouse wheel to zoom lens, double-click to smoothly return to Wide.
// =============================================================================
class CameraFramingWidget : public QWidget {
	Q_OBJECT
public:
	explicit CameraFramingWidget(QWidget *parent = nullptr);
	QSize sizeHint() const override { return QSize(280, 146); }
	QSize minimumSizeHint() const override { return QSize(180, 114); }

	void setCameraState(float pan_x, float pan_y, float zoom, float roll_deg, float parallax);

signals:
	void framingChanged(float pan_x, float pan_y, float zoom);
	void framingFinished();
	void resetRequested();

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;

private:
	QRectF stageRect() const;

	float pan_x_ = 0.0f;
	float pan_y_ = 0.0f;
	float zoom_ = 1.0f;
	float roll_deg_ = 0.0f;
	float parallax_ = 0.65f;
	bool dragging_ = false;
	QPointF drag_start_pos_;
	float drag_start_pan_x_ = 0.0f;
	float drag_start_pan_y_ = 0.0f;
};

// =============================================================================
// CameraShotCardButton: Compact clickable 2.5D camera shot card with #1..#6 hotkey badge
// =============================================================================
class CameraShotCardButton : public QFrame {
	Q_OBJECT
public:
	explicit CameraShotCardButton(const QString &id, const QString &name, const QString &meta, int hotkey_slot,
				      QWidget *parent = nullptr);
	QString shotId() const { return id_; }
	void setSelected(bool selected);

signals:
	void clicked(const QString &shot_id);

protected:
	void mousePressEvent(QMouseEvent *event) override;
	void enterEvent(QEnterEvent *event) override;
	void leaveEvent(QEvent *event) override;

private:
	void refreshStyle();

	QString id_;
	bool selected_ = false;
	bool hovered_ = false;
};

// =============================================================================
// BeatMonitorWidget: Live Audio Level Meter + Glowing Beat Group LEDs + BPM HUD
// =============================================================================
class BeatMonitorWidget : public QWidget {
	Q_OBJECT
public:
	explicit BeatMonitorWidget(QWidget *parent = nullptr);
	QSize sizeHint() const override { return QSize(260, 46); }
	QSize minimumSizeHint() const override { return QSize(160, 46); }

	void setTelemetry(const BeatTelemetry &tel);

protected:
	void paintEvent(QPaintEvent *event) override;

private:
	BeatTelemetry tel_{};
};

} // namespace ovfx
