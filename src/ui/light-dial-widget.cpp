/*
 * RabbitFX - Interactive 2D Master Light Direction Dial (Qt6 Widget - Chinese UI)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "light-dial-widget.hpp"

#include "i18n.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

namespace ovfx {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

LightDialWidget::LightDialWidget(QWidget *parent) : QWidget(parent)
{
	setCursor(Qt::PointingHandCursor);
	setToolTip(LQ("拖动调整全局主光源方向（联动：方向性逆光、角色明暗渐变、投射落影、色帕拉与丁达尔光柱）",
		      "Drag to rotate the master key light (drives rim light, shading, cast shadow, dual color para, and god rays)"));
}

void LightDialWidget::setLightState(float angle_deg, float elevation, const QColor &light_color,
				    const QColor &shadow_color)
{
	angle_deg_ = std::fmod(angle_deg, 360.0f);
	if (angle_deg_ < 0.0f)
		angle_deg_ += 360.0f;
	elevation_ = std::clamp(elevation, 0.05f, 1.0f);
	light_color_ = light_color;
	shadow_color_ = shadow_color;
	update();
}

void LightDialWidget::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);

	const float side = static_cast<float>(std::min(width(), height())) - 12.0f;
	const float radius = std::max(side * 0.5f, 16.0f);
	const QPointF center(width() * 0.5, height() * 0.5);

	const float rad = angle_deg_ * (kPi / 180.0f);
	const QPointF handle(center.x() + std::cos(rad) * radius * elevation_,
			     center.y() - std::sin(rad) * radius * elevation_);

	QRadialGradient bg_grad(handle, radius * 1.65);
	QColor glow = light_color_;
	glow.setAlpha(170);
	QColor mid = shadow_color_.darker(120);
	mid.setAlpha(240);
	QColor edge = shadow_color_.darker(210);
	edge.setAlpha(255);
	bg_grad.setColorAt(0.0, glow);
	bg_grad.setColorAt(0.52, mid);
	bg_grad.setColorAt(1.0, edge);

	p.setPen(QPen(QColor("#2E3850"), 1.6));
	p.setBrush(bg_grad);
	p.drawEllipse(center, radius, radius);

	p.setPen(QPen(QColor(148, 163, 184, 48), 1.0, Qt::DashLine));
	p.setBrush(Qt::NoBrush);
	p.drawEllipse(center, radius * 0.55, radius * 0.55);
	p.drawLine(QPointF(center.x() - radius + 4, center.y()), QPointF(center.x() + radius - 4, center.y()));
	p.drawLine(QPointF(center.x(), center.y() - radius + 4), QPointF(center.x(), center.y() + radius - 4));

	const QPointF opp(center.x() - std::cos(rad) * radius * 0.42, center.y() + std::sin(rad) * radius * 0.42);
	p.setPen(QPen(QColor(130, 165, 235, 115), 1.4, Qt::DotLine));
	p.drawLine(center, opp);

	p.setPen(QPen(light_color_, 2.0));
	p.drawLine(center, handle);

	p.setPen(Qt::NoPen);
	p.setBrush(QColor(235, 240, 255, 200));
	p.drawEllipse(center, 4.0, 4.0);

	QRadialGradient sun_glow(handle, 16.0);
	QColor s0 = light_color_;
	s0.setAlpha(235);
	QColor s1 = light_color_;
	s1.setAlpha(0);
	sun_glow.setColorAt(0.0, s0);
	sun_glow.setColorAt(1.0, s1);
	p.setBrush(sun_glow);
	p.drawEllipse(handle, 16.0, 16.0);

	p.setPen(QPen(Qt::white, 1.6));
	p.setBrush(light_color_);
	p.drawEllipse(handle, 6.2, 6.2);

	p.setPen(QColor(245, 248, 255, 225));
	QFont f = font();
	f.setPointSize(8);
	f.setBold(true);
	p.setFont(f);
	p.drawText(QRectF(0, height() - 18, width(), 16), Qt::AlignCenter,
		   LQ("主光 %1°", "Key %1°").arg(static_cast<int>(std::lround(angle_deg_))));
}

void LightDialWidget::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		dragging_ = true;
		updateFromPos(event->position());
		event->accept();
	}
}

void LightDialWidget::mouseMoveEvent(QMouseEvent *event)
{
	if (dragging_) {
		updateFromPos(event->position());
		event->accept();
	}
}

void LightDialWidget::mouseReleaseEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		dragging_ = false;
		event->accept();
	}
}

void LightDialWidget::updateFromPos(const QPointF &pos)
{
	const float side = static_cast<float>(std::min(width(), height())) - 12.0f;
	const float radius = std::max(side * 0.5f, 16.0f);
	const QPointF center(width() * 0.5, height() * 0.5);

	const float dx = static_cast<float>(pos.x() - center.x());
	const float dy = static_cast<float>(center.y() - pos.y());

	float ang = std::atan2(dy, dx) * (180.0f / kPi);
	if (ang < 0.0f)
		ang += 360.0f;
	float elev = std::clamp(std::hypot(dx, dy) / radius, 0.10f, 1.0f);

	angle_deg_ = ang;
	elevation_ = elev;
	update();
	emit lightChanged(angle_deg_, elevation_);
}

} // namespace ovfx
