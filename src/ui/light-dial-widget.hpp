/*
 * RabbitFX - Interactive 2D Master Light Direction Dial (Qt6 Widget)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <QColor>
#include <QWidget>

namespace ovfx {

// Circular interactive studio light dial:
// Dragging the glowing sun handle sets unified Master Light Angle (0..360 deg)
// and Elevation (0..1), controlling Rim Light, Cast Shadow, Color Para & God Rays together.
class LightDialWidget : public QWidget {
	Q_OBJECT

public:
	explicit LightDialWidget(QWidget *parent = nullptr);

	void setLightState(float angle_deg, float elevation, const QColor &light_color, const QColor &shadow_color);
	float angleDeg() const { return angle_deg_; }
	float elevation() const { return elevation_; }

	QSize sizeHint() const override { return QSize(132, 132); }
	QSize minimumSizeHint() const override { return QSize(110, 110); }

signals:
	void lightChanged(float angle_deg, float elevation);

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;

private:
	void updateFromPos(const QPointF &pos);

	float angle_deg_ = 42.0f;
	float elevation_ = 0.65f;
	QColor light_color_{255, 228, 181};
	QColor shadow_color_{42, 57, 96};
	bool dragging_ = false;
};

} // namespace ovfx
